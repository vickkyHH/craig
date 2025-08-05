cmake_minimum_required(VERSION 3.20)
project(craig-audio-service)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Find required packages
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)

# DiscordCoreAPI
include(FetchContent)
FetchContent_Declare(
    DiscordCoreAPI
    GIT_REPOSITORY https://github.com/RealTimeChris/DiscordCoreAPI.git
    GIT_TAG main
)
FetchContent_MakeAvailable(DiscordCoreAPI)

# WebSocket++ for communication with Node.js
FetchContent_Declare(
    websocketpp
    GIT_REPOSITORY https://github.com/zaphoyd/websocketpp.git
    GIT_TAG master
)
FetchContent_MakeAvailable(websocketpp)

# JSON library
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# OpenAI Whisper for transcription
FetchContent_Declare(
    whisper_cpp
    GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
    GIT_TAG master
)
FetchContent_MakeAvailable(whisper_cpp)

# Source files
set(SOURCES
    src/main.cpp
    src/audio_service.cpp
    src/recording_manager.cpp
    src/dual_channel_recorder.cpp
    src/transcription_service.cpp
    src/websocket_server.cpp
)

# Create executable
add_executable(${PROJECT_NAME} ${SOURCES})

# Link libraries
target_link_libraries(${PROJECT_NAME} 
    PRIVATE 
    DiscordCoreAPI::DiscordCoreAPI
    nlohmann_json::nlohmann_json
    whisper
    Threads::Threads
)

# Include directories
target_include_directories(${PROJECT_NAME} 
    PRIVATE 
    ${websocketpp_SOURCE_DIR}
    include/
)

# Compiler flags
target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -O3)