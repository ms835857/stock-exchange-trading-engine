#include "common/fifo_util.hpp"
#include "feed_pipeline.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>

#include <fcntl.h>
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

int open_fifo(const std::filesystem::path &path, int mode, const MarketSummary &market) {
    while (running) {
        if (snapshot_requested) {
            snapshot_requested = 0;
            write_snapshot(market);
        }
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

        const int status = run_pipeline(trades_fd, halt_fd, logger_fd, running, snapshot_requested);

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
