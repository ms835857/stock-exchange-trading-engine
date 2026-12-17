#include "common/fifo_util.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

volatile std::sig_atomic_t running = 1;
volatile std::sig_atomic_t snapshot_requested = 0;

void handle_signal(int signal_number) {
    if (signal_number == SIGINT) {
        running = 0;
    } else if (signal_number == SIGUSR1) {
        snapshot_requested = 1;
    }
}

struct StockSummary {
    int last = 0;
    int high = 0;
    int low = 0;
    std::uint64_t volume = 0;
};

using MarketSummary = std::array<StockSummary, std::size(exchange::stocks)>;

void write_requested_snapshot(const MarketSummary &market) {
    if (!snapshot_requested) return;
    snapshot_requested = 0;

    const std::string temporary = "market_snapshot.txt." + std::to_string(getpid()) + ".tmp";
    std::ofstream snapshot(temporary);
    for (std::size_t index = 0; index < market.size(); ++index) {
        const StockSummary &stock = market[index];
        if (stock.volume == 0) continue;
        snapshot << "TICK " << exchange::stocks[index] << ' ' << stock.last << ' '
                 << stock.high << ' ' << stock.low << ' ' << stock.volume << '\n';
    }
    snapshot.close();
    // Replace the previous snapshot only after the entire new one is written.
    if (!snapshot || std::rename(temporary.c_str(), "market_snapshot.txt") == -1) {
        std::cerr << "feed: cannot write market_snapshot.txt\n";
        std::remove(temporary.c_str());
    }
}

int open_fifo(const std::filesystem::path &path, int mode, const MarketSummary &market) {
    while (running) {
        write_requested_snapshot(market);
        if (!running) break;
        const int fd = open(path.c_str(), mode | O_CLOEXEC);
        if (fd != -1 || errno != EINTR) return fd;
    }
    errno = EINTR;
    return -1;
}

pid_t start_logger(const char *program, int &write_fd) {
    int ends[2];
    if (pipe(ends) == -1) {
        std::perror("pipe for feed_logger");
        return -1;
    }

    const pid_t child = fork();
    if (child == -1) {
        std::perror("fork feed_logger");
        close(ends[0]);
        close(ends[1]);
        return -1;
    }
    if (child == 0) {
        // Ctrl+C can reach both processes. Let the logger finish on pipe EOF.
        if (std::signal(SIGINT, SIG_IGN) == SIG_ERR ||
            std::signal(SIGUSR1, SIG_IGN) == SIG_ERR) {
            std::perror("ignore feed signals in feed_logger");
            _exit(126);
        }
        close(ends[1]);
        if (ends[0] != STDIN_FILENO) {
            if (dup2(ends[0], STDIN_FILENO) == -1) {
                std::perror("redirect feed_logger stdin");
                _exit(126);
            }
            close(ends[0]);
        }
        execl(program, "feed_logger", static_cast<char *>(nullptr));
        std::perror("exec feed_logger");
        _exit(127);
    }

    close(ends[0]);
    write_fd = ends[1];
    return child;
}

bool record_trade(const std::string &line, int logger_fd, MarketSummary &market) {
    std::istringstream fields(line);
    std::string kind, id, stock, buyer, seller, extra;
    int price, quantity;
    std::int64_t timestamp;
    if (!(fields >> kind >> id >> stock >> price >> quantity >> buyer >> seller >> timestamp) ||
        kind != "TRADE" || price <= 0 || quantity <= 0 || fields >> extra) {
        return true;
    }
    const auto stock_name = std::find(std::begin(exchange::stocks), std::end(exchange::stocks), stock);
    if (stock_name == std::end(exchange::stocks)) return true;

    StockSummary &summary = market[stock_name - std::begin(exchange::stocks)];
    summary.last = price;
    summary.high = std::max(summary.high, price);
    summary.low = summary.volume == 0 ? price : std::min(summary.low, price);
    summary.volume += quantity;

    const std::string update = "PRICE " + stock + ' ' + std::to_string(price) + '\n';
    ssize_t written;
    do {
        written = write(logger_fd, update.data(), update.size());
    } while (written == -1 && errno == EINTR && running);
    if (written == -1 && errno == EINTR && !running) return true;
    if (written == -1) {
        std::perror("write to feed_logger");
    } else if (written != static_cast<ssize_t>(update.size())) {
        std::cerr << "feed: incomplete price write to feed_logger\n";
    }
    return written == static_cast<ssize_t>(update.size());
}

} // namespace

