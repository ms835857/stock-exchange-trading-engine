#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <array>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>

#include "common/fifo_util.hpp"
#include "common/protocol.hpp"
#include "module1-249590/order_queue.hpp"

namespace {

volatile std::sig_atomic_t running = 1;
volatile std::sig_atomic_t stats_due = 0;
volatile std::sig_atomic_t accepted_orders = 0;
volatile std::sig_atomic_t rejected_orders = 0;

void handle_sigint(int) {
    running = 0;
}

void handle_sigalrm(int) {
    stats_due = 1;
    alarm(1);
}

int open_orders_writer(const std::filesystem::path &path) {
    while (running) {
        const int fd = open(path.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) {
            return fd;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != ENXIO) {
            throw std::system_error(errno, std::generic_category(),
                                    "open orders_fifo for writing");
        }
        poll(nullptr, 0, 100);
    }
    return -1;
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
        if (argument == "--spawn-traders") {
            continue;
        }
        if (argument == "--interactive") {
            continue;
        }
        if (argument == "--forward") {
            continue;
        }
        if (argument == "--rr") {
            continue;
        }
        if (argument == "--directory" && index + 1 < argc) {
            directory = argv[++index];
            continue;
        }
        throw std::invalid_argument("unknown or incomplete argument: " + argument);
    }
    return directory;
}

struct TraderProcess {
    pid_t pid = -1;
    int output_fd = -1;
};

TraderProcess start_trader(const std::string &program, const std::string &trader_id,
                           pid_t group_id) {
    int pipe_fds[2]{};
    if (pipe(pipe_fds) == -1) {
        throw std::system_error(errno, std::generic_category(), "pipe");
    }

    const pid_t child = fork();
    if (child == -1) {
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        throw std::system_error(errno, std::generic_category(), "fork");
    }

    if (child == 0) {
        close(pipe_fds[0]);
        if (setpgid(0, group_id > 0 ? group_id : 0) == -1) {
            _exit(127);
        }
        if (dup2(pipe_fds[1], STDOUT_FILENO) == -1) {
            _exit(127);
        }
        close(pipe_fds[1]);
        execl(program.c_str(), program.c_str(), trader_id.c_str(), static_cast<char *>(nullptr));
        _exit(127);
    }

    close(pipe_fds[1]);
    const pid_t target_group = group_id > 0 ? group_id : child;
    setpgid(child, target_group);
    return {child, pipe_fds[0]};
}

void stop_traders(std::vector<TraderProcess> &traders, pid_t group_id) {
    if (group_id > 0) {
        killpg(group_id, SIGTERM);
    }
    for (auto &trader : traders) {
        if (trader.pid > 0) {
            waitpid(trader.pid, nullptr, 0);
        }
        if (trader.output_fd >= 0) {
            close(trader.output_fd);
        }
    }
}

void write_order(int orders_fd, const exchange::Order &order) {
    if (orders_fd < 0) {
        return;
    }
    const std::string line = "ORDER " + order.id + " T" +
        std::to_string(order.trader) + " " + exchange::stocks[order.stock] + " " +
        order.side + " " + std::to_string(order.price) + " " +
        std::to_string(order.quantity) + '\n';
    const char *cursor = line.data();
    std::size_t remaining = line.size();
    while (remaining > 0) {
        const ssize_t written = write(orders_fd, cursor, remaining);
        if (written == -1 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            std::cerr << "gateway: orders FIFO reader disconnected\n";
            return;
        }
        cursor += written;
        remaining -= static_cast<std::size_t>(written);
    }
}

void process_order_line(const std::string &line, int orders_fd,
                        member1::OrderQueue *queue) {
    exchange::Order order;
    if (!exchange::parse_order(line, order)) {
        ++rejected_orders;
        std::cout << "REJ ? INVALID_ORDER\n" << std::flush;
        return;
    }
    ++accepted_orders;
    std::cout << "ACC " << order.id << '\n' << line << '\n' << std::flush;
    if (queue != nullptr) {
        queue->push(std::move(order));
    } else {
        write_order(orders_fd, order);
    }
}

void print_stats_if_due() {
    if (!stats_due) {
        return;
    }
    stats_due = 0;
    std::cout << "STAT 0 0 " << accepted_orders << ' ' << rejected_orders << '\n'
              << std::flush;
}

void write_control(int orders_fd, const char *command) {
    if (orders_fd >= 0) {
        const std::string line = std::string(command) + '\n';
        const ssize_t result = write(orders_fd, line.data(), line.size());
        (void)result;
    }
}

} // namespace

