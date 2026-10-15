#pragma once

#include "eventindex.h"
#include "logstorage.h"

#include <cstdint>
#include <optional>
#include <vector>

class MessageLog {
public:
    explicit MessageLog(const std::string& path);

    int append(const std::string& key, const std::string& value);
    int append(const std::string& key, const std::string& value,
               const std::string& type, std::int64_t eventTimeMs);
    std::vector<Message> readFrom(int offset, int maxMessages) const;
    std::optional<Message> latest(const std::string& userId) const;
    std::vector<Message> findEvents(
        const std::string& userId,
        const std::string& type,
        std::int64_t fromMs,
        std::int64_t toMs,
        int limit
    ) const;

private:
    LogStorage storage_;
    EventIndex index_;
};
