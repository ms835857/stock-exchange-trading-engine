#include <algorithm>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "order_queue.hpp"

namespace {

struct Arrival {
    int time_ms;
    int trader;
    int service_ms;
};

std::vector<Arrival> make_workload(int traders) {
    std::vector<Arrival> arrivals;
    for (int round = 0; round < 40; ++round) {
        const int start = round * 11;
        arrivals.push_back({start, 0, 4});
        if (traders > 1) {
            arrivals.push_back({start + 1, 0, 4});
        }
        for (int trader = 1; trader < traders; ++trader) {
            arrivals.push_back({start + trader + 1, trader, 2});
        }
    }
    return arrivals;
}

double mean_wait(const std::vector<Arrival> &arrivals, member1::SchedulingPolicy policy) {
    member1::OrderQueue queue;
    std::size_t next = 0;
    int now = 0;
    int total_wait = 0;
    for (std::size_t sent = 0; sent < arrivals.size(); ++sent) {
        if (sent == next) {
            now = std::max(now, arrivals[next].time_ms);
        }
        while (next < arrivals.size() && arrivals[next].time_ms <= now) {
            exchange::Order order;
            order.id = std::to_string(next);
            order.trader = arrivals[next].trader;
            queue.push(std::move(order));
            ++next;
        }
        exchange::Order order;
        queue.pop(order, policy);
        const Arrival &arrival = arrivals[std::stoul(order.id)];
        total_wait += now - arrival.time_ms;
        now += arrival.service_ms;
    }
    return static_cast<double>(total_wait) / arrivals.size();
}

} // namespace

int main() {
    using member1::SchedulingPolicy;
    std::cout << "traders,orders,fcfs_wait_ms,rr_wait_ms\n" << std::fixed << std::setprecision(3);
    for (int traders = 1; traders <= exchange::trader_count; ++traders) {
        const auto arrivals = make_workload(traders);
        std::cout << traders << ',' << arrivals.size() << ','
                  << mean_wait(arrivals, SchedulingPolicy::FCFS) << ','
                  << mean_wait(arrivals, SchedulingPolicy::RoundRobin) << '\n';
    }
}
