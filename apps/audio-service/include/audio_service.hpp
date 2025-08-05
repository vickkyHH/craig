#pragma once

#include <DiscordCoreAPI/Index.hpp>
#include <nlohmann/json.hpp>
#include <memory>
#include <unordered_map>
#include <string>

class RecordingManager;
class WebSocketServer;

class AudioService {
public:
    AudioService();
    ~AudioService();

    bool initialize(const std::string& token, int websocket_port = 8080);
    void run();
    void shutdown();

    // Recording management
    bool startRecording(const std::string& guild_id, const std::string& channel_id, 
                       const std::string& user_id, const nlohmann::json& config);
    bool stopRecording(const std::string& guild_id);
    bool isRecording(const std::string& guild_id) const;

    // WebSocket message handling
    void handleWebSocketMessage(const std::string& message);
    void sendWebSocketMessage(const nlohmann::json& message);

private:
    std::unique_ptr<DiscordCoreAPI::DiscordCoreClient> discord_client_;
    std::unique_ptr<RecordingManager> recording_manager_;
    std::unique_ptr<WebSocketServer> websocket_server_;
    
    bool initialized_;
    bool running_;
    
    void setupDiscordEventHandlers();
    void onVoiceStateUpdate(DiscordCoreAPI::VoiceStateUpdateData voice_state_data);
    void onVoiceServerUpdate(DiscordCoreAPI::VoiceServerUpdateData voice_server_data);
};