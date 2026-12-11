FROM ubuntu:24.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates cmake curl g++ make libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY CMakeLists.txt .
COPY include include
COPY src src
COPY app app
COPY bench bench
COPY tests tests
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build --parallel 2 \
    && ctest --test-dir build --output-on-failure

FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
    libsqlite3-0 libstdc++6 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=build /src/build/streamforge_demo .
COPY --from=build /src/build/streamforge_server .
COPY --from=build /src/build/streamforge_stress .
COPY --from=build /src/build/streamforge_lookup_stress .
RUN mkdir data && chown 10001:10001 data
USER 10001:10001

ENV STREAMFORGE_HOST=0.0.0.0
EXPOSE 8080
CMD ["./streamforge_server"]
