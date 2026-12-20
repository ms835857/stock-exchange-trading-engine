#include <atomic>
#include <cerrno>
#include <csignal>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>

#include "common/fifo_util.hpp"
#include "order_book.hpp"
#include "resource_manager.hpp"

namespace {

std::atomic<bool> stopping{false};
volatile std::sig_atomic_t child_exited = 0;

void request_stop(int) { stopping = 1; }
void note_child_exit(int) { child_exited = 1; }

void set_signal_action(int signal, void (*handler)(int)) {
    struct sigaction action {};
    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    if (sigaction(signal, &action, nullptr) == -1) {
        throw std::system_error(errno, std::generic_category(), "sigaction");
    }
}

class FifoEndpoint {
public:
    FifoEndpoint(const std::filesystem::path &path, int mode)
        : fd_(stopping ? -1 : open(path.c_str(), mode | O_CLOEXEC)) {
        if (fd_ == -1 && !stopping) {
            throw std::system_error(errno, std::generic_category(), path.string());
        }
    }
    FifoEndpoint(const FifoEndpoint &) = delete;
    FifoEndpoint &operator=(const FifoEndpoint &) = delete;
    ~FifoEndpoint() { if (fd_ != -1) close(fd_); }
    int get() const { return fd_; }

private:
    int fd_;
};

class Pipeline {
public:
    Pipeline(int orders_fd, int trades_fd, std::string settler_path, std::string log_path,
             exchange::DeadlockMode mode)
        : orders_fd_(orders_fd), trades_fd_(trades_fd), settler_path_(std::move(settler_path)),
          log_path_(std::move(log_path)), resources_(exchange::trader_count, mode) {
        if (sem_init(&orders_ready_, 0, 0) == -1) {
            throw std::system_error(errno, std::generic_category(), "sem_init orders");
        }
        if (sem_init(&trades_ready_, 0, 0) == -1) {
            sem_destroy(&orders_ready_);
            throw std::system_error(errno, std::generic_category(), "sem_init trades");
        }
    }
    Pipeline(const Pipeline &) = delete;
    Pipeline &operator=(const Pipeline &) = delete;
    ~Pipeline() {
        sem_destroy(&orders_ready_);
        sem_destroy(&trades_ready_);
    }

    void run() {
        pthread_attr_t matcher_attributes;
        int error = pthread_attr_init(&matcher_attributes);
        if (error != 0) throw std::system_error(error, std::generic_category(), "pthread_attr_init");
        error = pthread_attr_setstacksize(&matcher_attributes, 1 << 20);
        if (error != 0) {
            pthread_attr_destroy(&matcher_attributes);
            throw std::system_error(error, std::generic_category(), "pthread_attr_setstacksize");
        }

        // Only main receives termination signals. Workers inherit this mask.
        sigset_t blocked, previous;
        sigemptyset(&blocked);
        sigaddset(&blocked, SIGINT);
        sigaddset(&blocked, SIGTERM);
        sigaddset(&blocked, SIGCHLD);
        error = pthread_sigmask(SIG_BLOCK, &blocked, &previous);
        if (error != 0) {
            pthread_attr_destroy(&matcher_attributes);
            throw std::system_error(error, std::generic_category(), "pthread_sigmask");
        }

        pthread_t reader{}, matcher{}, dispatcher{};
        const int dispatcher_error = pthread_create(&dispatcher, nullptr, &Pipeline::dispatch_entry, this);
        const int matcher_error = dispatcher_error ? 0 : pthread_create(&matcher, &matcher_attributes, &Pipeline::match_entry, this);
        const int reader_error = (dispatcher_error || matcher_error) ? 0 : pthread_create(&reader, nullptr, &Pipeline::read_entry, this);
        pthread_attr_destroy(&matcher_attributes);
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);

