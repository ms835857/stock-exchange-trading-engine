#pragma once

#include <array>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>

#include "common/protocol.hpp"

namespace member1 {

enum class SchedulingPolicy { FCFS, RoundRobin };

class OrderQueue {
public:
    void push(exchange::Order order) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queues_[static_cast<std::size_t>(order.trader)].push_back(std::move(order));
        }
        condition_.notify_one();
    }

    bool pop(exchange::Order &order, SchedulingPolicy policy) {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return stopped_ || has_order(); });
        if (!has_order()) {
            return false;
        }

        if (policy == SchedulingPolicy::FCFS) {
            for (auto &queue : queues_) {
                if (!queue.empty()) {
                    order = std::move(queue.front());
                    queue.pop_front();
                    return true;
                }
            }
        } else {
            for (std::size_t offset = 0; offset < queues_.size(); ++offset) {
                const std::size_t index = (round_robin_cursor_ + offset) % queues_.size();
                if (!queues_[index].empty()) {
                    order = std::move(queues_[index].front());
                    queues_[index].pop_front();
                    round_robin_cursor_ = (index + 1) % queues_.size();
                    return true;
                }
            }
        }
        return false;
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
        }
        condition_.notify_all();
    }

private:
    bool has_order() const {
        for (const auto &queue : queues_) {
            if (!queue.empty()) {
                return true;
            }
        }
        return false;
    }

    std::array<std::deque<exchange::Order>, exchange::trader_count> queues_;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::size_t round_robin_cursor_ = 0;
    bool stopped_ = false;
};

} // namespace member1
