#include "broker.h"

#include "logger.h"

#include <cctype>
#include <filesystem>
#include <functional>
#include <stdexcept>

void Broker::createTopic(
    const std::string& topic,
    int messageLogCount
) {
    if (topic.empty() || topic.size() > 249) {
        throw std::invalid_argument("Invalid topic name");
    }

    if (messageLogCount <= 0) {
        throw std::invalid_argument("Message log count must be positive");
    }

    for (unsigned char character : topic) {
        if (!std::isalnum(character) &&
            character != '.' &&
            character != '_' &&
            character != '-') {
            throw std::invalid_argument("Invalid topic name");
        }
    }

    auto existing = topics_.find(topic);
    if (existing != topics_.end()) {
        if (existing->second.size() != static_cast<std::size_t>(messageLogCount)) {
            throw std::invalid_argument("Topic already exists with a different log count");
        }
        logEvent("INFO", "topic_exists", " topic=", topic);
        return;
    }

    std::filesystem::create_directories("data");
    std::vector<MessageLog> messageLogs;
    messageLogs.reserve(messageLogCount);
    for (int messageLogId = 0;
         messageLogId < messageLogCount;
         ++messageLogId) {
        messageLogs.emplace_back(
            "data/" + topic + "-messagelog-" +
            std::to_string(messageLogId) + ".log"
        );
    }
    topics_.emplace(topic, std::move(messageLogs));
    logEvent("INFO", "topic_ready", " topic=", topic,
             " message_logs=", messageLogCount);
}

PublishResult Broker::publish(
    const std::string& topic,
    const std::string& key,
    const std::string& value
) {
    return publish(topic, key, value, "LEGACY", 0);
}

PublishResult Broker::publish(
    const std::string& topic,
    const std::string& userId,
    const std::string& value,
    const std::string& type,
    std::int64_t eventTimeMs
) {
    auto iterator = topics_.find(topic);
    if (iterator == topics_.end()) {
        throw std::runtime_error("Topic does not exist: " + topic);
    }

    auto& messageLogs = iterator->second;
    const int messageLogId = static_cast<int>(
        std::hash<std::string>{}(userId) % messageLogs.size()
    );
    const int offset = messageLogs[messageLogId].append(
        userId, value, type, eventTimeMs
    );
    logEvent("INFO", "event_published", " topic=", topic,
             " message_log=", messageLogId, " offset=", offset);

    return {messageLogId, offset};
}

std::optional<Message> Broker::latest(
    const std::string& topic,
    const std::string& userId
) const {
    auto iterator = topics_.find(topic);
    if (iterator == topics_.end()) {
        throw std::runtime_error("Topic does not exist: " + topic);
    }
    const auto& messageLogs = iterator->second;
    const int messageLogId = static_cast<int>(
        std::hash<std::string>{}(userId) % messageLogs.size()
    );
    auto result = messageLogs[messageLogId].latest(userId);
    logEvent("INFO", "latest_lookup", " topic=", topic,
             " message_log=", messageLogId,
             " found=", result.has_value());
    return result;
}

std::vector<Message> Broker::findEvents(
    const std::string& topic,
    const std::string& userId,
    const std::string& type,
    std::int64_t fromMs,
    std::int64_t toMs,
    int limit
) const {
    auto iterator = topics_.find(topic);
    if (iterator == topics_.end()) {
        throw std::runtime_error("Topic does not exist: " + topic);
    }
    const auto& messageLogs = iterator->second;
    const int messageLogId = static_cast<int>(
        std::hash<std::string>{}(userId) % messageLogs.size()
    );
    auto result = messageLogs[messageLogId].findEvents(
        userId, type, fromMs, toMs, limit
    );
    logEvent("INFO", "history_lookup", " topic=", topic,
             " message_log=", messageLogId,
             " matches=", result.size());
    return result;
}

std::vector<Message> Broker::consume(
    const std::string& topic,
    int messageLogId,
    int offset,
    int maxMessages
) const {
    auto iterator = topics_.find(topic);
    if (iterator == topics_.end()) {
        throw std::runtime_error("Topic does not exist: " + topic);
    }

    const auto& messageLogs = iterator->second;
    if (messageLogId < 0 ||
        messageLogId >= static_cast<int>(messageLogs.size())) {
        throw std::out_of_range("Invalid message log ID");
    }

    auto result = messageLogs[messageLogId].readFrom(offset, maxMessages);
    logEvent("INFO", "events_consumed", " topic=", topic,
             " message_log=", messageLogId,
             " from_offset=", offset, " count=", result.size());
    return result;
}