        if (dispatcher_error || matcher_error || reader_error) {
            failed_ = true;
            orders_done_ = true;
            trades_done_ = true;
            sem_post(&orders_ready_);
            sem_post(&trades_ready_);
            if (!dispatcher_error) pthread_join(dispatcher, nullptr);
            if (!matcher_error && !dispatcher_error) pthread_join(matcher, nullptr);
            throw std::system_error(dispatcher_error ? dispatcher_error :
                                    matcher_error ? matcher_error : reader_error,
                                    std::generic_category(), "pthread_create");
        }

        pthread_join(reader, nullptr);
        pthread_join(matcher, nullptr);
        pthread_join(dispatcher, nullptr);
        if (failure_) std::rethrow_exception(failure_);
    }

private:
    static void *read_entry(void *self) {
        static_cast<Pipeline *>(self)->guarded([self] { static_cast<Pipeline *>(self)->read_orders(); });
        return nullptr;
    }
    static void *match_entry(void *self) {
        static_cast<Pipeline *>(self)->guarded([self] { static_cast<Pipeline *>(self)->match_orders(); });
        return nullptr;
    }
    static void *dispatch_entry(void *self) {
        static_cast<Pipeline *>(self)->guarded([self] { static_cast<Pipeline *>(self)->dispatch_trades(); });
        return nullptr;
    }

    template <typename Work>
    void guarded(Work work) {
        try {
            work();
        } catch (...) {
            std::lock_guard<std::mutex> lock(failure_mutex_);
            if (!failure_) failure_ = std::current_exception();
            failed_ = true;
            sem_post(&orders_ready_);
            sem_post(&trades_ready_);
        }
    }

    static void wait_for(sem_t &semaphore) {
        while (sem_wait(&semaphore) == -1) {
            if (errno != EINTR) {
                throw std::system_error(errno, std::generic_category(), "sem_wait");
            }
        }
    }

    void print_status(const std::string &line) {
        std::lock_guard<std::mutex> lock(output_mutex_);
        std::cout << line << std::flush;
    }

    void read_orders() {
        char buffer[4096];
        std::string line;
        bool oversized = false;
        while (!stopping && !failed_) {
            pollfd descriptor{orders_fd_, POLLIN, 0};
            const int ready = poll(&descriptor, 1, 200);
            if (ready == -1 && errno == EINTR) continue;
            if (ready == -1) throw std::system_error(errno, std::generic_category(), "poll orders_fifo");
            if (ready == 0) continue;
            const ssize_t count = read(orders_fd_, buffer, sizeof(buffer));
            if (count == -1 && errno == EINTR) continue;
            if (count == -1) throw std::system_error(errno, std::generic_category(), "read orders_fifo");
            if (count == 0) break;
            for (ssize_t index = 0; index < count && !stopping && !failed_; ++index) {
                const char character = buffer[index];
                if (character == '\n') {
                    {
                        std::lock_guard<std::mutex> lock(order_mutex_);
                        order_lines_.push_back(oversized ? "" : std::move(line));
                    }
                    sem_post(&orders_ready_);
                    line.clear();
                    oversized = false;
                } else if (line.size() == exchange::max_order_line) {
                    oversized = true;
                } else {
                    line += character;
                }
            }
        }
        orders_done_ = true;
        sem_post(&orders_ready_);
    }

    void match_orders() {
        while (!failed_) {
            wait_for(orders_ready_);
            std::string line;
            {
                std::lock_guard<std::mutex> lock(order_mutex_);
                if (order_lines_.empty()) {
                    if (orders_done_ || stopping || failed_) break;
                    continue;
                }
                line = std::move(order_lines_.front());
                order_lines_.pop_front();
            }
            receive(line);
        }
        trades_done_ = true;
        sem_post(&trades_ready_);
    }

