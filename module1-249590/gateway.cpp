#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

#include <fcntl.h>
#include <unistd.h>

#include "common/fifo_util.hpp"

namespace {

volatile std::sig_atomic_t running = 1;

void handle_sigint(int) {
    running = 0;
}

void print_usage(const char *program) {
    std::cout << "Usage: " << program
              << " [--directory PATH]\n"
              << "Prepare the exchange FIFOs and wait for shutdown.\n";
}

std::filesystem::path parse_directory(int argc, char **argv) {
    std::filesystem::path directory = "/tmp/b17";
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--help") {
            print_usage(argv[0]);
            std::exit(EXIT_SUCCESS);
        }
        if (argument == "--directory" && index + 1 < argc) {
            directory = argv[++index];
            continue;
        }
        throw std::invalid_argument("unknown or incomplete argument: " + argument);
    }
    return directory;
}

} // namespace

int main(int argc, char **argv) {
    try {
        const auto directory = parse_directory(argc, argv);
        std::signal(SIGPIPE, SIG_IGN);
        std::signal(SIGINT, handle_sigint);

        exchange::FifoDirectory fifos(directory);
        fifos.prepare();

        std::cout << "GATEWAY_READY " << directory << '\n';
        std::cout << "Press Ctrl-C to shut down.\n";

        while (running) {
            pause();
        }

        std::cout << "GATEWAY_STOPPED\n";
    } catch (const std::exception &error) {
        std::cerr << "gateway: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
