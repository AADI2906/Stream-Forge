#include "broker.h"
#include "logstorage.h"
#include "messagelog.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
void check(bool condition) {
    if (!condition) {
        throw std::runtime_error("Lookup test failed");
    }
}

struct TempDirectory {
    std::filesystem::path original = std::filesystem::current_path();
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("streamforge-test-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));

    TempDirectory() {
        check(std::filesystem::create_directory(path));
        std::filesystem::current_path(path);
    }

    ~TempDirectory() {
        std::filesystem::current_path(original);
        std::filesystem::remove_all(path);
    }
};
}

int main() {
    TempDirectory temp;
    {
        Broker broker;
        broker.createTopic("security", 2);
        auto first = broker.publish("security", "user-8", "signed in", "LOGIN", 1000);
        auto second = broker.publish("security", "user-8", "signed out", "LOGOUT", 2000);
        broker.publish("security", "user-8", "again\nwith newline", "LOGIN", 1500);
        broker.publish("security", "user-9", "another user", "LOGIN", 1700);

        check(first.messageLogId == second.messageLogId);
        check(second.offset == first.offset + 1);
        check(broker.latest("security", "user-8")->userSequence == 2);
        auto logins = broker.findEvents("security", "user-8", "LOGIN", 1000, 1500, 10);
        check(logins.size() == 2 && logins[0].eventTimeMs == 1000 &&
              logins[1].eventTimeMs == 1500);
        check(broker.findEvents("security", "user-8", "LOGIN", 1000, 1500, 1).size() == 1);
        check(broker.findEvents("security", "user-8", "LOGIN", 1001, 1499, 10).empty());
        check(broker.findEvents("security", "user-9", "LOGIN", 1000, 2000, 10).size() == 1);
        check(!broker.latest("security", "unknown"));
    }
    {
        Broker broker;
        broker.createTopic("security", 2);
        check(broker.latest("security", "user-8")->value == "again\nwith newline");
        check(broker.findEvents("security", "user-8", "LOGOUT", 2000, 2000, 10).size() == 1);
        broker.publish("security", "user-8", "signed in", "LOGIN", 3000);
        check(broker.latest("security", "user-8")->userSequence == 3);
    }

    std::ofstream("data/legacy-messagelog-0.log") << "0 \"user-8\" \"old\"\n";
    {
        Broker broker;
        broker.createTopic("legacy", 1);
        check(broker.latest("legacy", "user-8")->userSequence == 0);
        broker.publish("legacy", "user-8", "new", "LOGIN", 4000);
    }
    {
        Broker broker;
        broker.createTopic("legacy", 1);
        check(broker.latest("legacy", "user-8")->userSequence == 1);
        check(broker.findEvents("legacy", "user-8", "LEGACY", 0, 0, 10).size() == 1);
    }

    std::ofstream("data/legacy-messagelog-0.log", std::ios::app)
        << "v2 2 \"user-8\" \"tail\" \"LOGIN\" 5000 2\n";
    {
        Broker broker;
        broker.createTopic("legacy", 1);
        check(broker.latest("legacy", "user-8")->value == "tail");
        check(broker.latest("legacy", "user-8")->userSequence == 2);
        check(broker.consume("legacy", 0, 1, 2).size() == 2);
    }

    bool failed = false;
    try {
        MessageLog unwritable("missing-parent/events.log");
        unwritable.append("user-8", "event", "LOGIN", 5000);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    check(failed && !std::filesystem::exists("missing-parent/events.log"));

    LogStorage::Position firstPosition{};
    for (int id = 0; id < 80; ++id) {
        LogStorage storage("data/handle-" + std::to_string(id) + ".log");
        const auto position = storage.append({0, "user", "value"});
        if (id == 0) {
            firstPosition = position;
        }
        check(storage.readAt(position).value == "value");
    }
    check(LogStorage("data/handle-0.log").readAt(firstPosition).key == "user");

    std::array<LogStorage::Position, 65> positions{};
    for (int id = 0; id < 65; ++id) {
        LogStorage storage("data/lfu-" + std::to_string(id) + ".log");
        positions[id] = storage.append({0, "user", "old"});
        check(storage.readAt(positions[id]).value == "old");
        if (id == 0) {
            for (int repeat = 0; repeat < 8; ++repeat) {
                check(storage.readAt(positions[id]).value == "old");
            }
        }
    }
    LogStorage("data/replacement.log").append({0, "user", "new"});
    std::filesystem::rename("data/replacement.log", "data/lfu-1.log");
    check(LogStorage("data/lfu-1.log").readAt(positions[1]).value == "new");
    LogStorage("data/replacement.log").append({0, "user", "new"});
    std::filesystem::rename("data/replacement.log", "data/lfu-0.log");
    check(LogStorage("data/lfu-0.log").readAt(positions[0]).value == "old");

    std::ofstream("data/broken-messagelog-0.log") << "v2 0 \"user-8\"";
    failed = false;
    try {
        Broker broker;
        broker.createTopic("broken", 1);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    check(failed);
}
