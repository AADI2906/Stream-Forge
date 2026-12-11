# Lookup benchmark telemetry

Run: 2026-10-15 20:19 UTC.

Offline benchmark against existing StreamForge event logs; not live-service telemetry.

- Dataset: 2000000 seeded users; 4000000 events across 16 message logs.
- Workload: 2000000 `latest` and 2000000 `findEvents` calls, split equally between hits and misses.
- Log files: 280 MB; disk indexes: 475.476 MB.
- Index open/build: 0.012035 s; peak process RSS: 156.844 MB.

| Lookup | Calls | Calls/s | p50 (µs) | p95 (µs) | p99 (µs) |
|---|---:|---:|---:|---:|---:|
| latest_hit | 1000000 | 72666 | 10.000 | 14.125 | 137.375 |
| latest_miss | 1000000 | 146059 | 6.667 | 8.000 | 9.541 |
| history_hit | 1000000 | 57246 | 15.667 | 20.750 | 58.875 |
| history_time_miss | 1000000 | 80134 | 12.000 | 15.459 | 20.125 |

Single-process, sequential calls. Throughput includes key generation; latency percentiles time only API calls. Hits read messages from disk-backed logs; misses do not. OS filesystem cache state was not controlled, so these numbers are not a cold-cache guarantee. No network costs are included. Raw phase metrics are in [lookup.csv](lookup.csv).

## View in Grafana

With Docker Desktop running, start the local, read-only benchmark dashboard:

```bash
read -s 'GRAFANA_ADMIN_PASSWORD?Grafana password: '
export GRAFANA_ADMIN_PASSWORD
docker compose -f observability/compose.yaml up -d
```

Open [localhost:3000](http://localhost:3000), sign in as `admin` with that password, and open **Dashboards → StreamForge | 4M-event lookup benchmark**. To stop it, run `docker compose -f observability/compose.yaml down` (the Grafana volume is retained).

This visualizes the saved CSV, not live StreamForge traffic. It shows throughput and p50/p95/p99 API latency for the four lookup cases. Prometheus scrapes a small read-only CSV exporter; no broker code or benchmark data is changed. If you replace the CSV with another run in the same format, Grafana will show the new snapshot after the next scrape.

Regenerate the synthetic dataset and rerun (data is not committed):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target streamforge_stress streamforge_lookup_stress
run_dir=$(mktemp -d /tmp/streamforge-stress.XXXXXX)
./build/streamforge_stress "$run_dir" 2000000 2000000 10000
./build/streamforge_lookup_stress "$run_dir/data" 2000000 2000000 docs/telemetry-4m
```
