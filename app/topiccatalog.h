#pragma once

#include "broker.h"

#include <string>
#include <unordered_set>

struct sqlite3;

class TopicCatalog {
public:
    TopicCatalog();
    ~TopicCatalog();

    TopicCatalog(const TopicCatalog&) = delete;
    TopicCatalog& operator=(const TopicCatalog&) = delete;

    void load(Broker& broker);
    bool create(Broker& broker, const std::string& topic);
    bool contains(const std::string& topic) const;

private:
    sqlite3* database_ = nullptr;
    std::unordered_set<std::string> topics_;
};
