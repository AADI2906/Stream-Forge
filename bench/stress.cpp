#include "broker.h"
#include "consumer.h"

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
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <sys/resource.h>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using WallClock = std::chrono::system_clock;

constexpr int kLogCount = 16;
constexpr std::array<const char*, 4> kTypes = {
    "LOGIN", "LOGOUT", "MOUSE_LEFT_CLICK", "MOUSE_RIGHT_CLICK"
};

struct Phase {
    WallClock::time_point wallStart = WallClock::now();
    Clock::time_point start = Clock::now();
    WallClock::time_point wallEnd;
    Clock::time_point end;

    void stop() {
        end = Clock::now();
        wallEnd = WallClock::now();
    }

    double seconds() const {
        return std::chrono::duration<double>(end - start).count();
    }
};

std::string timestamp(WallClock::time_point time) {
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        time.time_since_epoch()).count();
    const std::time_t seconds = static_cast<std::time_t>(milliseconds / 1000);
    std::tm utc = *std::gmtime(&seconds);
    std::ostringstream text;
    text << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S") << '.'
         << std::setw(3) << std::setfill('0') << milliseconds % 1000 << 'Z';
    return text.str();
}

std::uint64_t percentile(const std::vector<std::uint64_t>& sorted,
                         std::size_t numerator) {
    if (sorted.empty()) {
        return 0;
    }
    const std::size_t index = (numerator * sorted.size() + 99) / 100 - 1;
    return sorted[index];
}

void report(std::ofstream& csv, const std::string& name, const Phase& phase,
            std::vector<std::uint64_t>& samples, std::uint64_t operations) {
    std::sort(samples.begin(), samples.end());
    const double elapsed = phase.seconds();
    const double rate = elapsed > 0 ? operations / elapsed : 0;
    const double p50 = percentile(samples, 50) / 1000.0;
    const double p95 = percentile(samples, 95) / 1000.0;
    const double p99 = percentile(samples, 99) / 1000.0;

    std::cout << std::fixed << std::setprecision(3)
              << name << " start=" << timestamp(phase.wallStart)
              << " end=" << timestamp(phase.wallEnd)
              << " seconds=" << elapsed << " ops=" << operations
              << " ops_per_sec=" << rate;
    if (!samples.empty()) {
        std::cout << " p50_us=" << p50 << " p95_us=" << p95
                  << " p99_us=" << p99;
    }
    std::cout << '\n';
    csv << name << ',' << timestamp(phase.wallStart) << ','
        << timestamp(phase.wallEnd) << ',' << elapsed << ','
        << operations << ',' << rate << ',';
    if (!samples.empty()) {
        csv << p50 << ',' << p95 << ',' << p99;
    } else {
        csv << ",,";
    }
    csv << '\n';
    csv.flush();
}

std::int64_t epochMilliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        WallClock::now().time_since_epoch()).count();
}

