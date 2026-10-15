# StreamForge

A C++17 append-only event log with disk-backed user/time lookups. Events live in
message-log files; SQLite sidecar indexes point to their byte positions. A
bounded LFU pool keeps frequently read log handles open without retaining
messages in application memory.

## Benchmark telemetry

The [4-million-event lookup report](docs/telemetry-4m/README.md) contains a
reproducible workload, throughput, p50/p95/p99 latency, disk usage, and peak
memory. The [raw phase metrics](docs/telemetry-4m/lookup.csv) are also available.
These are local, single-process benchmark results—not a cold-cache guarantee or
live-service measurements.

## Build and test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```
