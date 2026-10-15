#include "consumer.h"

#include "broker.h"
#include "logger.h"

#include <stdexcept>

Consumer::Consumer(
    const Broker& broker,
    const std::string& topic,
    int messageLogId
)
    : broker_(broker),
      topic_(topic),
      messageLogId_(messageLogId),
      nextOffset_(0) {}

std::vector<Message> Consumer::poll(int maxMessages) {
    std::vector<Message> messages = broker_.consume(
        topic_,
        messageLogId_,
        nextOffset_,
        maxMessages
    );

    nextOffset_ += static_cast<int>(messages.size());
    logEvent("INFO", "consumer_polled", " topic=", topic_,
             " message_log=", messageLogId_,
             " next_offset=", nextOffset_);
    return messages;
}

void Consumer::seek(int offset) {
    if (offset < 0) {
        throw std::invalid_argument("Offset cannot be negative");
    }

    nextOffset_ = offset;
    logEvent("INFO", "consumer_seek", " topic=", topic_,
             " message_log=", messageLogId_, " offset=", offset);
}

int Consumer::currentOffset() const {
    return nextOffset_;
}
