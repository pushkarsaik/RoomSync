cmake_minimum_required(VERSION 3.16)
project(RoomSync LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(roomsync-core src/input.cpp src/scheduler.cpp src/datasets.cpp)
target_include_directories(roomsync-core PUBLIC src)
if(MSVC)
    target_compile_options(roomsync-core PRIVATE /W4 /utf-8)
else()
    target_compile_options(roomsync-core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(roomsync src/main.cpp)
target_link_libraries(roomsync PRIVATE roomsync-core)

if(WIN32)
    add_executable(roomsync-web src/server.cpp)
    target_link_libraries(roomsync-web PRIVATE roomsync-core ws2_32)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(roomsync-tests tests/tests.cpp)
    target_link_libraries(roomsync-tests PRIVATE roomsync-core)
    add_test(NAME roomsync-core-tests COMMAND roomsync-tests)
endif()
