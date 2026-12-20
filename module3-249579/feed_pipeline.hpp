#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <variant>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#include <unistd.h>

#include "common/protocol.hpp"
#include "price_candles.hpp"

namespace {

struct StockSummary {
    int last = 0;
    int high = 0;
    int low = 0;
    std::uint64_t volume = 0;
    std::multimap<std::int64_t, int> recent_prices;
    exchange::CandleSeries candles;
};

using MarketSummary = std::array<StockSummary, std::size(exchange::stocks)>;

std::string format_tick(std::size_t index, const StockSummary &stock) {
    std::ostringstream line;
    line << "TICK " << exchange::stocks[index] << ' ' << stock.last << ' '
         << stock.high << ' ' << stock.low << ' ' << stock.volume << '\n';
    return line.str();
}

void write_snapshot(const MarketSummary &market) {
    const std::string temporary = "market_snapshot.txt." + std::to_string(getpid()) + ".tmp";
    std::ofstream snapshot(temporary);
    for (std::size_t index = 0; index < market.size(); ++index) {
        if (market[index].volume != 0) snapshot << format_tick(index, market[index]);
    }
    snapshot.close();
    if (!snapshot || std::rename(temporary.c_str(), "market_snapshot.txt") == -1) {
        std::cerr << "feed: cannot write market_snapshot.txt\n";
        std::remove(temporary.c_str());
    }
}

struct TradeUpdate {
    std::size_t stock;
    int price;
    int quantity;
    std::int64_t timestamp;
};

struct ManualHalt { bool halted; };
struct Threshold { double percent; };
struct Snapshot {};

using FeedEvent = std::variant<TradeUpdate, ManualHalt, Threshold, Snapshot>;

std::int64_t monotonic_ms() {
    struct timespec now {};
    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1) {
        throw std::system_error(errno, std::generic_category(), "read monotonic clock");
    }
    return static_cast<std::int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1'000'000;
}

struct QueuedEvent {
    FeedEvent value;
    std::int64_t received_ms;
};

std::optional<FeedEvent> parse_trade(const std::string &line) {
    std::istringstream fields(line);
    std::string kind, id, stock, buyer, seller, extra;
    TradeUpdate trade {};
    if (!(fields >> kind >> id >> stock >> trade.price >> trade.quantity
                 >> buyer >> seller >> trade.timestamp) ||
        kind != "TRADE" || trade.price <= 0 || trade.quantity <= 0 ||
        trade.timestamp < 0 || fields >> extra) {
        return std::nullopt;
    }
    const auto name = std::find(std::begin(exchange::stocks), std::end(exchange::stocks), stock);
    if (name == std::end(exchange::stocks)) return std::nullopt;
    trade.stock = static_cast<std::size_t>(name - std::begin(exchange::stocks));
    return trade;
}

std::optional<FeedEvent> parse_control(const std::string &line) {
    std::istringstream fields(line);
    std::string command, extra;
    fields >> command;
    if ((command == "HALT" || command == "RESUME") && !(fields >> extra)) {
        return ManualHalt{command == "HALT"};
    }
    double threshold;
    if (command == "THRESH" && fields >> threshold && std::isfinite(threshold) &&
        threshold > 0 && !(fields >> extra)) {
        return Threshold{threshold};
    }
    return std::nullopt;
}

class FeedPipeline {
public:
    FeedPipeline(int gateway, int logger) : gateway_fd_(gateway), logger_fd_(logger) {
        if (sem_init(&ready_, 0, 0) == -1) {
            throw std::system_error(errno, std::generic_category(), "sem_init");
        }
    }

    ~FeedPipeline() { sem_destroy(&ready_); }

    std::future<int> start() {
        auto result = finished_.get_future();
        pthread_attr_t attributes;
        int error = pthread_attr_init(&attributes);
        if (error != 0) throw std::system_error(error, std::generic_category(), "pthread_attr_init");

        error = pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        if (error == 0) {
            pthread_t builder;
            error = pthread_create(&builder, &attributes, &FeedPipeline::build, this);
        }
        pthread_attr_destroy(&attributes);
        if (error != 0) throw std::system_error(error, std::generic_category(), "start candle builder");
        return result;
    }

