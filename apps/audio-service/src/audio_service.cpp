#include "audio_service.hpp"
#include "recording_manager.hpp"
#include "transcription_service.hpp"
#include "websocket_server.hpp"
#include <iostream>
#include <thread>

AudioService::AudioService() 
    : initialized_(false)
    , running_(false) {
}

AudioService::~AudioService() {
    shutdown();
}

bool AudioService::initialize(const std::string& token, int websocket_port) {
    try {
        // Initialize transcription service
        auto transcription_service = std::make_shared<TranscriptionService>();
        if (!transcription_service->initialize()) {
            std::cerr << "Failed to initialize transcription service" << std::endl;
            return false;
        }
        
        // Initialize recording manager
        recording_manager_ = std::make_unique<RecordingManager>(transcription_service);
        if (!recording_manager_->initialize("./recordings")) {
            std::cerr << "Failed to initialize recording manager" << std::endl;
            return false;
        }
        
        // Set up recording callbacks
        recording_manager_->setTranscriptionCallback([this](const nlohmann::json& result) {
            nlohmann::json message = {
                {"type", "transcription_result"},
                {"data", result}
            };
            sendWebSocketMessage(message);
        });
        
        recording_manager_->setRecordingEventCallback([this](const nlohmann::json& event) {
            nlohmann::json message = {
                {"type", "recording_event"},
                {"data", event}
            };
            sendWebSocketMessage(message);
        });
        
        // Initialize WebSocket server
        websocket_server_ = std::make_unique<WebSocketServer>();
        if (!websocket_server_->initialize(websocket_port)) {
            std::cerr << "Failed to initialize WebSocket server" << std::endl;
            return false;
        }
        
        websocket_server_->setMessageHandler([this](const std::string& message) {
            handleWebSocketMessage(message);
        });
        
        // Initialize Discord client
        DiscordCoreAPI::DiscordCoreClientConfig client_config;
        client_config.botToken = token;
        client_config.logLevel = DiscordCoreAPI::LogLevel::Info;
        
        discord_client_ = std::make_unique<DiscordCoreAPI::DiscordCoreClient>(client_config);
        
        // Set up Discord event handlers
        setupDiscordEventHandlers();
        
        // Start transcription service
        transcription_service->start();
        
        initialized_ = true;
        std::cout << "Audio service initialized successfully" << std::endl;
        return true;
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to initialize audio service: " << e.what() << std::endl;
        return false;
    }
}

void AudioService::run() {
    if (!initialized_) {
        std::cerr << "Audio service not initialized" << std::endl;
        return;
    }
    
    running_ = true;
    
    // Start WebSocket server
    websocket_server_->start();
    
    // Run Discord client (this blocks)
    discord_client_->runBot();
}

void AudioService::shutdown() {
    if (!running_) {
        return;
    }
    
    running_ = false;
    
    std::cout << "Shutting down audio service..." << std::endl;
    
    // Stop WebSocket server
    if (websocket_server_) {
        websocket_server_->stop();
    }
    
    // Stop all recordings
    if (recording_manager_) {
        auto active_recordings = recording_manager_->getActiveRecordings();
        for (const auto& guild_id : active_recordings) {
            recording_manager_->stopRecording(guild_id);
        }
    }
    
    // Disconnect from Discord
    if (discord_client_) {
        // DiscordCoreAPI doesn't have an explicit shutdown method
        // The destructor will handle cleanup
    }
    
    std::cout << "Audio service shutdown complete" << std::endl;
}

bool AudioService::startRecording(const std::string& guild_id, const std::string& channel_id, 
                                 const std::string& user_id, const nlohmann::json& config) {
    if (!recording_manager_) {
        return false;
    }
    
    std::string recording_id = recording_manager_->startRecording(guild_id, channel_id, user_id, config);
    return !recording_id.empty();
}

bool AudioService::stopRecording(const std::string& guild_id) {
    if (!recording_manager_) {
        return false;
    }
    
    return recording_manager_->stopRecording(guild_id);
}

bool AudioService::isRecording(const std::string& guild_id) const {
    if (!recording_manager_) {
        return false;
    }
    
    return recording_manager_->isRecording(guild_id);
}

