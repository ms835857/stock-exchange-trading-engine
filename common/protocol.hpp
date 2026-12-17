#pragma once

#include <cstdint>
#include <sstream>
#include <string>

namespace exchange {

inline constexpr const char *fifo_names[] = {"orders_fifo", "trades_fifo", "halt_fifo"};
inline constexpr const char *stocks[] = {"ABC", "XYZ", "PQR"};
inline constexpr int trader_count = 4;
inline constexpr std::size_t max_order_line = 256;

struct Order {
    std::string id;
    int trader = 0;
    int stock = 0;
    char side = '\0';
    int price = 0;
    int quantity = 0;
};

inline bool parse_order(const std::string &line, Order &order) {
    std::istringstream fields(line);
    std::string kind, trader, stock, side, extra;
    if (!(fields >> kind >> order.id >> trader >> stock >> side
                 >> order.price >> order.quantity) ||
        fields >> extra || kind != "ORDER" || (side != "B" && side != "S") ||
        order.price <= 0 || order.quantity <= 0 ||
        trader.size() != 2 || trader[0] != 'T' ||
        trader[1] < '0' || trader[1] >= '0' + trader_count) {
        return false;
    }

    for (int index = 0; index < 3; ++index) {
        if (stock == stocks[index]) {
            order.stock = index;
            order.trader = trader[1] - '0';
            order.side = side[0];
            return true;
        }
    }
    return false;
}

struct Trade {
    std::uint64_t id;
    int stock;
    int price;
    int quantity;
    int buyer;
    int seller;
    std::int64_t timestamp_ms;
};

inline std::string format_trade(const Trade &trade) {
    std::ostringstream line;
    line << "TRADE " << trade.id << ' ' << stocks[trade.stock] << ' '
         << trade.price << ' ' << trade.quantity << " T" << trade.buyer
         << " T" << trade.seller << ' ' << trade.timestamp_ms;
    return line.str();
}

} // namespace exchange
