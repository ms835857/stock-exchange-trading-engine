#include "common/fifo_util.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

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

bool log_trade_price(const std::string &line, int logger_fd) {
    std::istringstream fields(line);
    std::string kind, id, stock, buyer, seller, extra;
    int price, quantity;
    std::int64_t timestamp;
    if (!(fields >> kind >> id >> stock >> price >> quantity >> buyer >> seller >> timestamp) ||
        kind != "TRADE" || price <= 0 || quantity <= 0 || fields >> extra ||
        std::find(std::begin(exchange::stocks), std::end(exchange::stocks), stock) ==
            std::end(exchange::stocks)) {
        return true;
    }

    const std::string update = "PRICE " + stock + ' ' + std::to_string(price) + '\n';
    ssize_t written;
    do {
        written = write(logger_fd, update.data(), update.size());
    } while (written == -1 && errno == EINTR);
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

    try {
        const auto logger = std::filesystem::read_symlink("/proc/self/exe").parent_path() /
                            "feed_logger";
        exchange::FifoDirectory fifos(argc == 2 ? argv[1] : "/tmp/b17");
        fifos.prepare();

        // Match the startup order used by the Engine and Gateway.
        const int trades_fd = open(fifos.path("trades_fifo").c_str(), O_RDONLY | O_CLOEXEC);
        if (trades_fd == -1) {
            std::perror("open trades_fifo");
            return 1;
        }

        const int halt_fd = open(fifos.path("halt_fifo").c_str(), O_WRONLY | O_CLOEXEC);
        if (halt_fd == -1) {
            std::perror("open halt_fifo");
            close(trades_fd);
            return 1;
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
        while (status == 0) {
            const ssize_t count = read(trades_fd, buffer, sizeof buffer);
            if (count == 0) {
                std::cout << "OFFLINE\n" << std::flush;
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
            while ((newline = pending.find('\n', start)) != std::string::npos) {
                if (!log_trade_price(pending.substr(start, newline - start), logger_fd)) {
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
