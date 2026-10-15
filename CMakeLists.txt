cmake_minimum_required(VERSION 3.16)
project(StreamForge LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(SQLite3 REQUIRED)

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

add_executable(streamforge_stress bench/stress.cpp)
target_link_libraries(streamforge_stress PRIVATE streamforge)

add_executable(streamforge_lookup_stress bench/lookup_stress.cpp)
target_link_libraries(streamforge_lookup_stress PRIVATE streamforge)

include(CTest)
if(BUILD_TESTING)
    add_executable(lookup_test tests/lookup_test.cpp)
    target_link_libraries(lookup_test PRIVATE streamforge)
    add_test(NAME lookup COMMAND lookup_test)
endif()
