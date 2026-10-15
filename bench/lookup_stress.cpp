#include "broker.h"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include <sys/resource.h>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr int kMessageLogCount = 16;

struct PhaseResult {
    const char* name;
    std::uint64_t calls;
    double seconds;
    double p50Us;
    double p95Us;
    double p99Us;

    double rate() const { return calls / seconds; }
};

std::uint64_t countEvents(const fs::path& indexPath) {
    sqlite3* rawDatabase = nullptr;
    const int opened = sqlite3_open_v2(indexPath.c_str(), &rawDatabase,
                                       SQLITE_OPEN_READONLY, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> database(rawDatabase,
                                                                  sqlite3_close);
    if (opened != SQLITE_OK) {
        throw std::runtime_error("Could not read index: " + indexPath.string());
    }
    sqlite3_stmt* rawStatement = nullptr;
    const int prepared = sqlite3_prepare_v2(database.get(),
        "SELECT COALESCE(MAX(offset) + 1, 0) FROM records", -1,
        &rawStatement, nullptr);
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(
        rawStatement, sqlite3_finalize);
    if (prepared != SQLITE_OK || sqlite3_step(statement.get()) != SQLITE_ROW) {
        throw std::runtime_error("Could not count index records: " + indexPath.string());
    }
    return static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 0));
}

std::uint64_t parseCount(const char* text) {
    const std::string input(text);
    std::size_t used = 0;
    const auto value = std::stoull(input, &used);
    if (input.empty() || input.front() == '-' || used != input.size() || value == 0) {
        throw std::invalid_argument("Counts must be positive integers");
    }
    return value;
}

template <typename Query>
PhaseResult runPhase(const char* name, std::uint64_t calls, std::uint64_t users,
                     bool existingUser, bool expectHit, Query query) {
    std::vector<std::uint64_t> latencies;
    latencies.reserve(calls);
    std::mt19937_64 random(42);
    std::uniform_int_distribution<std::uint64_t> userIndex(0, users - 1);

    const auto phaseStart = Clock::now();
    for (std::uint64_t i = 0; i < calls; ++i) {
        const auto id = userIndex(random) + (existingUser ? 0 : users);
        const std::string userId = "user-" + std::to_string(id);
        const auto callStart = Clock::now();
        const bool found = query(userId, i);
        latencies.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(
            Clock::now() - callStart).count());
        if (found != expectHit) {
            throw std::runtime_error(std::string(name) + " returned an unexpected result for " + userId);
        }
    }
    const double seconds = std::chrono::duration<double>(Clock::now() - phaseStart).count();
    std::sort(latencies.begin(), latencies.end());
    const auto percentile = [&](std::size_t percent) {
        return latencies[(percent * calls + 99) / 100 - 1] / 1000.0;
    };
    const PhaseResult result{name, calls, seconds,
                             percentile(50), percentile(95), percentile(99)};
    std::cout << std::fixed << std::setprecision(3)
              << name << " calls=" << calls << " seconds=" << seconds
              << " calls_per_sec=" << result.rate()
              << " p50_us=" << result.p50Us
              << " p95_us=" << result.p95Us
              << " p99_us=" << result.p99Us << std::endl;
    return result;
}

