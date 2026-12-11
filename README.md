# StreamForge

StreamForge is a C++17 event-log service for applications that need to **publish events and quickly find a user's recent or historical events**. For example, a client can record `LOGIN` and `LOGOUT` events, ask for a user's latest event, or search that user's logins within a time range. Events are kept in append-only files on disk; lookups use disk-backed indexes instead of loading the full history into application memory.

Clients use a JSON HTTP API. The C++ broker remains available to applications that embed it directly.

## Client-facing API

| HTTP call | What it does |
|---|---|
| `POST /v1/topics` | Create a topic with `{"name":"security"}`. Internal log count is chosen by the service. |
| `POST /v1/events` | Append `{"topic","userId","type","eventTimeMs","value"}`. |
| `GET /v1/events/latest?topic=...&userId=...` | Return that user's last appended event in the topic. |
| `GET /v1/events?topic=...&userId=...&type=...&fromMs=...&toMs=...&limit=...` | Find matching events in an inclusive time range, ordered by event time. `limit` defaults to 100 (maximum 100). |
| `GET /health` | Return service health. |

`eventTimeMs` is a nonnegative Unix timestamp in milliseconds. Responses include a per-user, per-topic `sequence` starting at 0; internal log IDs and offsets are not part of the HTTP API. Requests return `400` for invalid input and `404` for missing topics or events. Event strings cannot contain line breaks. Topics, event logs, and indexes persist under `./data/` relative to the server's working directory.

```bash
curl -X POST http://127.0.0.1:8080/v1/topics \
  -H 'Content-Type: application/json' -d '{"name":"security"}'

curl -X POST http://127.0.0.1:8080/v1/events \
  -H 'Content-Type: application/json' \
  -d '{"topic":"security","userId":"user-8","type":"LOGIN","eventTimeMs":1760000000000,"value":"signed in"}'

curl 'http://127.0.0.1:8080/v1/events/latest?topic=security&userId=user-8'
curl 'http://127.0.0.1:8080/v1/events?topic=security&userId=user-8&type=LOGIN&fromMs=0&toMs=1760000000000'
```

## How a request flows

Publishing:

```mermaid
flowchart LR
    A["POST /v1/events"] --> B["Route user ID to a message log"]
    B --> C["Append event to disk log"]
    C --> D["Record its lookup position"]
    D --> E["Return stored: true"]
```

Reading:

```mermaid
flowchart LR
    A["GET latest or event search"] --> B["Route user ID"]
    B --> C["Look up disk index"]
    C --> F["Read matching bytes from log"]
    F --> G["Return JSON event(s)"]
```

## Measured on one machine

The large lookup run used **4 million events from 2 million users across 16 logs**: 280 MB of event files and 475 MB of disk indexes. The process peaked at **157 MB RAM** while querying that corpus.

```text
Lookup throughput on the 4M-event corpus    (each █ ≈ 10k calls/s)
latest, hit        ███████          72.7k/s
latest, miss       ███████████████ 146.1k/s
findEvents, hit    ██████           57.2k/s
findEvents, time miss ████████      80.1k/s
```

For hits, median API latency was **10.0 µs** for `latest` and **15.7 µs** for `findEvents`. These are 1 million calls per case; the [full report](docs/telemetry-4m/README.md) includes p95/p99, misses, workload details, and [raw metrics](docs/telemetry-4m/lookup.csv).

The saved lookup run also has a [local Grafana dashboard](docs/telemetry-4m/README.md#view-in-grafana) for its throughput and latency results; it is a benchmark snapshot, not live-service monitoring.

## Grafana results

![Grafana results](docs/images/grafana-results.jpeg)

A separate run of the **current write path** appended 50,000 first events at **2,338 writes/s**, then 50,000 randomly assigned events at **2,209 writes/s**. Those 100,000 events produced **6.66 MB of log files**. Write throughput is an area to improve; the older 4M-event dataset was generated with a previous implementation, so its old write rate is not used here.

All figures measure direct C++ broker calls, **not HTTP throughput**, and have no network cost. The lookup run did not control the OS filesystem cache, so its rates are **not cold-cache guarantees**. The write and lookup figures come from different workloads and should not be compared as one end-to-end throughput number.

## Build and reproduce

Requires C++17, CMake, and SQLite3. CMake downloads pinned HTTP and JSON dependencies during the first configure.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/streamforge_server
```

The server listens on `127.0.0.1:8080` by default. Set `STREAMFORGE_HOST` and `STREAMFORGE_PORT` to change the bind address and port. The API has **no authentication yet**, so keep it on a trusted private interface. Run the server from the same directory each time to reopen its `./data/` files.

## Run locally with Docker

Install and start [Docker Desktop for Mac](https://docs.docker.com/desktop/setup/install/mac-install/), then run:

```bash
docker build -t streamforge:local .
docker volume create streamforge-data
docker run --rm -p 127.0.0.1:8080:8080 \
  --mount type=volume,source=streamforge-data,target=/app/data streamforge:local
```

The image builds and tests the C++ code, then runs the HTTP server. The named volume keeps topics, event logs, and indexes across runs. Use one container at a time for this data volume.

For a small write benchmark in a fresh directory:

```bash
run_dir=$(mktemp -d /tmp/streamforge-stress.XXXXXX)
./build/streamforge_stress "$run_dir" 50000 50000 100
```

The [lookup report](docs/telemetry-4m/README.md) has commands to regenerate the larger dataset and rerun its queries. Generated event files and build output are excluded from Git.

## Future Scope

- Stable routing with virtual shards, so scaling does not hide older events.
- Log rotation, retention, batched writes, and defined crash-recovery guarantees.
- Persisted consumer offsets and consumer groups.
- Authentication, TLS, concurrent request handling, backpressure, and rate limits.
- Multi-broker distribution, replication, and failover.
