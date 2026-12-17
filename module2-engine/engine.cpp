#include <atomic>
#include <cerrno>
#include <csignal>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

#include "common/fifo_util.hpp"
#include "order_book.hpp"

namespace {

std::atomic<bool> stopping{false};

void request_stop(int) { stopping = 1; }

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
    Pipeline(int orders_fd, int trades_fd) : orders_fd_(orders_fd), trades_fd_(trades_fd) {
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

    void dispatch_trades() {
        while (!failed_) {
            wait_for(trades_ready_);
            std::string line;
            {
                std::lock_guard<std::mutex> lock(trade_mutex_);
                if (trade_lines_.empty()) {
                    if (trades_done_ || failed_) break;
                    continue;
                }
                line = std::move(trade_lines_.front());
                trade_lines_.pop_front();
            }
            ssize_t written;
            do {
                written = write(trades_fd_, line.data(), line.size());
            } while (written == -1 && errno == EINTR && !failed_);
            if (written == -1) throw std::system_error(errno, std::generic_category(), "write trades_fifo");
            if (static_cast<std::size_t>(written) != line.size()) {
                throw std::runtime_error("incomplete trade record");
            }
        }
    }

    void receive(const std::string &line) {
        if (line == "HALT") {
            halted_ = true;
            std::cout << "HALTED 1" << std::endl;
            return;
        }
        if (line == "RESUME") {
            halted_ = false;
            std::cout << "HALTED 0" << std::endl;
            while (!pending_.empty() && !failed_) {
                process(std::move(pending_.front()));
                pending_.pop_front();
            }
            return;
        }
        exchange::Order order;
        if (!exchange::parse_order(line, order)) {
            std::cout << "REJ - malformed_order" << std::endl;
        } else if (halted_) {
            pending_.push_back(std::move(order));
        } else {
            process(std::move(order));
        }
    }

    void process(exchange::Order order) {
        auto result = matcher_.process_order(order);
        if (!result.accepted) {
            std::cout << "REJ " << order.id << " insufficient_balance" << std::endl;
            return;
        }
        std::array<bool, exchange::trader_count> affected{};
        affected[order.trader] = true;
        for (const auto &trade : result.trades) {
            auto line = exchange::format_trade(trade) + '\n';
            {
                std::lock_guard<std::mutex> lock(trade_mutex_);
                trade_lines_.push_back(line);
            }
            sem_post(&trades_ready_);
            std::cout << line;
            affected[trade.buyer] = true;
            affected[trade.seller] = true;
        }
        std::cout << matcher_.book_line(order.stock) << '\n';
        for (int trader = 0; trader < exchange::trader_count; ++trader) {
            if (affected[trader]) std::cout << matcher_.balance_line(trader) << '\n';
        }
        std::cout << std::flush;
    }

    int orders_fd_;
    int trades_fd_;
    sem_t orders_ready_{};
    sem_t trades_ready_{};
    std::mutex order_mutex_;
    std::mutex trade_mutex_;
    std::mutex failure_mutex_;
    std::deque<std::string> order_lines_;
    std::deque<std::string> trade_lines_;
    std::deque<exchange::Order> pending_;
    exchange::MatchingEngine matcher_;
    std::exception_ptr failure_;
    std::atomic<bool> failed_{false};
    std::atomic<bool> orders_done_{false};
    std::atomic<bool> trades_done_{false};
    bool halted_ = false;
};

} // namespace

int main(int argc, char **argv) {
    if (argc > 2) {
        std::cerr << "Usage: engine [fifo-directory]\n";
        return 2;
    }
    try {
        set_signal_action(SIGINT, request_stop);
        set_signal_action(SIGTERM, request_stop);
        set_signal_action(SIGPIPE, SIG_IGN);
        exchange::FifoDirectory fifos(argc == 2 ? argv[1] : "/tmp/b17");
        fifos.prepare();
        const FifoEndpoint orders(fifos.path("orders_fifo"), O_RDONLY);
        const FifoEndpoint trades(fifos.path("trades_fifo"), O_WRONLY);
        if (!stopping) {
            Pipeline pipeline(orders.get(), trades.get());
            pipeline.run();
        }
    } catch (const std::exception &error) {
        if (!stopping) {
            std::cerr << "engine: " << error.what() << '\n';
            return 1;
        }
    }
}
