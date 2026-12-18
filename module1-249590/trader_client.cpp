#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

int parse_trader(const std::string &value) {
    if (value.size() != 2 || value[0] != 'T' || value[1] < '0' || value[1] > '3') {
        throw std::invalid_argument("trader ID must be T0, T1, T2, or T3");
    }
    return value[1] - '0';
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc < 2 || argc > 3) {
            std::cerr << "Usage: " << argv[0] << " T1 [--volatile]\n";
            return EXIT_FAILURE;
        }

        const std::string trader_id = argv[1];
        parse_trader(trader_id);
        const bool is_volatile = argc == 3 && std::string(argv[2]) == "--volatile";
        if (argc == 3 && !is_volatile) {
            throw std::invalid_argument("unknown option: " + std::string(argv[2]));
        }

        const int first_price = is_volatile ? 80 : 100;
        std::cout << "ORDER " << trader_id << "-1 " << trader_id
                  << " ABC B " << first_price << " 10\n";
        std::cout << "ORDER " << trader_id << "-2 " << trader_id
                  << " XYZ S 200 5\n";
        std::cout.flush();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::cout << "ORDER " << trader_id << "-3 " << trader_id
                  << " PQR B " << (first_price + 20) << " 3\n";
        std::cout.flush();
        return EXIT_SUCCESS;
    } catch (const std::exception &error) {
        std::cerr << "trader_client: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
