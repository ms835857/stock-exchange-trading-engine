#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <sstream>
#include <vector>

#include "common/protocol.hpp"

namespace exchange {

class MatchingEngine {
public:
    struct Result {
        bool accepted;
        std::vector<Trade> trades;
    };

    Result process_order(Order order) {
        Account &account = accounts_[order.trader];
        const auto cost = static_cast<std::int64_t>(order.price) * order.quantity;
        // Reserve funds or shares at order entry so resting orders stay funded.
        if (order.side == 'B') {
            if (account.cash < cost) {
                return {false, {}};
            }
            account.cash -= cost;
        } else {
            if (account.shares[order.stock] < order.quantity) {
                return {false, {}};
            }
            account.shares[order.stock] -= order.quantity;
        }

        auto &book = books_[order.stock];
        Result result{true, {}};
        if (order.side == 'B') {
            match(order, book.asks, std::greater_equal<int>{}, result.trades);
            if (order.quantity > 0) {
                book.bids.emplace(order.price, std::move(order));
            }
        } else {
            match(order, book.bids, std::less_equal<int>{}, result.trades);
            if (order.quantity > 0) {
                book.asks.emplace(order.price, std::move(order));
            }
        }
        return result;
    }

    std::string book_line(int stock) const {
        return std::string("BOOK ") + stocks[stock] + " BIDS " +
               depth(books_[stock].bids) + " ASKS " + depth(books_[stock].asks);
    }

    std::string balance_line(int trader) const {
        const auto &account = accounts_[trader];
        std::ostringstream line;
        line << "BAL T" << trader << ' ' << account.cash;
        for (int stock = 0; stock < 3; ++stock) {
            line << (stock == 0 ? ' ' : ',') << stocks[stock] << ':' << account.shares[stock];
        }
        return line.str();
    }

private:
    struct Account {
        std::int64_t cash = 1'000'000;
        std::array<int, 3> shares{1000, 1000, 1000};
    };

    struct Book {
        std::multimap<int, Order, std::greater<int>> bids;
        std::multimap<int, Order> asks;
    };

    template <typename Orders, typename Crosses>
    void match(Order &incoming, Orders &opposite, Crosses crosses, std::vector<Trade> &trades) {
        // begin() is the best price. A multimap preserves arrival order for equal prices.
        while (incoming.quantity > 0 && !opposite.empty()) {
            auto best = opposite.begin();
            Order &resting = best->second;
            if (!crosses(incoming.price, resting.price)) {
                break;
            }

            const Order &buy = incoming.side == 'B' ? incoming : resting;
            const Order &sell = incoming.side == 'S' ? incoming : resting;
            const int quantity = std::min(incoming.quantity, resting.quantity);
            const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            trades.push_back({next_trade_++, incoming.stock, resting.price, quantity,
                              buy.trader, sell.trader, timestamp});

            auto &buyer = accounts_[buy.trader];
            auto &seller = accounts_[sell.trader];
            buyer.cash += static_cast<std::int64_t>(buy.price - resting.price) * quantity;
            buyer.shares[incoming.stock] += quantity;
            seller.cash += static_cast<std::int64_t>(resting.price) * quantity;

            incoming.quantity -= quantity;
            resting.quantity -= quantity;
            if (resting.quantity == 0) {
                opposite.erase(best);
            }
        }
    }

    template <typename Orders>
    static std::string depth(const Orders &orders) {
        std::ostringstream line;
        for (auto first = orders.begin(); first != orders.end();) {
            const auto last = orders.upper_bound(first->first);
            const int price = first->first;
            std::int64_t quantity = 0;
            if (first != orders.begin()) {
                line << ',';
            }
            while (first != last) {
                quantity += first->second.quantity;
                ++first;
            }
            line << price << ':' << quantity;
        }
        return orders.empty() ? "-" : line.str();
    }

    std::array<Account, trader_count> accounts_;
    std::array<Book, 3> books_;
    std::uint64_t next_trade_ = 1;
};

} // namespace exchange