void writeReport(const fs::path& directory, std::uint64_t users,
                 std::uint64_t events,
                 std::uint64_t calls, double indexOpenSeconds,
                 std::uint64_t logBytes, std::uint64_t indexBytes, double peakMb,
                 const std::array<PhaseResult, 4>& phases) {
    fs::create_directories(directory);
    std::ofstream csv(directory / "lookup.csv");
    std::ofstream markdown(directory / "README.md");
    if (!csv || !markdown) {
        throw std::runtime_error("Could not write telemetry report");
    }

    csv << "phase,calls,seconds,calls_per_sec,p50_us,p95_us,p99_us\n";
    for (const auto& phase : phases) {
        csv << phase.name << ',' << phase.calls << ',' << phase.seconds << ','
            << phase.rate() << ',' << phase.p50Us << ',' << phase.p95Us
            << ',' << phase.p99Us << '\n';
    }

    const std::time_t now = std::time(nullptr);
    markdown << "# Lookup benchmark telemetry\n\n"
             << "Run: " << std::put_time(std::gmtime(&now), "%Y-%m-%d %H:%M UTC")
             << ".\n\n"
             << "Offline benchmark against existing StreamForge event logs; "
                "not live-service telemetry.\n\n"
             << "- Dataset: " << users << " seeded users; " << events
             << " events across " << kMessageLogCount << " message logs.\n"
             << "- Workload: " << calls << " `latest` and " << calls
             << " `findEvents` calls, split equally between hits and misses.\n"
             << "- Log files: " << logBytes / 1000000.0 << " MB; disk indexes: "
             << indexBytes / 1000000.0 << " MB.\n"
             << "- Index open/build: " << indexOpenSeconds << " s; peak process RSS: "
             << peakMb << " MB.\n\n"
             << "| Lookup | Calls | Calls/s | p50 (µs) | p95 (µs) | p99 (µs) |\n"
             << "|---|---:|---:|---:|---:|---:|\n";
    for (const auto& phase : phases) {
        markdown << "| " << phase.name << " | " << phase.calls << " | "
                 << std::fixed << std::setprecision(0) << phase.rate() << " | "
                 << std::setprecision(3) << phase.p50Us << " | " << phase.p95Us
                 << " | " << phase.p99Us << " |\n";
    }
    markdown << "\nSingle-process, sequential calls. Throughput includes key generation; "
                "latency percentiles time only API calls. Hits read messages "
                "from disk-backed logs; misses do not. OS filesystem cache "
                "state was not controlled, "
                "so these numbers are not a cold-cache guarantee. No network costs "
                "are included. Raw phase metrics are in [lookup.csv](lookup.csv).\n\n"
             << "Regenerate the synthetic dataset and rerun (data is not committed):\n\n"
             << "```bash\n"
             << "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release\n"
             << "cmake --build build --target streamforge_stress streamforge_lookup_stress\n"
             << "run_dir=$(mktemp -d /tmp/streamforge-stress.XXXXXX)\n"
             << "./build/streamforge_stress \"$run_dir\" " << users << ' '
             << users << " 10000\n"
             << "./build/streamforge_lookup_stress \"$run_dir/data\" " << calls << ' '
             << users << " docs/telemetry-4m\n"
             << "```\n";
}
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 5) {
        std::cerr << "Usage: streamforge_lookup_stress DATA_DIR "
                     "[CALLS_PER_API=2000000] [USERS=2000000] [REPORT_DIR]\n";
        return 2;
    }

    try {
        const fs::path dataDir = fs::canonical(argv[1]);
        if (!fs::is_directory(dataDir) || dataDir.filename() != "data") {
            throw std::invalid_argument("Pass the existing data directory");
        }
        for (int id = 0; id < kMessageLogCount; ++id) {
            if (!fs::is_regular_file(dataDir / ("stress-events-messagelog-" +
                                                std::to_string(id) + ".log"))) {
                throw std::runtime_error("Expected 16 stress-events log files in " + dataDir.string());
            }
        }
        const auto calls = argc > 2 ? parseCount(argv[2]) : 2000000;
        const auto users = argc > 3 ? parseCount(argv[3]) : 2000000;
        const fs::path reportDir = argc > 4 ? fs::absolute(argv[4]) : fs::path{};
        if (calls % 2 != 0 || users > std::numeric_limits<std::uint64_t>::max() / 2) {
            throw std::invalid_argument("CALLS_PER_API must be even and USERS must be smaller");
        }
        if (!std::getenv("STREAMFORGE_LOG_LEVEL")) {
            setenv("STREAMFORGE_LOG_LEVEL", "ERROR", 0);
        }

        fs::current_path(dataDir.parent_path());
        std::cout << "Opening 16 disk indexes in " << dataDir
                  << " (builds .idx.sqlite files if missing)" << std::endl;
        const auto loadStart = Clock::now();
        Broker broker;
        broker.createTopic("stress-events", kMessageLogCount);
        const double indexOpenSeconds =
            std::chrono::duration<double>(Clock::now() - loadStart).count();
        std::cout << "index_open_seconds="
                  << indexOpenSeconds << std::endl;

        const std::string topic = "stress-events";
        const std::string type = "LOGIN";
        const auto half = calls / 2;
        std::cout << "Running " << calls << " latest + " << calls
                  << " findEvents calls; no event writes" << std::endl;

        const std::array<PhaseResult, 4> phases = {
            runPhase("latest_hit", half, users, true, true,
                 [&](const std::string& userId, std::uint64_t) {
                     return broker.latest(topic, userId).has_value();
                 }),
            runPhase("latest_miss", half, users, false, false,
                 [&](const std::string& userId, std::uint64_t) {
                     return broker.latest(topic, userId).has_value();
                 }),
            runPhase("history_hit", half, users, true, true,
                 [&](const std::string& userId, std::uint64_t) {
                     return !broker.findEvents(topic, userId, type, 0,
                         std::numeric_limits<std::int64_t>::max(), 1).empty();
                 }),
            runPhase("history_time_miss", half, users, true, false,
                 [&](const std::string& userId, std::uint64_t i) {
                     const auto time = i % 2 == 0 ? 0 :
                         std::numeric_limits<std::int64_t>::max();
                     return !broker.findEvents(topic, userId, type, time, time, 1).empty();
                 })
        };

        std::uint64_t indexBytes = 0;
        std::uint64_t logBytes = 0;
        std::uint64_t events = 0;
        for (int id = 0; id < kMessageLogCount; ++id) {
            const auto logPath = dataDir / ("stress-events-messagelog-" +
                                            std::to_string(id) + ".log");
            logBytes += fs::file_size(logPath);
            const fs::path indexPath = logPath.string() + ".idx.sqlite";
            indexBytes += fs::file_size(indexPath);
            if (!reportDir.empty()) {
                events += countEvents(indexPath);
            }
        }
        rusage usage{};
        getrusage(RUSAGE_SELF, &usage);
#if defined(__APPLE__)
        const double peakMb = usage.ru_maxrss / 1000000.0;
#else
        const double peakMb = usage.ru_maxrss / 1000.0;
#endif
        std::cout << "index_mb=" << indexBytes / 1000000.0
                  << " peak_rss_mb=" << peakMb << std::endl;
        if (!reportDir.empty()) {
            writeReport(reportDir, users, events, calls, indexOpenSeconds,
                        logBytes, indexBytes, peakMb, phases);
            std::cout << "telemetry_report=" << reportDir << std::endl;
        }
    } catch (const std::exception& error) {
        std::cerr << "lookup_stress_failed: " << error.what() << '\n';
        return 1;
    }
}
