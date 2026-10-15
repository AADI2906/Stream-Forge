#include "messagelog.h"

#include "logger.h"

#include <limits>
#include <stdexcept>
#include <utility>

MessageLog::MessageLog(const std::string& path)
    : storage_(path), index_(path + ".idx.sqlite") {
    const auto indexedEnd = index_.byteEnd();
    if (indexedEnd > storage_.size()) {
        throw std::runtime_error("Index is ahead of log: " + path);
    }
    int expectedOffset = index_.count();
    int pending = 0;
    storage_.scanFrom(indexedEnd, [&](Message& message, LogStorage::Position position) {
        if (message.offset != expectedOffset) {
            throw std::runtime_error("Invalid offset in log: " + path);
        }
        const int sequence = index_.nextSequence(message.key);
        if (message.userSequence == -1) {
            message.userSequence = sequence;
        } else if (message.userSequence != sequence) {
            throw std::runtime_error("Invalid user sequence in log: " + path);
        }
        if (pending == 0) {
            index_.begin();
        }
        index_.record(message, position.start, position.end);
        ++expectedOffset;
        if (++pending == 10000) {
            index_.commit();
            pending = 0;
        }
    });
    if (pending != 0) {
        index_.commit();
    }
    logEvent("INFO", "log_index_ready", " path=", path,
             " records=", expectedOffset);
}

int MessageLog::append(const std::string& key, const std::string& value) {
    return append(key, value, "LEGACY", 0);
}

int MessageLog::append(const std::string& key, const std::string& value,
                       const std::string& type, std::int64_t eventTimeMs) {
    if (key.empty() || type.empty() || eventTimeMs < 0) {
        throw std::invalid_argument("Invalid event metadata");
    }
    const int offset = index_.count();
    if (offset == std::numeric_limits<int>::max()) {
        throw std::overflow_error("Log offset exhausted");
    }
    const Message message{offset, key, value, type, eventTimeMs,
                          index_.nextSequence(key)};
    const auto position = storage_.append(message);
    index_.record(message, position.start, position.end);
    return offset;
}

std::vector<Message> MessageLog::readFrom(int offset, int maxMessages) const {
    if (offset < 0 || offset > index_.count()) {
        throw std::out_of_range("Invalid offset");
    }
    if (maxMessages <= 0) {
        throw std::invalid_argument("Max messages must be positive");
    }
    std::vector<Message> messages;
    for (auto position : index_.readFrom(offset, maxMessages)) {
        auto message = storage_.readAt({position.start, position.end});
        message.userSequence = position.sequence;
        messages.push_back(std::move(message));
    }
    return messages;
}

std::optional<Message> MessageLog::latest(const std::string& userId) const {
    const auto position = index_.latest(userId);
    if (!position) {
        return std::nullopt;
    }
    auto message = storage_.readAt({position->start, position->end});
    message.userSequence = position->sequence;
    return message;
}

std::vector<Message> MessageLog::findEvents(
    const std::string& userId, const std::string& type,
    std::int64_t fromMs, std::int64_t toMs, int limit
) const {
    if (fromMs > toMs || limit <= 0) {
        throw std::invalid_argument("Invalid lookup range or limit");
    }
    std::vector<Message> events;
    for (auto position : index_.find(userId, type, fromMs, toMs, limit)) {
        auto message = storage_.readAt({position.start, position.end});
        message.userSequence = position.sequence;
        events.push_back(std::move(message));
    }
    return events;
}
