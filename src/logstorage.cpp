#include "logstorage.h"

#include "logger.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#include <fcntl.h>
#include <unistd.h>

namespace {
struct ReadHandle {
    int fd;

    explicit ReadHandle(const std::string& path)
        : fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC)) {
        if (fd < 0) {
            throw std::runtime_error("Could not open log file: " + path);
        }
    }

    ~ReadHandle() { ::close(fd); }
};

class ReadHandlePool {
public:
    std::shared_ptr<ReadHandle> acquire(const std::string& path) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto found = handles_.find(path);
        if (found != handles_.end()) {
            ++found->second.frequency;
            found->second.lastUsed = ++clock_;
            return found->second.handle;
        }

        auto handle = std::make_shared<ReadHandle>(path);
        if (handles_.size() == 64) {
            const auto victim = std::min_element(handles_.begin(), handles_.end(),
                [](const auto& a, const auto& b) {
                    return a.second.frequency < b.second.frequency ||
                        (a.second.frequency == b.second.frequency &&
                         a.second.lastUsed < b.second.lastUsed);
                });
            handles_.erase(victim);
        }
        handles_.emplace(path, Entry{handle, 1, ++clock_});
        return handle;
    }

private:
    struct Entry {
        std::shared_ptr<ReadHandle> handle;
        std::uint64_t frequency;
        std::uint64_t lastUsed;
    };

    std::mutex mutex_;
    std::unordered_map<std::string, Entry> handles_;
    std::uint64_t clock_ = 0;
};

ReadHandlePool& readHandles() {
    static ReadHandlePool pool;
    return pool;
}

Message readRecord(std::istream& file, const std::string& path) {
    Message message{};
    if (file.peek() == 'v') {
        std::string version;
        file >> version >> message.offset
             >> std::quoted(message.key)
             >> std::quoted(message.value)
             >> std::quoted(message.type)
             >> message.eventTimeMs
             >> message.userSequence;
        if (version != "v2") {
            throw std::runtime_error("Unknown log format: " + path);
        }
    } else {
        file >> message.offset
             >> std::quoted(message.key)
             >> std::quoted(message.value);
    }
    if (!file) {
        throw std::runtime_error("Corrupt log record: " + path);
    }
    std::string tail;
    std::getline(file, tail);
    if (tail.find_first_not_of(" \t\r") != std::string::npos) {
        throw std::runtime_error("Unexpected log data: " + path);
    }
    return message;
}
}

LogStorage::LogStorage(const std::string& path)
    : path_(std::filesystem::absolute(path).string()) {}

std::uint64_t LogStorage::size() const {
    if (!std::filesystem::exists(path_)) {
        return 0;
    }
    return std::filesystem::file_size(path_);
}

LogStorage::Position LogStorage::append(const Message& message) {
    std::ofstream file(path_, std::ios::app | std::ios::binary);
    if (!file) {
        logEvent("ERROR", "log_open_failed", " path=", path_);
        throw std::runtime_error("Could not open log file: " + path_);
    }
    const auto start = file.tellp();
    file << "v2 " << message.offset << ' '
         << std::quoted(message.key) << ' '
         << std::quoted(message.value) << ' '
         << std::quoted(message.type) << ' '
         << message.eventTimeMs << ' '
         << message.userSequence << '\n';
    file.flush();
    const auto end = file.tellp();
    if (!file || start < 0 || end < start) {
        logEvent("ERROR", "log_append_failed", " path=", path_);
        throw std::runtime_error("Could not write log file: " + path_);
    }
    return {static_cast<std::uint64_t>(start), static_cast<std::uint64_t>(end)};
}

Message LogStorage::readAt(Position position) const {
    if (position.end <= position.start ||
        position.end > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) {
        throw std::runtime_error("Invalid log position: " + path_);
    }
    auto handle = readHandles().acquire(path_);
    std::string bytes(position.end - position.start, '\0');
    std::size_t read = 0;
    while (read < bytes.size()) {
        const auto count = std::min(bytes.size() - read,
            static_cast<std::size_t>(std::numeric_limits<ssize_t>::max()));
        const auto result = ::pread(handle->fd, bytes.data() + read, count,
                                    static_cast<off_t>(position.start + read));
        if (result < 0 && errno == EINTR) {
            continue;
        }
        if (result <= 0) {
            throw std::runtime_error("Could not read log file: " + path_ +
                                     (result < 0 ? ": " + std::string(std::strerror(errno)) : ""));
        }
        read += static_cast<std::size_t>(result);
    }
    std::istringstream input(bytes);
    auto message = readRecord(input, path_);
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Index spans multiple log records: " + path_);
    }
    return message;
}

void LogStorage::scanFrom(
    std::uint64_t position,
    const std::function<void(Message&, Position)>& visit
) const {
    const auto endOfFile = size();
    if (position == endOfFile) {
        return;
    }
    std::ifstream file(path_, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(position));
    if (!file) {
        throw std::runtime_error("Could not seek log file: " + path_);
    }
    while (true) {
        file >> std::ws;
        if (file.eof()) {
            break;
        }
        const auto start = static_cast<std::uint64_t>(file.tellg());
        Message message = readRecord(file, path_);
        const auto next = file.tellg();
        const auto end = next < 0 ? endOfFile : static_cast<std::uint64_t>(next);
        visit(message, {start, end});
    }
}