    void enqueue(FeedEvent event, std::int64_t received_ms = monotonic_ms()) {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            events_.push_back({event, received_ms});
        }
        sem_post(&ready_);
    }

    void finish(bool engine_offline) {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            engine_offline_ = engine_offline;
        }
        sem_post(&ready_);
    }

    void cancel() { cancelled_ = true; }

private:
    static void *build(void *context) {
        auto &pipeline = *static_cast<FeedPipeline *>(context);
        int result = 1;
        try {
            result = pipeline.consume();
        } catch (const std::exception &error) {
            std::cerr << "feed builder: " << error.what() << '\n';
        }
        pipeline.finished_.set_value_at_thread_exit(result);
        return nullptr;
    }

    int consume() {
        for (;;) {
            const int result = wait_for_work();
            if (cancelled_) return 0;
            if (result == -1) {
                if (errno == ETIMEDOUT) {
                    if (!close_due_candles(monotonic_ms())) return cancelled_ ? 0 : 1;
                    continue;
                }
                std::perror("wait for feed work");
                return 1;
            }

            std::optional<QueuedEvent> event;
            bool engine_offline = false;
            {
                std::lock_guard<std::mutex> lock(queue_mutex_);
                if (events_.empty()) {
                    engine_offline = engine_offline_;
                } else {
                    event = events_.front();
                    events_.pop_front();
                }
            }
            if (!event) {
                if (!engine_offline) return 0;
                if (!close_due_candles(monotonic_ms(), true)) return cancelled_ ? 0 : 1;
                const bool announced = publish(STDOUT_FILENO, "OFFLINE\n", "write OFFLINE");
                return announced || cancelled_ ? 0 : 1;
            }
            // Use the reader's receipt time so queued trades can still update
            // their candle when the builder briefly falls behind.
            if (!close_due_candles(event->received_ms) ||
                !std::visit([this, &event](const auto &value) {
                    return process(value, event->received_ms);
                }, event->value)) {
                return cancelled_ ? 0 : 1;
            }
        }
    }

    int wait_for_work() {
        std::optional<std::int64_t> next;
        for (const auto &stock : market_) {
            const auto deadline = stock.candles.deadline();
            if (deadline && (!next || *deadline < *next)) next = deadline;
        }

        int result;
        do {
            if (next) {
                const struct timespec deadline {static_cast<time_t>(*next / 1000),
                                                static_cast<long>((*next % 1000) * 1'000'000)};
                result = sem_clockwait(&ready_, CLOCK_MONOTONIC, &deadline);
            } else {
                result = sem_wait(&ready_);
            }
        } while (result == -1 && errno == EINTR);
        return result;
    }

    bool publish(int fd, const std::string &line, const char *destination) const {
        // All output records fit in PIPE_BUF. Retry a full pipe so SIGINT can
        // still stop the builder if a reader stops consuming output.
        while (!cancelled_) {
            const ssize_t written = write(fd, line.data(), line.size());
            if (written == static_cast<ssize_t>(line.size())) return true;
            if (written == -1 && errno == EINTR) continue;
            if (written == -1 && errno == EAGAIN) {
                struct pollfd sink {fd, POLLOUT, 0};
                if (poll(&sink, 1, 100) >= 0 || errno == EINTR) continue;
            }
            if (written == -1) {
                std::perror(destination);
            } else {
                std::cerr << "feed: incomplete " << destination << '\n';
            }
            return false;
        }
        return false;
    }

    bool publish_candle(std::size_t index, const exchange::PriceCandle &candle) const {
        std::ostringstream line;
        line << "CANDLE " << exchange::stocks[index] << ' ' << candle.start_ms << ' '
             << candle.open << ' ' << candle.high << ' ' << candle.low << ' '
             << candle.close << ' ' << candle.volume << '\n';
        return publish(STDOUT_FILENO, line.str(), "write CANDLE");
    }

    bool close_due_candles(std::int64_t now, bool closing = false) {
        for (std::size_t index = 0; index < market_.size(); ++index) {
            auto &candles = market_[index].candles;
            const auto deadline = candles.deadline();
            if (!deadline || (!closing && *deadline > now)) continue;
            const auto completed = candles.close();
            if (!publish_candle(index, *completed)) return false;
        }
        return true;
    }

    bool process(const TradeUpdate &trade, std::int64_t received_ms) {
        StockSummary &stock = market_[trade.stock];
        stock.last = trade.price;
        stock.high = std::max(stock.high, trade.price);
        stock.low = stock.volume == 0 ? trade.price : std::min(stock.low, trade.price);
        stock.volume += trade.quantity;

        if (const auto completed = stock.candles.add(trade.price, trade.quantity, trade.timestamp, received_ms)) {
            if (!publish_candle(trade.stock, *completed)) return false;
        }

        auto &prices = stock.recent_prices;
        const std::int64_t newest = prices.empty() ? trade.timestamp :
                                    std::max(trade.timestamp, prices.rbegin()->first);
        const std::int64_t cutoff = newest - 10'000;
        prices.erase(prices.begin(), prices.lower_bound(cutoff));
        if (trade.timestamp >= cutoff) prices.emplace(trade.timestamp, trade.price);

        const std::string update = std::string("PRICE ") + exchange::stocks[trade.stock] +
                                   ' ' + std::to_string(trade.price) + '\n';
        if (!publish(logger_fd_, update, "write to feed_logger") ||
            !publish(gateway_fd_, update, "write to halt_fifo") ||
            !publish(STDOUT_FILENO, format_tick(trade.stock, stock), "write TICK")) {
            return false;
        }

        if (halted_ || !threshold_ || trade.timestamp < cutoff) return true;
        const auto [low, high] = std::minmax_element(
            prices.begin(), prices.end(),
            [](const auto &left, const auto &right) { return left.second < right.second; });
        const double rise = (trade.price - low->second) * 100.0 / low->second;
        const double fall = (high->second - trade.price) * 100.0 / high->second;
        return std::max(rise, fall) <= *threshold_ || process(ManualHalt{true}, received_ms);
    }

    bool process(const ManualHalt &command, std::int64_t) {
        if (halted_ == command.halted) return true;
        if (!publish(gateway_fd_, command.halted ? "HALT\n" : "RESUME\n", "write to halt_fifo")) {
            return false;
        }
        halted_ = command.halted;
        return publish(STDOUT_FILENO, halted_ ? "HALTED 1\n" : "HALTED 0\n", "write HALTED");
    }

    bool process(const Threshold &threshold, std::int64_t) {
        threshold_ = threshold.percent;
        return true;
    }

    bool process(Snapshot, std::int64_t) const {
        write_snapshot(market_);
        return true;
    }

    int gateway_fd_;
    int logger_fd_;
    std::mutex queue_mutex_;
    std::deque<QueuedEvent> events_;
    sem_t ready_;
    bool engine_offline_ = false;
    std::atomic<bool> cancelled_{false};
    std::promise<int> finished_;

    // Only the builder accesses market state, via trade/control/snapshot events.
    MarketSummary market_ {};
    std::optional<double> threshold_;
    bool halted_ = false;
};

