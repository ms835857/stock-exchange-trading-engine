#pragma once

#include <cerrno>
#include <filesystem>
#include <stdexcept>
#include <system_error>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include "common/protocol.hpp"

namespace exchange {

class FifoDirectory {
public:
    explicit FifoDirectory(std::filesystem::path directory) : directory_(std::move(directory)) {}

    FifoDirectory(const FifoDirectory &) = delete;
    FifoDirectory &operator=(const FifoDirectory &) = delete;

    ~FifoDirectory() {
        for (const auto &fifo : created_) {
            unlink(fifo.c_str());
        }
    }

    void prepare() {
        std::filesystem::create_directories(directory_);
        created_.reserve(std::size(fifo_names));
        for (const auto *name : fifo_names) {
            auto fifo = path(name);
            if (mkfifo(fifo.c_str(), 0600) == 0) {
                created_.push_back(std::move(fifo));
                continue;
            }
            if (errno != EEXIST) {
                throw std::system_error(errno, std::generic_category(), fifo.string());
            }
            struct stat status {};
            if (lstat(fifo.c_str(), &status) == -1 || !S_ISFIFO(status.st_mode)) {
                throw std::runtime_error(fifo.string() + " must be a FIFO");
            }
        }
    }

    std::filesystem::path path(const char *name) const { return directory_ / name; }

private:
    std::filesystem::path directory_;
    std::vector<std::filesystem::path> created_;
};

} // namespace exchange
