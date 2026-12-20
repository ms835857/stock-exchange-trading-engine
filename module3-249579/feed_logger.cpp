#include <fstream>
#include <iostream>
#include <string>

int main() {
    std::ofstream history("price_history.txt", std::ios::app);
    if (!history) {
        std::cerr << "feed_logger: cannot open price_history.txt\n";
        return 1;
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        history << line << '\n' << std::flush;
        if (!history) {
            std::cerr << "feed_logger: cannot write price_history.txt\n";
            return 1;
        }
    }
    if (!std::cin.eof()) {
        std::cerr << "feed_logger: cannot read stdin\n";
        return 1;
    }

    history.close();
    if (!history) {
        std::cerr << "feed_logger: cannot close price_history.txt\n";
        return 1;
    }
}
