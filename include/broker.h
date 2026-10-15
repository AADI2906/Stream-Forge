#pragma once

#include "messagelog.h"

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

struct PublishResult {
    int messageLogId;
    int offset;
};

class Broker {
public:
    void createTopic(const std::string& topic, int messageLogCount);

    PublishResult publish(
        const std::string& topic,
        const std::string& key,
        const std::string& value
    );
    PublishResult publish(
        const std::string& topic,
        const std::string& userId,
        const std::string& value,
        const std::string& type,
        std::int64_t eventTimeMs
    );

    std::optional<Message> latest(
        const std::string& topic,
        const std::string& userId
    ) const;

    std::vector<Message> findEvents(
        const std::string& topic,
        const std::string& userId,
        const std::string& type,
        std::int64_t fromMs,
        std::int64_t toMs,
        int limit
    ) const;

    std::vector<Message> consume(
        const std::string& topic,
        int messageLogId,
        int offset,
        int maxMessages
    ) const;

private:
    std::unordered_map<std::string, std::vector<MessageLog>> topics_;
};
