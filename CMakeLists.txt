cmake_minimum_required(VERSION 3.16)
project(StreamForge LANGUAGES CXX)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(SQLite3 REQUIRED)
include(FetchContent)

set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(httplib
    URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.61.0.tar.gz
    URL_HASH SHA256=f03bdb0bee4911d6db0335bc103f0f441ae70c527e993c1f4b3f177586b042d3
)
FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
)
FetchContent_MakeAvailable(httplib json)

add_library(streamforge
    src/broker.cpp
    src/consumer.cpp
    src/eventindex.cpp
    src/logstorage.cpp
    src/messagelog.cpp
)
target_include_directories(streamforge PUBLIC include)
target_link_libraries(streamforge PUBLIC SQLite::SQLite3)

add_executable(streamforge_demo app/main.cpp)
target_link_libraries(streamforge_demo PRIVATE streamforge)

add_executable(streamforge_server app/server.cpp app/topiccatalog.cpp)
target_include_directories(streamforge_server PRIVATE app)
target_link_libraries(streamforge_server PRIVATE streamforge httplib::httplib nlohmann_json::nlohmann_json)

add_executable(streamforge_stress bench/stress.cpp)
target_link_libraries(streamforge_stress PRIVATE streamforge)

add_executable(streamforge_lookup_stress bench/lookup_stress.cpp)
target_link_libraries(streamforge_lookup_stress PRIVATE streamforge)

include(CTest)
if(BUILD_TESTING)
    add_executable(lookup_test tests/lookup_test.cpp)
    target_link_libraries(lookup_test PRIVATE streamforge)
    add_test(NAME lookup COMMAND lookup_test)
    find_program(CURL_EXECUTABLE curl)
    if(CURL_EXECUTABLE)
        add_test(NAME api COMMAND bash ${CMAKE_SOURCE_DIR}/tests/api_smoke.sh
                 $<TARGET_FILE:streamforge_server>)
    endif()
endif()
