#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv) {
    std::string trade;
    if (argc != 2 || !std::getline(std::cin, trade) || trade.rfind("TRADE ", 0) != 0) {
        std::cerr << "settler: expected one trade and a log path\n";
        return 2;
    }

    int delay_ms = 100;
    if (const char *configured = std::getenv("SETTLER_DELAY_MS")) {
        delay_ms = std::atoi(configured);
        if (delay_ms < 0 || delay_ms > 5000) return 2;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
    const int log = open(argv[1], O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (log == -1) {
        std::cerr << "settler: " << std::strerror(errno) << '\n';
        return 1;
    }
    const std::string record = "SETTLED " + trade + '\n';
    const ssize_t written = write(log, record.data(), record.size());
    const int write_error = written == -1 ? errno : 0;
    const int close_result = close(log);
    if (written != static_cast<ssize_t>(record.size()) || close_result == -1) {
        const int error = write_error != 0 ? write_error : errno;
        std::cerr << "settler: " << std::strerror(error) << '\n';
        return 1;
    }
    return 0;
}
