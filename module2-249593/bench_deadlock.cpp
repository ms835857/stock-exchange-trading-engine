#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <random>
#include <vector>

#include "resource_manager.hpp"

using exchange::DeadlockMode;
using exchange::Decision;
using exchange::ResourceManager;

static double measure(int accounts, DeadlockMode mode) {
    ResourceManager manager(accounts, mode);
    std::mt19937 generator(42);
    std::uniform_int_distribution<int> account(0, accounts - 1);
    std::vector<std::uint64_t> active;
    std::chrono::nanoseconds elapsed{};
    for (std::uint64_t id = 1; id <= 10'000; ++id) {
        const int buyer = account(generator);
        const int seller = account(generator);
        const auto start = std::chrono::steady_clock::now();
        const Decision decision = manager.request(id, buyer, seller);
        elapsed += std::chrono::steady_clock::now() - start;
        if (decision == Decision::Granted) {
            active.push_back(id);
        } else if (decision == Decision::Waiting) {
            manager.release(id);
        }
        if (active.size() == static_cast<std::size_t>(accounts / 2)) {
            manager.release(active.front());
            active.erase(active.begin());
        }
    }
    return static_cast<double>(elapsed.count()) / 10'000.0 / 1000.0;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        std::cerr << "Usage: bench_deadlock output.csv\n";
        return 2;
    }
    std::ofstream csv(argv[1]);
    if (!csv) return 1;
    csv << "N,banker_us,waitfor_us\n";
    for (int accounts : std::array<int, 5>{4, 8, 16, 32, 64}) {
        csv << accounts << ',' << measure(accounts, DeadlockMode::Banker) << ','
            << measure(accounts, DeadlockMode::Detection) << '\n';
    }
    return csv ? 0 : 1;
}