int main(int argc, char **argv) {
    try {
        const auto directory = parse_directory(argc, argv);
        bool spawn_traders = false;
        bool interactive = false;
        bool forward = false;
        bool round_robin = false;
        for (int index = 1; index < argc; ++index) {
            spawn_traders = spawn_traders || std::string(argv[index]) == "--spawn-traders";
            interactive = interactive || std::string(argv[index]) == "--interactive";
            forward = forward || std::string(argv[index]) == "--forward";
            round_robin = round_robin || std::string(argv[index]) == "--rr";
        }
        std::signal(SIGPIPE, SIG_IGN);
        std::signal(SIGINT, handle_sigint);
        std::signal(SIGALRM, handle_sigalrm);
        alarm(1);

        exchange::FifoDirectory fifos(directory);
        fifos.prepare();

        int orders_fd = -1;
        if (forward) {
            orders_fd = open_orders_writer(fifos.path("orders_fifo"));
            if (orders_fd == -1) {
                std::cout << "GATEWAY_STOPPED\n";
                return EXIT_SUCCESS;
            }
        }

        std::cout << "GATEWAY_READY " << directory << '\n';
        std::cout << "Press Ctrl-C to shut down.\n";

        std::vector<TraderProcess> traders;
        pid_t trader_group_id = -1;
        if (spawn_traders) {
            for (int trader = 1; trader <= 3; ++trader) {
                traders.push_back(start_trader("./trader_client", "T" + std::to_string(trader),
                                               trader_group_id));
                if (trader_group_id < 0) {
                    trader_group_id = traders.back().pid;
                }
            }
        }

        int halt_fd = -1;
        if (spawn_traders) {
            halt_fd = open(fifos.path("halt_fifo").c_str(), O_RDONLY | O_NONBLOCK);
        }

        std::vector<std::string> input_buffers(traders.size());
        std::string halt_buffer;
        member1::OrderQueue order_queue;
        std::thread dispatcher;
        if (forward) {
            const auto policy = round_robin ? member1::SchedulingPolicy::RoundRobin
                                            : member1::SchedulingPolicy::FCFS;
            dispatcher = std::thread([&order_queue, orders_fd, policy] {
                exchange::Order order;
                while (order_queue.pop(order, policy)) {
                    write_order(orders_fd, order);
                }
            });
        }

        if (interactive && traders.empty()) {
            std::string line;
            while (running && std::getline(std::cin, line)) {
                process_order_line(line, orders_fd, forward ? &order_queue : nullptr);
                print_stats_if_due();
            }
        }

        while (running && !traders.empty()) {
            std::array<struct pollfd, 4> poll_fds{};
            for (std::size_t index = 0; index < traders.size(); ++index) {
                poll_fds[index] = {traders[index].output_fd, POLLIN, 0};
            }
            const nfds_t poll_count = traders.size() + (halt_fd >= 0 ? 1 : 0);
            if (halt_fd >= 0) {
                poll_fds[traders.size()] = {halt_fd, POLLIN, 0};
            }
            poll(poll_fds.data(), poll_count, 200);
            print_stats_if_due();
            for (std::size_t index = 0; index < traders.size(); ++index) {
                if ((poll_fds[index].revents & POLLIN) == 0) {
                    continue;
                }
                char buffer[256]{};
                const ssize_t count = read(traders[index].output_fd, buffer, sizeof(buffer) - 1);
                if (count > 0) {
                    buffer[count] = '\0';
                    input_buffers[index] += buffer;
                    std::size_t newline = 0;
                    while ((newline = input_buffers[index].find('\n')) != std::string::npos) {
                        process_order_line(input_buffers[index].substr(0, newline), orders_fd,
                                           forward ? &order_queue : nullptr);
                        input_buffers[index].erase(0, newline + 1);
                    }
                }
            }
            if (halt_fd >= 0 && (poll_fds[traders.size()].revents & POLLIN) != 0) {
                char buffer[128]{};
                const ssize_t count = read(halt_fd, buffer, sizeof(buffer) - 1);
                if (count > 0) {
                    halt_buffer.append(buffer, static_cast<std::size_t>(count));
                    std::size_t newline = 0;
                    while ((newline = halt_buffer.find('\n')) != std::string::npos) {
                        const std::string command = halt_buffer.substr(0, newline);
                        halt_buffer.erase(0, newline + 1);
                        if (command == "HALT") {
                            if (trader_group_id > 0) {
                                killpg(trader_group_id, SIGSTOP);
                            }
                            write_control(orders_fd, "HALT");
                            std::cout << "HALTED 1\n" << std::flush;
                        } else if (command == "RESUME") {
                            if (trader_group_id > 0) {
                                killpg(trader_group_id, SIGCONT);
                            }
                            write_control(orders_fd, "RESUME");
                            std::cout << "HALTED 0\n" << std::flush;
                        }
                    }
                }
            }
            for (const auto &trader : traders) {
                waitpid(trader.pid, nullptr, WNOHANG);
            }
        }

        if (!traders.empty()) {
            stop_traders(traders, trader_group_id);
        } else if (!interactive) {
            while (running) {
                pause();
                print_stats_if_due();
            }
        }

        if (orders_fd >= 0) {
            order_queue.stop();
            if (dispatcher.joinable()) {
                dispatcher.join();
            }
            close(orders_fd);
        }
        if (halt_fd >= 0) {
            close(halt_fd);
        }

        std::cout << "GATEWAY_STOPPED\n";
    } catch (const std::exception &error) {
        std::cerr << "gateway: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