    void reap_children() {
        int status;
        pid_t pid;
        while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
            const auto child = children_.find(pid);
            if (child == children_.end()) continue;
            resources_.release(child->second);
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                ++settled_;
            } else {
                ++unsettled_;
            }
            children_.erase(child);
            print_status("SETTLE " + std::to_string(settled_) + " " +
                         std::to_string(unsettled_) + "\n");
        }
        if (pid == -1 && errno != ECHILD) {
            throw std::system_error(errno, std::generic_category(), "waitpid");
        }
        child_exited = 0;
    }

    void start_settler(const std::string &line) {
        int pipe_fds[2];
        if (pipe2(pipe_fds, O_CLOEXEC) == -1) {
            throw std::system_error(errno, std::generic_category(), "pipe2 settler");
        }
        const pid_t pid = fork();
        if (pid == -1) {
            const int error = errno;
            close(pipe_fds[0]);
            close(pipe_fds[1]);
            throw std::system_error(error, std::generic_category(), "fork settler");
        }
        if (pid == 0) {
            if (dup2(pipe_fds[0], STDIN_FILENO) == -1) _exit(127);
            close(pipe_fds[0]);
            close(pipe_fds[1]);
            char *const arguments[] = {const_cast<char *>(settler_path_.c_str()),
                                       const_cast<char *>(log_path_.c_str()), nullptr};
            execv(settler_path_.c_str(), arguments);
            _exit(127);
        }

        close(pipe_fds[0]);
        const ssize_t written = write(pipe_fds[1], line.data(), line.size());
        close(pipe_fds[1]);
        const auto trade_id = std::stoull(line.substr(6));
        children_.emplace(pid, trade_id);
        print_status("SETTLER " + std::to_string(trade_id) + " " +
                     std::to_string(pid) + "\n");
        if (written != static_cast<ssize_t>(line.size())) {
            // The child will exit unsuccessfully if it received an incomplete record.
            kill(pid, SIGKILL);
        }
    }

    struct PendingTrade {
        exchange::Trade trade;
        std::string line;
    };

    void report_unsettled() {
        ++unsettled_;
        print_status("SETTLE " + std::to_string(settled_) + " " +
                     std::to_string(unsettled_) + "\n");
    }

    void launch_ready_trades() {
        for (auto trade = waiting_.begin(); trade != waiting_.end();) {
            const auto decision = resources_.request(trade->trade.id,
                                                      trade->trade.buyer, trade->trade.seller);
            if (decision == exchange::Decision::Waiting) {
                ++trade;
                continue;
            }
            if (decision == exchange::Decision::Aborted) {
                report_unsettled();
            } else {
                try {
                    start_settler(trade->line);
                } catch (const std::exception &error) {
                    resources_.release(trade->trade.id);
                    report_unsettled();
                    std::cerr << "engine: settlement launch failed: " << error.what() << '\n';
                }
            }
            trade = waiting_.erase(trade);
        }
    }

    void dispatch_trades() {
        while (!failed_) {
            if (!children_.empty() || !waiting_.empty()) {
                timespec deadline;
                clock_gettime(CLOCK_REALTIME, &deadline);
                deadline.tv_nsec += 25'000'000;
                if (deadline.tv_nsec >= 1'000'000'000) {
                    ++deadline.tv_sec;
                    deadline.tv_nsec -= 1'000'000'000;
                }
                if (sem_timedwait(&trades_ready_, &deadline) == -1 &&
                    errno != ETIMEDOUT && errno != EINTR) {
                    throw std::system_error(errno, std::generic_category(), "sem_timedwait");
                }
            } else {
                wait_for(trades_ready_);
            }
            if (child_exited || !children_.empty()) reap_children();
            launch_ready_trades();
            PendingTrade pending;
            {
                std::lock_guard<std::mutex> lock(trade_mutex_);
                if (trade_lines_.empty()) {
                    if ((trades_done_ && children_.empty() && waiting_.empty()) || failed_) break;
                    continue;
                }
                pending = std::move(trade_lines_.front());
                trade_lines_.pop_front();
            }
            ssize_t written;
            do {
                written = write(trades_fd_, pending.line.data(), pending.line.size());
            } while (written == -1 && errno == EINTR && !failed_);
            if (written == -1) throw std::system_error(errno, std::generic_category(), "write trades_fifo");
            if (static_cast<std::size_t>(written) != pending.line.size()) {
                throw std::runtime_error("incomplete trade record");
            }
            waiting_.push_back(std::move(pending));
            launch_ready_trades();
        }
    }

    void receive(const std::string &line) {
        if (line == "HALT") {
            halted_ = true;
            print_status("HALTED 1\n");
            return;
        }
        if (line == "RESUME") {
            halted_ = false;
            print_status("HALTED 0\n");
            while (!pending_.empty() && !failed_) {
                process(std::move(pending_.front()));
                pending_.pop_front();
            }
            return;
        }
        exchange::Order order;
        if (!exchange::parse_order(line, order)) {
            print_status("REJ - malformed_order\n");
        } else if (halted_) {
            pending_.push_back(std::move(order));
        } else {
            process(std::move(order));
        }
    }

    void process(exchange::Order order) {
        auto result = matcher_.process_order(order);
        if (!result.accepted) {
            print_status("REJ " + order.id + " insufficient_balance\n");
            return;
        }
        std::ostringstream output;
        std::array<bool, exchange::trader_count> affected{};
        affected[order.trader] = true;
        for (const auto &trade : result.trades) {
            auto line = exchange::format_trade(trade) + '\n';
            {
                std::lock_guard<std::mutex> lock(trade_mutex_);
                trade_lines_.push_back({trade, line});
            }
            sem_post(&trades_ready_);
            output << line;
            affected[trade.buyer] = true;
            affected[trade.seller] = true;
        }
        output << matcher_.book_line(order.stock) << '\n';
        for (int trader = 0; trader < exchange::trader_count; ++trader) {
            if (affected[trader]) output << matcher_.balance_line(trader) << '\n';
        }
        print_status(output.str());
    }

    int orders_fd_;
    int trades_fd_;
    std::string settler_path_;
    std::string log_path_;
    sem_t orders_ready_{};
    sem_t trades_ready_{};
    std::mutex order_mutex_;
    std::mutex trade_mutex_;
    std::mutex failure_mutex_;
    std::mutex output_mutex_;
    std::deque<std::string> order_lines_;
    std::deque<PendingTrade> trade_lines_;
    std::deque<PendingTrade> waiting_;
    std::deque<exchange::Order> pending_;
    std::map<pid_t, std::uint64_t> children_;
    exchange::ResourceManager resources_;
    std::uint64_t settled_ = 0;
    std::uint64_t unsettled_ = 0;
    exchange::MatchingEngine matcher_;
    std::exception_ptr failure_;
    std::atomic<bool> failed_{false};
    std::atomic<bool> orders_done_{false};
    std::atomic<bool> trades_done_{false};
    bool halted_ = false;
};

} // namespace

