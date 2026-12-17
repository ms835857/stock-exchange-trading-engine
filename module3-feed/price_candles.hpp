#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace exchange {

struct PriceCandle {
    std::int64_t start_ms;
    int open;
    int high;
    int low;
    int close;
    std::uint64_t volume;
};

class CandleSeries {
public:
    std::optional<PriceCandle> add(int price, int quantity, std::int64_t timestamp_ms,
                                   std::int64_t received_ms) {
        const auto offset = timestamp_ms % interval_ms;
        const auto start = timestamp_ms - offset;
        if (start <= last_closed_start_ || (active_ && start < active_->start_ms)) {
            return std::nullopt;
        }

        std::optional<PriceCandle> completed;
        if (active_ && start > active_->start_ms) completed = close();
        if (!active_) {
            active_ = PriceCandle{start, price, price, price, price, static_cast<std::uint64_t>(quantity)};
            first_trade_ms_ = last_trade_ms_ = timestamp_ms;
            // Wait only the remainder of this event-time window. The monotonic
            // deadline works for recorded trade timestamps as well as live ones.
            deadline_ms_ = received_ms + interval_ms - offset;
            return completed;
        }

        active_->high = std::max(active_->high, price);
        active_->low = std::min(active_->low, price);
        active_->volume += quantity;
        if (timestamp_ms < first_trade_ms_) {
            first_trade_ms_ = timestamp_ms;
            active_->open = price;
        }
        if (timestamp_ms >= last_trade_ms_) {
            last_trade_ms_ = timestamp_ms;
            active_->close = price;
        }
        return completed;
    }

    std::optional<std::int64_t> deadline() const {
        if (!active_) return std::nullopt;
        return deadline_ms_;
    }

    std::optional<PriceCandle> close() {
        if (!active_) return std::nullopt;
        auto completed = active_;
        last_closed_start_ = completed->start_ms;
        active_.reset();
        return completed;
    }

private:
    static constexpr std::int64_t interval_ms = 5000;
    std::optional<PriceCandle> active_;
    std::int64_t first_trade_ms_ = 0;
    std::int64_t last_trade_ms_ = 0;
    std::int64_t last_closed_start_ = -1;
    std::int64_t deadline_ms_ = 0;
};

} // namespace exchange
