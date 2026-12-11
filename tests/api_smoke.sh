#!/usr/bin/env bash
set -euo pipefail

server_binary=$1
run_dir=$(mktemp -d "${TMPDIR:-/tmp}/streamforge-api.XXXXXX")
server_pid=
cleanup() {
    if [[ -n "$server_pid" ]]; then
        kill "$server_pid" 2>/dev/null || true
        wait "$server_pid" 2>/dev/null || true
    fi
    case "$run_dir" in
        */streamforge-api.*) rm -rf -- "$run_dir" ;;
    esac
}
trap cleanup EXIT

cd "$run_dir"
export STREAMFORGE_HOST=127.0.0.1
export STREAMFORGE_PORT=$((30000 + RANDOM % 20000))
base="http://127.0.0.1:$STREAMFORGE_PORT"

start_server() {
    "$server_binary" >server.out 2>&1 &
    server_pid=$!
    for ((attempt=0; attempt<100; ++attempt)); do
        if curl -fsS "$base/health" >/dev/null 2>&1; then
            return
        fi
        if ! kill -0 "$server_pid" 2>/dev/null; then
            break
        fi
        sleep 0.05
    done
    cat server.out
    exit 1
}

stop_server() {
    kill "$server_pid"
    wait "$server_pid" 2>/dev/null || true
    server_pid=
}

start_server
status=$(curl -sS -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' \
    -d '{"name":"security"}' "$base/v1/topics")
[[ "$status" == 201 ]]
status=$(curl -sS -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' \
    -d '{"name":"security"}' "$base/v1/topics")
[[ "$status" == 200 ]]
status=$(curl -sS -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' \
    -d '{"topic":"security","userId":"user-8","type":"LOGIN","eventTimeMs":1000,"value":"signed in"}' \
    "$base/v1/events")
[[ "$status" == 201 ]]
latest=$(curl -fsS -G --data-urlencode 'topic=security' --data-urlencode 'userId=user-8' \
    "$base/v1/events/latest")
[[ "$latest" == *'"type":"LOGIN"'* && "$latest" == *'"sequence":0'* ]]
history=$(curl -fsS -G --data-urlencode 'topic=security' --data-urlencode 'userId=user-8' \
    --data-urlencode 'type=LOGIN' --data-urlencode 'fromMs=0' --data-urlencode 'toMs=2000' \
    "$base/v1/events")
[[ "$history" == *'"value":"signed in"'* ]]
status=$(curl -sS -o /dev/null -w '%{http_code}' -G --data-urlencode 'topic=security' \
    --data-urlencode 'userId=user-8' --data-urlencode 'type=LOGIN' \
    --data-urlencode 'fromMs=2000' --data-urlencode 'toMs=1000' "$base/v1/events")
[[ "$status" == 400 ]]
status=$(curl -sS -o /dev/null -w '%{http_code}' -G --data-urlencode 'topic=security' \
    --data-urlencode 'userId=missing' "$base/v1/events/latest")
[[ "$status" == 404 ]]
status=$(curl -sS -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' \
    -d '{"topic":"missing","userId":"user-8","type":"LOGIN","eventTimeMs":1000,"value":"ok"}' \
    "$base/v1/events")
[[ "$status" == 404 ]]
status=$(curl -sS -o /dev/null -w '%{http_code}' -H 'Content-Type: application/json' \
    -d '{"topic":"security","userId":"user-8","type":"LOGIN","eventTimeMs":1000,"value":"bad\nline"}' \
    "$base/v1/events")
[[ "$status" == 400 ]]

stop_server
start_server
latest=$(curl -fsS -G --data-urlencode 'topic=security' --data-urlencode 'userId=user-8' \
    "$base/v1/events/latest")
[[ "$latest" == *'"type":"LOGIN"'* ]]
echo "HTTP API and restart persistence passed"
