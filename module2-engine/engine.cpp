#include <cerrno>
#include <csignal>
#include <deque>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

#include "common/fifo_util.hpp"
#include "order_book.hpp"

namespace {

volatile std::sig_atomic_t stopping = 0;

void request_stop(int) {
    stopping = 1;
}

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

    ~FifoEndpoint() {
        if (fd_ != -1) {
            close(fd_);
        }
    }

    int get() const { return fd_; }

private:
    int fd_;
};

class Session {
public:
    explicit Session(int trades_fd) : trades_fd_(trades_fd) {}

    void receive(const std::string &line) {
        if (line == "HALT") {
            halted_ = true;
            std::cout << "HALTED 1" << std::endl;
            return;
        }
        if (line == "RESUME") {
            halted_ = false;
            std::cout << "HALTED 0" << std::endl;
            while (!pending_.empty() && !stopping) {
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

private:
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
            ssize_t written;
            do {
                written = write(trades_fd_, line.data(), line.size());
            } while (written == -1 && errno == EINTR && !stopping);
            if (written == -1) {
                throw std::system_error(errno, std::generic_category(), "write trades_fifo");
            }
            if (static_cast<std::size_t>(written) != line.size()) {
                throw std::runtime_error("incomplete trade record");
            }
            std::cout << line;
            affected[trade.buyer] = true;
            affected[trade.seller] = true;
        }

        std::cout << matcher_.book_line(order.stock) << '\n';
        for (int trader = 0; trader < exchange::trader_count; ++trader) {
            if (affected[trader]) {
                std::cout << matcher_.balance_line(trader) << '\n';
            }
        }
        std::cout << std::flush;
    }

    int trades_fd_;
    bool halted_ = false;
    std::deque<exchange::Order> pending_;
    exchange::MatchingEngine matcher_;
};

void read_orders(int orders_fd, Session &session) {
    char buffer[4096];
    std::string line;
    bool oversized = false;
    while (!stopping) {
        const ssize_t count = read(orders_fd, buffer, sizeof(buffer));
        if (count == -1 && errno == EINTR) {
            continue;
        }
        if (count == -1) {
            throw std::system_error(errno, std::generic_category(), "read orders_fifo");
        }
        if (count == 0) {
            break;
        }

        for (ssize_t index = 0; index < count && !stopping; ++index) {
            const char character = buffer[index];
            if (character == '\n') {
                session.receive(oversized ? "" : line);
                line.clear();
                oversized = false;
            } else if (line.size() == exchange::max_order_line) {
                oversized = true;
            } else {
                line += character;
            }
        }
    }
}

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
        Session session(trades.get());
        read_orders(orders.get(), session);
    } catch (const std::exception &error) {
        if (!stopping) {
            std::cerr << "engine: " << error.what() << '\n';
            return 1;
        }
    }
}
