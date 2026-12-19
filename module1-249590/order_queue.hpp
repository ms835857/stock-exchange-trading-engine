#pragma once

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <semaphore.h>

#include "common/protocol.hpp"

namespace member1 {

enum class SchedulingPolicy { FCFS, RoundRobin };

class OrderQueue {
public:
    OrderQueue() {
        if (sem_init(&available_, 0, 0) == -1) {
            throw std::system_error(errno, std::generic_category(), "sem_init");
        }
    }

    ~OrderQueue() {
        sem_destroy(&available_);
    }

    void push(exchange::Order order) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_) {
            throw std::logic_error("Cannot enqueue after stopping the dispatcher");
        }
        auto &queue = queues_.at(static_cast<std::size_t>(order.trader));
        queue.push_back({next_arrival_++, std::move(order)});
        if (sem_post(&available_) == -1) {
            const int error = errno;
            queue.pop_back();
            throw std::system_error(error, std::generic_category(), "sem_post");
        }
    }

    bool pop(exchange::Order &order, SchedulingPolicy policy) {
        while (sem_wait(&available_) == -1) {
            if (errno != EINTR) {
                throw std::system_error(errno, std::generic_category(), "sem_wait");
            }
        }

        std::lock_guard<std::mutex> lock(mutex_);
        auto *selected = static_cast<std::deque<PendingOrder> *>(nullptr);
        if (policy == SchedulingPolicy::FCFS) {
            for (auto &queue : queues_) {
                if (!queue.empty() &&
                    (!selected || queue.front().arrival < selected->front().arrival)) {
                    selected = &queue;
                }
            }
        } else {
            for (std::size_t offset = 0; offset < queues_.size(); ++offset) {
                const std::size_t index = (round_robin_cursor_ + offset) % queues_.size();
                if (!queues_[index].empty()) {
                    selected = &queues_[index];
                    round_robin_cursor_ = (index + 1) % queues_.size();
                    break;
                }
            }
        }
        if (!selected) {
            return false;
        }
        order = std::move(selected->front().order);
        selected->pop_front();
        return true;
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_) {
            return;
        }
        stopped_ = true;
        // One extra wakeup lets the single dispatcher exit after draining the queue.
        if (sem_post(&available_) == -1) {
            throw std::system_error(errno, std::generic_category(), "sem_post");
        }
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t total = 0;
        for (const auto &queue : queues_) {
            total += queue.size();
        }
        return total;
    }

private:
    struct PendingOrder {
        std::uint64_t arrival;
        exchange::Order order;
    };

    std::array<std::deque<PendingOrder>, exchange::trader_count> queues_;
    mutable std::mutex mutex_;
    sem_t available_{};
    std::uint64_t next_arrival_ = 0;
    std::size_t round_robin_cursor_ = 1;
    bool stopped_ = false;
};

} // namespace member1