void AudioService::handleWebSocketMessage(const std::string& message) {
    try {
        auto json_message = nlohmann::json::parse(message);
        
        if (!json_message.contains("type")) {
            std::cerr << "Invalid WebSocket message: missing type" << std::endl;
            return;
        }
        
        std::string type = json_message["type"];
        
        if (type == "start_recording") {
            if (!json_message.contains("guild_id") || !json_message.contains("channel_id") || 
                !json_message.contains("user_id")) {
                std::cerr << "Invalid start_recording message: missing required fields" << std::endl;
                return;
            }
            
            std::string guild_id = json_message["guild_id"];
            std::string channel_id = json_message["channel_id"];
            std::string user_id = json_message["user_id"];
            nlohmann::json config = json_message.value("config", nlohmann::json{});
            
            bool success = startRecording(guild_id, channel_id, user_id, config);
            
            nlohmann::json response = {
                {"type", "start_recording_response"},
                {"success", success},
                {"guild_id", guild_id}
            };
            sendWebSocketMessage(response);
            
        } else if (type == "stop_recording") {
            if (!json_message.contains("guild_id")) {
                std::cerr << "Invalid stop_recording message: missing guild_id" << std::endl;
                return;
            }
            
            std::string guild_id = json_message["guild_id"];
            bool success = stopRecording(guild_id);
            
            nlohmann::json response = {
                {"type", "stop_recording_response"},
                {"success", success},
                {"guild_id", guild_id}
            };
            sendWebSocketMessage(response);
            
        } else if (type == "get_status") {
            auto active_recordings = recording_manager_->getActiveRecordings();
            
            nlohmann::json response = {
                {"type", "status_response"},
                {"active_recordings", active_recordings},
                {"connection_count", websocket_server_->getConnectionCount()}
            };
            sendWebSocketMessage(response);
            
        } else {
            std::cerr << "Unknown WebSocket message type: " << type << std::endl;
        }
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to handle WebSocket message: " << e.what() << std::endl;
    }
}

void AudioService::sendWebSocketMessage(const nlohmann::json& message) {
    if (websocket_server_) {
        websocket_server_->broadcastMessage(message);
    }
}

void AudioService::setupDiscordEventHandlers() {
    // Voice state update handler
    discord_client_->addFunction(DiscordCoreAPI::EventType::Voice_State_Update,
        [this](DiscordCoreAPI::VoiceStateUpdateData voice_state_data) {
            onVoiceStateUpdate(voice_state_data);
        });
    
    // Voice server update handler
    discord_client_->addFunction(DiscordCoreAPI::EventType::Voice_Server_Update,
        [this](DiscordCoreAPI::VoiceServerUpdateData voice_server_data) {
            onVoiceServerUpdate(voice_server_data);
        });
    
    // Audio data handler
    discord_client_->addFunction(DiscordCoreAPI::EventType::Audio_Data,
        [this](DiscordCoreAPI::AudioFrameData audio_data) {
            if (recording_manager_) {
                recording_manager_->processAudioData(std::to_string(audio_data.guildId), audio_data);
            }
        });
}

void AudioService::onVoiceStateUpdate(DiscordCoreAPI::VoiceStateUpdateData voice_state_data) {
    if (!recording_manager_) {
        return;
    }
    
    std::string guild_id = std::to_string(voice_state_data.guildId);
    std::string user_id = std::to_string(voice_state_data.userId);
    
    // Check if user is speaking (simplified - in reality you'd need to track speaking state)
    bool speaking = voice_state_data.channelId != 0; // User joined a channel
    
    recording_manager_->onUserSpeaking(guild_id, user_id, speaking);
    
    // Notify via WebSocket
    nlohmann::json event = {
        {"type", "voice_state_update"},
        {"guild_id", guild_id},
        {"user_id", user_id},
        {"channel_id", std::to_string(voice_state_data.channelId)},
        {"speaking", speaking}
    };
    sendWebSocketMessage(event);
}

void AudioService::onVoiceServerUpdate(DiscordCoreAPI::VoiceServerUpdateData voice_server_data) {
    // Handle voice server updates for connection management
    std::cout << "Voice server update for guild " << voice_server_data.guildId << std::endl;
}