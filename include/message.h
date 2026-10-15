#pragma once

#include <cstdint>
#include <string>

struct Message {
    int offset;
    std::string key;
    std::string value;
    std::string type = "LEGACY";
    std::int64_t eventTimeMs = 0;
    int userSequence = -1;
};
