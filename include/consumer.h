#pragma once

#include "message.h"

#include <string>
#include <vector>

class Broker;

class Consumer {
public:
    Consumer(
        const Broker& broker,
        const std::string& topic,
        int messageLogId
    );

    std::vector<Message> poll(int maxMessages);
    void seek(int offset);
    int currentOffset() const;

private:
    const Broker& broker_;
    std::string topic_;
    int messageLogId_;
    int nextOffset_;
};