std::uint64_t parseCount(const char* value) {
    const std::string input(value);
    std::size_t consumed = 0;
    const auto count = std::stoull(input, &consumed);
    if (input.front() == '-' || consumed != input.size() || count == 0) {
        throw std::invalid_argument("Counts must be positive integers");
    }
    return count;
}
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 5) {
        std::cerr << "Usage: streamforge_stress RUN_DIR [USERS=2000000] "
                     "[RANDOM_EVENTS=2000000] [QUERIES=10000]\n";
        return 2;
    }

    try {
        const fs::path runDir = fs::absolute(argv[1]);
        const std::uint64_t users = argc > 2 ? parseCount(argv[2]) : 2000000;
        const std::uint64_t randomEvents = argc > 3 ? parseCount(argv[3]) : 2000000;
        const std::uint64_t queries = argc > 4 ? parseCount(argv[4]) : 10000;
        if (fs::exists(runDir) && !fs::is_empty(runDir)) {
            throw std::runtime_error("Run directory must be empty: " + runDir.string());
        }
        fs::create_directories(runDir);
        fs::current_path(runDir);
        if (!std::getenv("STREAMFORGE_LOG_LEVEL")) {
            setenv("STREAMFORGE_LOG_LEVEL", "ERROR", 0);
        }

        std::ofstream csv(runDir / "results.csv");
        if (!csv) {
            throw std::runtime_error("Could not create results.csv");
        }
        csv << "phase,start_utc,end_utc,seconds,ops,ops_per_sec,"
               "p50_us,p95_us,p99_us\n";
        std::cout << "run_dir=" << runDir << " users=" << users
                  << " random_events=" << randomEvents
                  << " queries=" << queries << " message_logs=" << kLogCount
                  << " log_level=" << std::getenv("STREAMFORGE_LOG_LEVEL") << '\n';

        std::vector<std::uint64_t> seedLatencies;
        seedLatencies.reserve(users);
        std::vector<std::uint64_t> randomLatencies;
        randomLatencies.reserve(randomEvents);
        std::array<std::vector<std::uint64_t>, 4> typeLatencies;
        for (auto& samples : typeLatencies) {
            samples.reserve(randomEvents / kTypes.size() + 1);
        }
        std::mt19937_64 random(42);
        std::uniform_int_distribution<std::uint64_t> userIndex(0, users - 1);

        {
            Broker broker;
            broker.createTopic("stress-events", kLogCount);

            Phase seed;
            for (std::uint64_t i = 0; i < users; ++i) {
                const std::string key = "user-" + std::to_string(i);
                const auto eventTimeMs = epochMilliseconds();
                const auto start = Clock::now();
                broker.publish("stress-events", key, "source=benchmark",
                               "LOGIN", eventTimeMs);
                seedLatencies.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    Clock::now() - start).count());
            }
            seed.stop();
            report(csv, "seed_users", seed, seedLatencies, users);

            Phase events;
            for (std::uint64_t i = 0; i < randomEvents; ++i) {
                const std::size_t kind = i % kTypes.size();
                const std::string key = "user-" + std::to_string(userIndex(random));
                const auto eventTimeMs = epochMilliseconds();
                const auto start = Clock::now();
                broker.publish("stress-events", key, "source=benchmark",
                               kTypes[kind], eventTimeMs);
                const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    Clock::now() - start).count();
                randomLatencies.push_back(duration);
                typeLatencies[kind].push_back(duration);
            }
            events.stop();
            report(csv, "random_all", events, randomLatencies, randomEvents);
            for (std::size_t kind = 0; kind < kTypes.size(); ++kind) {
                report(csv, kTypes[kind], events, typeLatencies[kind],
                       typeLatencies[kind].size());
            }
        }

        std::uint64_t logBytes = 0;
        for (int id = 0; id < kLogCount; ++id) {
            logBytes += fs::file_size("data/stress-events-messagelog-" +
                                      std::to_string(id) + ".log");
        }
        std::cout << "log_bytes=" << logBytes
                  << " log_mb=" << logBytes / 1000000.0 << '\n';

        Phase reload;
        Broker broker;
        broker.createTopic("stress-events", kLogCount);
        reload.stop();
        std::vector<std::uint64_t> noSamples;
        report(csv, "open_disk_index", reload, noSamples, users + randomEvents);

        std::vector<std::uint64_t> latestLatencies;
        std::vector<std::uint64_t> historyLatencies;
        latestLatencies.reserve(queries);
        historyLatencies.reserve(queries);
        std::uint64_t historyHits = 0;
        Phase latestReads;
        for (std::uint64_t i = 0; i < queries; ++i) {
            const std::string key = "user-" + std::to_string(userIndex(random));
            const auto latestStart = Clock::now();
            if (!broker.latest("stress-events", key)) {
                throw std::runtime_error("Missing seeded user: " + key);
            }
            latestLatencies.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now() - latestStart).count());
        }
        latestReads.stop();
        report(csv, "latest_lookup", latestReads, latestLatencies, queries);

        Phase historyReads;
        for (std::uint64_t i = 0; i < queries; ++i) {
            const std::string key = "user-" + std::to_string(userIndex(random));
            const auto historyStart = Clock::now();
            historyHits += !broker.findEvents(
                "stress-events", key, kTypes[i % kTypes.size()], 0,
                std::numeric_limits<std::int64_t>::max(), 1).empty();
            historyLatencies.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now() - historyStart).count());
        }
        historyReads.stop();
        report(csv, "history_lookup", historyReads, historyLatencies, queries);
        std::cout << "history_hits=" << historyHits << '/' << queries << '\n';

        std::vector<std::uint64_t> consumeLatencies;
        std::uint64_t consumed = 0;
        Phase consumption;
        for (int id = 0; id < kLogCount; ++id) {
            Consumer consumer(broker, "stress-events", id);
            for (int batch = 0; batch < 100; ++batch) {
                const auto start = Clock::now();
                auto messages = consumer.poll(100);
                consumeLatencies.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    Clock::now() - start).count());
                consumed += messages.size();
                if (messages.empty()) {
                    break;
                }
            }
        }
        consumption.stop();
        report(csv, "consume_batches", consumption, consumeLatencies,
               consumeLatencies.size());
        std::cout << "consumed_messages=" << consumed << '\n';

        rusage usage{};
        getrusage(RUSAGE_SELF, &usage);
#if defined(__APPLE__)
        const double peakMb = usage.ru_maxrss / 1000000.0;
#else
        const double peakMb = usage.ru_maxrss / 1000.0;
#endif
        std::cout << "peak_rss_mb=" << peakMb << " results="
                  << runDir / "results.csv" << '\n';
    } catch (const std::exception& error) {
        std::cerr << "benchmark_failed: " << error.what() << '\n';
        return 1;
    }
}