class InputLines {
public:
    template <typename Parser>
    ssize_t read_events(int fd, FeedPipeline &pipeline, Parser parse) {
        char buffer[4096];
        const ssize_t count = read(fd, buffer, sizeof buffer);
        if (count <= 0) return count;
        const auto received_ms = monotonic_ms();
        for (ssize_t index = 0; index < count; ++index) {
            const char byte = buffer[index];
            if (byte == '\n') {
                if (!discarding_) {
                    if (auto event = parse(pending_)) pipeline.enqueue(*event, received_ms);
                }
                pending_.clear();
                discarding_ = false;
            } else if (!discarding_) {
                if (pending_.size() == sizeof buffer) {
                    discarding_ = true;
                } else {
                    pending_ += byte;
                }
            }
        }
        return count;
    }

private:
    std::string pending_;
    bool discarding_ = false;
};

int read_inputs(int trades_fd, FeedPipeline &pipeline, const std::future<int> &builder,
                volatile std::sig_atomic_t &running,
                volatile std::sig_atomic_t &snapshot_requested, bool &engine_offline) {
    InputLines trades;
    InputLines controls;
    const int controls_fd = trades_fd == STDIN_FILENO ? -1 : STDIN_FILENO;
    struct pollfd inputs[] = {{trades_fd, POLLIN, 0}, {controls_fd, POLLIN, 0}};
    while (running && builder.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        if (snapshot_requested) {
            snapshot_requested = 0;
            pipeline.enqueue(Snapshot{});
        }
        const int ready = poll(inputs, std::size(inputs), 100);
        if (!running) break;
        if (ready == -1) {
            if (errno == EINTR) continue;
            std::perror("poll feed inputs");
            return 1;
        }
        if (inputs[1].revents != 0) {
            const ssize_t count = controls.read_events(STDIN_FILENO, pipeline, parse_control);
            if (count == 0 || (count == -1 && errno != EINTR && errno != EAGAIN)) {
                // A terminal-only run can continue after its control input closes.
                inputs[1].fd = -1;
            }
        }
        if (inputs[0].revents != 0) {
            const ssize_t count = trades.read_events(trades_fd, pipeline, parse_trade);
            if (count == 0) {
                engine_offline = true;
                break;
            }
            if (count == -1 && errno != EINTR && errno != EAGAIN) {
                std::perror("read trades_fifo");
                return 1;
            }
        }
    }
    return 0;
}

