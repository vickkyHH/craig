#include "audio_service.hpp"
#include <iostream>
#include <signal.h>
#include <fstream>
#include <nlohmann/json.hpp>

std::unique_ptr<AudioService> g_audio_service;

void signalHandler(int signal) {
    std::cout << "\nReceived signal " << signal << ", shutting down gracefully..." << std::endl;
    if (g_audio_service) {
        g_audio_service->shutdown();
    }
    exit(0);
}

nlohmann::json loadConfig(const std::string& config_path) {
    std::ifstream config_file(config_path);
    if (!config_file.is_open()) {
        std::cerr << "Failed to open config file: " << config_path << std::endl;
        return {};
    }
    
    nlohmann::json config;
    try {
        config_file >> config;
    } catch (const std::exception& e) {
        std::cerr << "Failed to parse config file: " << e.what() << std::endl;
        return {};
    }
    
    return config;
}

int main(int argc, char* argv[]) {
    std::cout << "Craig Audio Service v1.0.0" << std::endl;
    std::cout << "High-performance Discord voice recording with DiscordCoreAPI" << std::endl;
    
    // Setup signal handlers
    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);
    
    // Load configuration
    std::string config_path = "config.json";
    if (argc > 1) {
        config_path = argv[1];
    }
    
    auto config = loadConfig(config_path);
    if (config.empty()) {
        std::cerr << "Failed to load configuration, using defaults" << std::endl;
        config = {
            {"discord", {
                {"token", ""},
                {"intents", {
                    "guilds",
                    "guild_voice_states",
                    "guild_messages"
                }}
            }},
            {"websocket", {
                {"port", 8080}
            }},
            {"recording", {
                {"output_path", "./recordings"},
                {"silence_threshold_ms", 3000},
                {"transcription_enabled", true}
            }},
            {"transcription", {
                {"model_path", "models/ggml-base.en.bin"},
                {"language", "en"},
                {"thread_count", 4}
            }}
        };
    }
    
    // Validate required configuration
    if (!config.contains("discord") || !config["discord"].contains("token") || 
        config["discord"]["token"].get<std::string>().empty()) {
        std::cerr << "Error: Discord token is required in configuration" << std::endl;
        return 1;
    }
    
    // Initialize audio service
    g_audio_service = std::make_unique<AudioService>();
    
    std::string token = config["discord"]["token"];
    int websocket_port = config["websocket"].value("port", 8080);
    
    if (!g_audio_service->initialize(token, websocket_port)) {
        std::cerr << "Failed to initialize audio service" << std::endl;
        return 1;
    }
    
    std::cout << "Audio service initialized successfully" << std::endl;
    std::cout << "WebSocket server listening on port " << websocket_port << std::endl;
    std::cout << "Press Ctrl+C to stop..." << std::endl;
    
    // Run the service
    g_audio_service->run();
    
    return 0;
}