int main(int argc, char **argv) {
    if (argc > 3) {
        std::cerr << "Usage: engine [fifo-directory] [--deadlock=banker|detect]\n";
        return 2;
    }
    exchange::DeadlockMode mode = exchange::DeadlockMode::Banker;
    if (argc == 3) {
        if (std::string(argv[2]) == "--deadlock=detect") mode = exchange::DeadlockMode::Detection;
        else if (std::string(argv[2]) != "--deadlock=banker") return 2;
    }
    try {
        set_signal_action(SIGINT, request_stop);
        set_signal_action(SIGTERM, request_stop);
        set_signal_action(SIGPIPE, SIG_IGN);
        set_signal_action(SIGCHLD, note_child_exit);
        exchange::FifoDirectory fifos(argc >= 2 ? argv[1] : "/tmp/b17");
        fifos.prepare();
        const FifoEndpoint orders(fifos.path("orders_fifo"), O_RDONLY);
        const FifoEndpoint trades(fifos.path("trades_fifo"), O_WRONLY);
        if (!stopping) {
            const auto settler = std::filesystem::read_symlink("/proc/self/exe").parent_path() / "settler";
            Pipeline pipeline(orders.get(), trades.get(), settler.string(),
                              (fifos.path("settled.log")).string(), mode);
            pipeline.run();
        }
    } catch (const std::exception &error) {
        if (!stopping) {
            std::cerr << "engine: " << error.what() << '\n';
            return 1;
        }
    }
}