int run_pipeline(int trades_fd, int gateway_fd, int logger_fd,
                 volatile std::sig_atomic_t &running, volatile std::sig_atomic_t &snapshot_requested) {
    int output_flags = -1;
    try {
        // Make stdout interruptible too, including when it is a GUI pipe.
        output_flags = fcntl(STDOUT_FILENO, F_GETFL);
        if (output_flags == -1 || fcntl(STDOUT_FILENO, F_SETFL, output_flags | O_NONBLOCK) == -1 ||
            fcntl(gateway_fd, F_SETFL, O_NONBLOCK) == -1 ||
            fcntl(logger_fd, F_SETFL, O_NONBLOCK) == -1) {
            throw std::system_error(errno, std::generic_category(), "set feed output nonblocking");
        }

        FeedPipeline pipeline(gateway_fd, logger_fd);
        sigset_t signals, previous;
        sigemptyset(&signals);
        sigaddset(&signals, SIGINT);
        sigaddset(&signals, SIGUSR1);
        const int error = pthread_sigmask(SIG_BLOCK, &signals, &previous);
        if (error != 0) throw std::system_error(error, std::generic_category(), "pthread_sigmask");

        std::future<int> builder;
        try {
            builder = pipeline.start();
        } catch (...) {
            pthread_sigmask(SIG_SETMASK, &previous, nullptr);
            throw;
        }
        // The detached builder inherits the blocked signals. The reader handles them.
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);

        bool engine_offline = false;
        int status = 1;
        try {
            status = read_inputs(trades_fd, pipeline, builder, running, snapshot_requested, engine_offline);
        } catch (const std::exception &error) {
            std::cerr << "feed reader: " << error.what() << '\n';
        }
        if (!running || status != 0) pipeline.cancel();
        pipeline.finish(engine_offline);
        while (builder.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) {
            if (!running) pipeline.cancel();
        }
        const int builder_status = builder.get();
        fcntl(STDOUT_FILENO, F_SETFL, output_flags);
        return status == 0 ? builder_status : status;
    } catch (const std::exception &error) {
        if (output_flags != -1) fcntl(STDOUT_FILENO, F_SETFL, output_flags);
        std::cerr << "feed: " << error.what() << '\n';
        return 1;
    }
}

} // namespace
