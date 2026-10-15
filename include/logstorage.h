#pragma once

#include "message.h"

#include <cstdint>
#include <functional>
#include <string>

class LogStorage {
public:
    explicit LogStorage(const std::string& path);

    struct Position {
        std::uint64_t start;
        std::uint64_t end;
    };

    Position append(const Message& message);
    Message readAt(Position position) const;
    void scanFrom(std::uint64_t position,
                  const std::function<void(Message&, Position)>& visit) const;
    std::uint64_t size() const;

private:
    std::string path_;
};