int main(int argc, char *argv[]) {
    if (argc > 2) {
        std::cerr << "Usage: feed [fifo-directory]\n";
        return 1;
    }

    if (std::signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        std::perror("ignore SIGPIPE");
        return 1;
    }

    struct sigaction action {};
    action.sa_handler = handle_signal;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGUSR1, &action, nullptr) == -1 || sigaction(SIGINT, &action, nullptr) == -1) {
        std::perror("register feed signal handlers");
        return 1;
    }

    try {
        const auto logger = std::filesystem::read_symlink("/proc/self/exe").parent_path() /
                            "feed_logger";
        exchange::FifoDirectory fifos(argc == 2 ? argv[1] : "/tmp/b17");
        fifos.prepare();
        MarketSummary market {};

        // Match the startup order used by the Engine and Gateway.
        const int trades_fd = open_fifo(fifos.path("trades_fifo"), O_RDONLY, market);
        if (trades_fd == -1) {
            if (!running) return 0;
            std::perror("open trades_fifo");
            return 1;
        }

        const int halt_fd = open_fifo(fifos.path("halt_fifo"), O_WRONLY, market);
        if (halt_fd == -1) {
            if (running) std::perror("open halt_fifo");
            close(trades_fd);
            return running ? 1 : 0;
        }

        int logger_fd;
        const pid_t child = start_logger(logger.c_str(), logger_fd);
        if (child == -1) {
            close(halt_fd);
            close(trades_fd);
            return 1;
        }

        int status = 0;
        std::string pending;
        char buffer[4096];
        struct pollfd trades {trades_fd, POLLIN, 0};
        constexpr int signal_check_ms = 100;
        while (running && status == 0) {
            write_requested_snapshot(market);
            // Keep the wait bounded if a signal arrives just before poll().
            const int ready = poll(&trades, 1, signal_check_ms);
            if (!running) break;
            if (ready == 0 || (ready == -1 && errno == EINTR)) continue;
            if (ready == -1) {
                std::perror("poll trades_fifo");
                status = 1;
                break;
            }
            const ssize_t count = read(trades_fd, buffer, sizeof buffer);
            if (count == 0) {
                if (running) std::cout << "OFFLINE\n" << std::flush;
                break;
            }
            if (count < 0) {
                if (errno == EINTR) continue;
                std::perror("read trades_fifo");
                status = 1;
                break;
            }

            // FIFO reads may split a trade line or return several lines at once.
            pending.append(buffer, static_cast<std::size_t>(count));
            std::size_t start = 0;
            std::size_t newline;
            while (running && (newline = pending.find('\n', start)) != std::string::npos) {
                if (!record_trade(pending.substr(start, newline - start), logger_fd, market)) {
                    status = 1;
                    break;
                }
                start = newline + 1;
            }
            pending.erase(0, start);
        }

        close(halt_fd);
        close(trades_fd);
        close(logger_fd);
        int child_status;
        pid_t reaped;
        do {
            reaped = waitpid(child, &child_status, 0);
        } while (reaped == -1 && errno == EINTR);
        if (reaped == -1) {
            std::perror("waitpid feed_logger");
            return 1;
        }
        if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0) {
            std::cerr << "feed: feed_logger exited unsuccessfully\n";
            return 1;
        }
        return status;
    } catch (const std::exception &error) {
        std::cerr << "feed: " << error.what() << '\n';
        return 1;
    }
}
