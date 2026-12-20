#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <vector>

namespace exchange {

enum class DeadlockMode { Banker, Detection };
enum class Decision { Granted, Waiting, Aborted };

// Each account owns one cash lock and one shares lock. A trade needs the
// buyer's cash lock and the seller's shares lock until its settler exits.
class ResourceManager {
public:
    ResourceManager(int accounts, DeadlockMode mode)
        : mode_(mode), owners_(accounts * 2, 0) {}

    Decision request(std::uint64_t id, int buyer, int seller) {
        if (buyer < 0 || seller < 0 || buyer * 2 >= static_cast<int>(owners_.size()) ||
            seller * 2 >= static_cast<int>(owners_.size())) {
            throw std::invalid_argument("unknown account");
        }
        return request_resources(id, {buyer * 2, seller * 2 + 1});
    }

    // The benchmark may choose any two locks to force a wait-for cycle.
    Decision request_resources(std::uint64_t id, const std::vector<int> &needed) {
        if (id == 0 || needed.empty() || needed.size() > 2 ||
            (needed.size() == 2 && needed[0] == needed[1]) ||
            std::any_of(needed.begin(), needed.end(), [&](int resource) {
                return resource < 0 || resource >= static_cast<int>(owners_.size());
            })) {
            throw std::invalid_argument("invalid resource request");
        }
        auto [entry, inserted] = tasks_.try_emplace(id, Task{needed});
        if (!inserted && entry->second.needed != needed) {
            if (entry->second.needed.size() != 1 || needed.size() != 2 ||
                entry->second.needed[0] != needed[0]) {
                throw std::invalid_argument("trade reused with different resources");
            }
            entry->second.needed = needed;
        }
        if (mode_ == DeadlockMode::Banker) {
            for (int resource : needed) {
                if (owners_[resource] != 0 && owners_[resource] != id) return Decision::Waiting;
            }
            for (int resource : needed) owners_[resource] = id;
            if (!safe_state()) {
                for (int resource : needed) owners_[resource] = 0;
                return Decision::Waiting;
            }
            return Decision::Granted;
        }

        // Detection may hold one lock while waiting for another. The graph
        // check aborts the newest trade if that creates a cycle.
        for (int resource : needed) {
            if (owners_[resource] == 0) owners_[resource] = id;
        }
        if (cycle_exists()) {
            release(id);
            return Decision::Aborted;
        }
        for (int resource : needed) {
            if (owners_[resource] != id) return Decision::Waiting;
        }
        return Decision::Granted;
    }

    void release(std::uint64_t id) {
        for (auto &owner : owners_) {
            if (owner == id) owner = 0;
        }
        tasks_.erase(id);
    }

private:
    struct Task {
        std::vector<int> needed;
    };

    bool safe_state() const {
        std::vector<std::uint64_t> work = owners_;
        std::map<std::uint64_t, bool> finished;
        for (const auto &[id, task] : tasks_) finished[id] = false;
        bool progress;
        do {
            progress = false;
            for (const auto &[id, task] : tasks_) {
                if (finished[id]) continue;
                const bool can_finish = std::all_of(task.needed.begin(), task.needed.end(),
                    [&](int resource) { return work[resource] == 0 || work[resource] == id; });
                if (!can_finish) continue;
                for (auto &owner : work) {
                    if (owner == id) owner = 0;
                }
                finished[id] = true;
                progress = true;
            }
        } while (progress);
        return std::all_of(finished.begin(), finished.end(),
            [](const auto &entry) { return entry.second; });
    }

    bool cycle_exists() const {
        std::map<std::uint64_t, int> colors;
        for (const auto &[id, task] : tasks_) colors[id] = 0;
        for (const auto &[id, task] : tasks_) {
            if (colors[id] == 0 && visit(id, colors)) return true;
        }
        return false;
    }

    bool visit(std::uint64_t id, std::map<std::uint64_t, int> &colors) const {
        colors[id] = 1;
        for (int resource : tasks_.at(id).needed) {
            const auto owner = owners_[resource];
            if (owner == 0 || owner == id) continue;
            if (colors[owner] == 1 || (colors[owner] == 0 && visit(owner, colors))) return true;
        }
        colors[id] = 2;
        return false;
    }

    DeadlockMode mode_;
    std::vector<std::uint64_t> owners_;
    std::map<std::uint64_t, Task> tasks_;
};

} // namespace exchange
