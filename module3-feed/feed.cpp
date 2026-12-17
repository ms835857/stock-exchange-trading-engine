#include "common/fifo_util.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <exception>
#include <iostream>

#include <fcntl.h>
#include <unistd.h>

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
        exchange::FifoDirectory fifos(argc == 2 ? argv[1] : "/tmp/b17");
        fifos.prepare();

        // Match the startup order used by the Engine and Gateway.
        const int trades_fd = open(fifos.path("trades_fifo").c_str(), O_RDONLY);
        if (trades_fd == -1) {
            std::perror("open trades_fifo");
            return 1;
        }

        const int halt_fd = open(fifos.path("halt_fifo").c_str(), O_WRONLY);
        if (halt_fd == -1) {
            std::perror("open halt_fifo");
            close(trades_fd);
            return 1;
        }

        int status = 0;
        char buffer[4096];
        while (true) {
            const ssize_t count = read(trades_fd, buffer, sizeof buffer);
            if (count == 0) {
                std::cout << "OFFLINE\n" << std::flush;
                break;
            }
            if (count < 0 && errno != EINTR) {
                std::perror("read trades_fifo");
                status = 1;
                break;
            }
            // The next milestone will process the bytes read from the Engine.
        }

        close(halt_fd);
        close(trades_fd);
        return status;
    } catch (const std::exception &error) {
        std::cerr << "feed: " << error.what() << '\n';
        return 1;
    }
}
