#include "topiccatalog.h"

#include <sqlite3.h>

#include <filesystem>
#include <memory>
#include <stdexcept>

namespace {
constexpr int kDefaultMessageLogs = 16;
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Statement prepare(sqlite3* database, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(database, sql, -1, &raw, nullptr) != SQLITE_OK) {
        throw std::runtime_error(sqlite3_errmsg(database));
    }
    return Statement(raw, sqlite3_finalize);
}
}

TopicCatalog::TopicCatalog() {
    std::filesystem::create_directories("data");
    if (sqlite3_open("data/topics.sqlite", &database_) != SQLITE_OK) {
        const std::string error = sqlite3_errmsg(database_);
        sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error(error);
    }
    const char* schema = "CREATE TABLE IF NOT EXISTS topics("
                         "name TEXT PRIMARY KEY, log_count INTEGER NOT NULL)";
    if (sqlite3_exec(database_, schema, nullptr, nullptr, nullptr) != SQLITE_OK) {
        const std::string error = sqlite3_errmsg(database_);
        sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error(error);
    }
}

TopicCatalog::~TopicCatalog() {
    sqlite3_close(database_);
}

void TopicCatalog::load(Broker& broker) {
    auto statement = prepare(database_, "SELECT name, log_count FROM topics");
    int status;
    while ((status = sqlite3_step(statement.get())) == SQLITE_ROW) {
        const std::string topic = reinterpret_cast<const char*>(
            sqlite3_column_text(statement.get(), 0));
        broker.createTopic(topic, sqlite3_column_int(statement.get(), 1));
        topics_.insert(topic);
    }
    if (status != SQLITE_DONE) {
        throw std::runtime_error(sqlite3_errmsg(database_));
    }
}

bool TopicCatalog::create(Broker& broker, const std::string& topic) {
    if (contains(topic)) {
        return false;
    }
    broker.createTopic(topic, kDefaultMessageLogs);
    auto statement = prepare(database_, "INSERT INTO topics VALUES(?, ?)");
    sqlite3_bind_text(statement.get(), 1, topic.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(statement.get(), 2, kDefaultMessageLogs);
    if (sqlite3_step(statement.get()) != SQLITE_DONE) {
        throw std::runtime_error(sqlite3_errmsg(database_));
    }
    topics_.insert(topic);
    return true;
}

bool TopicCatalog::contains(const std::string& topic) const {
    return topics_.find(topic) != topics_.end();
}
