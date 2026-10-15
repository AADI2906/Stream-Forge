#pragma once

#include "message.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

struct DatabaseCloser {
    void operator()(sqlite3* database) const;
};

struct StatementCloser {
    void operator()(sqlite3_stmt* statement) const;
};

class EventIndex {
public:
    struct Location {
        std::uint64_t start;
        std::uint64_t end;
        int sequence;
    };

    explicit EventIndex(const std::string& path);
    EventIndex(EventIndex&&) noexcept = default;
    EventIndex& operator=(EventIndex&&) noexcept = default;
    EventIndex(const EventIndex&) = delete;
    EventIndex& operator=(const EventIndex&) = delete;

    void begin();
    void commit();
    void record(const Message& message, std::uint64_t start, std::uint64_t end);
    int count() const;
    std::uint64_t byteEnd() const;
    int nextSequence(const std::string& userId) const;
    std::optional<Location> latest(const std::string& userId) const;
    std::vector<Location> find(const std::string& userId,
                                    const std::string& type,
                                    std::int64_t fromMs,
                                    std::int64_t toMs, int limit) const;
    std::vector<Location> readFrom(int offset, int limit) const;

private:
    std::unique_ptr<sqlite3, DatabaseCloser> database_;
    std::unique_ptr<sqlite3_stmt, StatementCloser> insert_;
};
