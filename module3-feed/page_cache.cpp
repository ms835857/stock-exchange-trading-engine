#include <charconv>
#include <cstddef>
#include <iostream>
#include <list>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

using Page = std::size_t;
enum class Policy { fifo, lru };

// A page ID represents a block of 50 historical price ticks. Each entry is a
// chart read of that page. Both policies start with an empty cache.
const std::vector<Page> chart_reads{1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5};

std::size_t count_faults(const std::vector<Page> &references, std::size_t frames, Policy policy) {
    std::list<Page> eviction_order;
    std::unordered_map<Page, std::list<Page>::iterator> resident;
    std::size_t faults = 0;

    for (Page page : references) {
        const auto hit = resident.find(page);
        if (hit != resident.end()) {
            if (policy == Policy::lru) {
                eviction_order.splice(eviction_order.end(), eviction_order, hit->second);
            }
            continue;
        }

        ++faults;
        if (resident.size() == frames) {
            resident.erase(eviction_order.front());
            eviction_order.pop_front();
        }
        resident.emplace(page, eviction_order.insert(eviction_order.end(), page));
    }
    return faults;
}

bool parse_number(std::string_view text, std::size_t &number) {
    if (text.empty()) return false;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, number);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

void emit_faults(const std::vector<Page> &references, std::size_t frames, bool csv) {
    const auto fifo = count_faults(references, frames, Policy::fifo);
    const auto lru = count_faults(references, frames, Policy::lru);
    if (csv) {
        std::cout << frames << ',' << fifo << ',' << lru << '\n';
    } else {
        std::cout << "FAULTS FIFO " << frames << ' ' << fifo << '\n'
                  << "FAULTS LRU " << frames << ' ' << lru << '\n';
    }
}

} // namespace

int main(int argc, char *argv[]) {
    const bool csv = argc == 2 && std::string_view(argv[1]) == "--csv";
    if (argc == 1 || csv) {
        if (csv) std::cout << "frames,fifo_faults,lru_faults\n";
        for (std::size_t frames = 1; frames <= 5; ++frames) {
            emit_faults(chart_reads, frames, csv);
        }
        return 0;
    }

    std::size_t frames;
    if (argc < 3 || std::string_view(argv[1]) != "--frames" ||
        !parse_number(argv[2], frames) || frames == 0) {
        std::cerr << "Usage: page_cache [--csv | --frames N [PAGE ...]]\n";
        return 1;
    }
    if (argc == 3) {
        emit_faults(chart_reads, frames, false);
        return 0;
    }

    std::vector<Page> references;
    for (int index = 3; index < argc; ++index) {
        Page page;
        if (!parse_number(argv[index], page)) {
            std::cerr << "page_cache: invalid page ID: " << argv[index] << '\n';
            return 1;
        }
        references.push_back(page);
    }
    emit_faults(references, frames, false);
}
