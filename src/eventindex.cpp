#include "eventindex.h"

#include <sqlite3.h>

#include <stdexcept>

namespace {
using Statement = std::unique_ptr<sqlite3_stmt, StatementCloser>;

void execute(sqlite3* database, const char* sql) {
    char* error = nullptr;
    if (sqlite3_exec(database, sql, nullptr, nullptr, &error) != SQLITE_OK) {
        const std::string reason = error ? error : sqlite3_errmsg(database);
        sqlite3_free(error);
        throw std::runtime_error("Index error: " + reason);
    }
}

Statement prepare(sqlite3* database, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(database, sql, -1, &raw, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Index error: " + std::string(sqlite3_errmsg(database)));
    }
    return Statement(raw);
}

void check(sqlite3* database, int status) {
    if (status != SQLITE_OK && status != SQLITE_DONE) {
        throw std::runtime_error("Index error: " + std::string(sqlite3_errmsg(database)));
    }
}

bool row(sqlite3* database, sqlite3_stmt* statement) {
    const int status = sqlite3_step(statement);
    if (status == SQLITE_ROW) {
        return true;
    }
    check(database, status);
    return false;
}

void bindText(sqlite3* database, sqlite3_stmt* statement, int column,
              const std::string& text) {
    check(database, sqlite3_bind_text(statement, column, text.c_str(),
                                      static_cast<int>(text.size()), SQLITE_TRANSIENT));
}
}

void DatabaseCloser::operator()(sqlite3* database) const {
    sqlite3_close(database);
}

void StatementCloser::operator()(sqlite3_stmt* statement) const {
    sqlite3_finalize(statement);
}

EventIndex::EventIndex(const std::string& path) {
    sqlite3* raw = nullptr;
    const int status = sqlite3_open(path.c_str(), &raw);
    database_.reset(raw);
    if (status != SQLITE_OK) {
        throw std::runtime_error("Could not open index: " + path);
    }
    execute(raw, "CREATE TABLE IF NOT EXISTS records("
                 "offset INTEGER PRIMARY KEY, byte_start INTEGER NOT NULL,"
                 "byte_end INTEGER NOT NULL, user_id TEXT NOT NULL,"
                 "type TEXT NOT NULL, event_time INTEGER NOT NULL,"
                 "user_seq INTEGER NOT NULL)");
    execute(raw, "CREATE INDEX IF NOT EXISTS by_user ON records(user_id, offset DESC)");
    execute(raw, "CREATE INDEX IF NOT EXISTS by_time ON "
                 "records(user_id, type, event_time, offset)");
    insert_ = prepare(raw, "INSERT INTO records VALUES(?, ?, ?, ?, ?, ?, ?)");
}

void EventIndex::begin() {
    execute(database_.get(), "BEGIN");
}

void EventIndex::commit() {
    execute(database_.get(), "COMMIT");
}

void EventIndex::record(const Message& message, std::uint64_t start,
                        std::uint64_t end) {
    auto* statement = insert_.get();
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    check(database_.get(), sqlite3_bind_int(statement, 1, message.offset));
    check(database_.get(), sqlite3_bind_int64(statement, 2, start));
    check(database_.get(), sqlite3_bind_int64(statement, 3, end));
    bindText(database_.get(), statement, 4, message.key);
    bindText(database_.get(), statement, 5, message.type);
    check(database_.get(), sqlite3_bind_int64(statement, 6, message.eventTimeMs));
    check(database_.get(), sqlite3_bind_int(statement, 7, message.userSequence));
    check(database_.get(), sqlite3_step(statement));
}

int EventIndex::count() const {
    auto statement = prepare(database_.get(),
                             "SELECT COALESCE(MAX(offset) + 1, 0) FROM records");
    if (!row(database_.get(), statement.get())) {
        throw std::runtime_error("Could not count index records");
    }
    return sqlite3_column_int(statement.get(), 0);
}

std::uint64_t EventIndex::byteEnd() const {
    auto statement = prepare(database_.get(),
                             "SELECT byte_end FROM records ORDER BY offset DESC LIMIT 1");
    return row(database_.get(), statement.get()) ?
        sqlite3_column_int64(statement.get(), 0) : 0;
}

int EventIndex::nextSequence(const std::string& userId) const {
    auto statement = prepare(database_.get(),
                             "SELECT user_seq FROM records WHERE user_id=? "
                             "ORDER BY offset DESC LIMIT 1");
    bindText(database_.get(), statement.get(), 1, userId);
    return row(database_.get(), statement.get()) ?
        sqlite3_column_int(statement.get(), 0) + 1 : 0;
}

std::optional<EventIndex::Location> EventIndex::latest(const std::string& userId) const {
    auto statement = prepare(database_.get(),
                             "SELECT byte_start, byte_end, user_seq FROM records WHERE user_id=? "
                             "ORDER BY offset DESC LIMIT 1");
    bindText(database_.get(), statement.get(), 1, userId);
    if (row(database_.get(), statement.get())) {
        return Location{static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 0)),
                        static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 1)),
                        sqlite3_column_int(statement.get(), 2)};
    }
    return std::nullopt;
}

std::vector<EventIndex::Location> EventIndex::find(
    const std::string& userId, const std::string& type,
    std::int64_t fromMs, std::int64_t toMs, int limit
) const {
    auto statement = prepare(database_.get(),
        "SELECT byte_start, byte_end, user_seq FROM records WHERE user_id=? AND type=? "
        "AND event_time BETWEEN ? AND ? ORDER BY event_time, offset LIMIT ?");
    bindText(database_.get(), statement.get(), 1, userId);
    bindText(database_.get(), statement.get(), 2, type);
    check(database_.get(), sqlite3_bind_int64(statement.get(), 3, fromMs));
    check(database_.get(), sqlite3_bind_int64(statement.get(), 4, toMs));
    check(database_.get(), sqlite3_bind_int(statement.get(), 5, limit));
    std::vector<Location> positions;
    while (row(database_.get(), statement.get())) {
        positions.push_back({static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 0)),
                             static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 1)),
                             sqlite3_column_int(statement.get(), 2)});
    }
    return positions;
}

std::vector<EventIndex::Location> EventIndex::readFrom(int offset, int limit) const {
    auto statement = prepare(database_.get(),
        "SELECT byte_start, byte_end, user_seq FROM records WHERE offset>=? ORDER BY offset LIMIT ?");
    check(database_.get(), sqlite3_bind_int(statement.get(), 1, offset));
    check(database_.get(), sqlite3_bind_int(statement.get(), 2, limit));
    std::vector<Location> positions;
    while (row(database_.get(), statement.get())) {
        positions.push_back({static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 0)),
                             static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 1)),
                             sqlite3_column_int(statement.get(), 2)});
    }
    return positions;
}
