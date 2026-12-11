"""Expose the saved lookup benchmark as Prometheus gauges, not live metrics."""

import csv
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path


CSV_PATH = Path("/app/lookup.csv")
METRICS = {
    "calls": ("streamforge_benchmark_calls", "Calls in the recorded phase"),
    "seconds": ("streamforge_benchmark_seconds", "Seconds in the recorded phase"),
    "calls_per_sec": ("streamforge_benchmark_calls_per_second", "Recorded calls per second"),
}


def render_metrics(path=CSV_PATH):
    with path.open(newline="", encoding="utf-8") as source:
        rows = list(csv.DictReader(source))
    if not rows:
        raise ValueError("Benchmark CSV has no rows")

    lines = []
    for column, (name, help_text) in METRICS.items():
        lines.extend((f"# HELP {name} {help_text}", f"# TYPE {name} gauge"))
        for row in rows:
            lines.append(f'{name}{{phase="{row["phase"]}"}} {float(row[column])}')

    name = "streamforge_benchmark_latency_microseconds"
    lines.extend((f"# HELP {name} Recorded API latency in microseconds", f"# TYPE {name} gauge"))
    for row in rows:
        for percentile in ("p50", "p95", "p99"):
            lines.append(
                f'{name}{{phase="{row["phase"]}",percentile="{percentile}"}} '
                f'{float(row[f"{percentile}_us"])}'
            )
    return "\n".join(lines) + "\n"


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != "/metrics":
            self.send_error(404)
            return
        try:
            body = render_metrics().encode("utf-8")
        except (OSError, ValueError, KeyError) as error:
            self.send_error(500, str(error))
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/plain; version=0.0.4; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    HTTPServer(("0.0.0.0", 8000), Handler).serve_forever()
