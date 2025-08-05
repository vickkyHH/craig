#pragma once

#include "dual_channel_recorder.hpp"
#include "transcription_service.hpp"
#include <DiscordCoreAPI/Index.hpp>
#include <nlohmann/json.hpp>
#include <memory>
#include <unordered_map>
#include <string>
#include <mutex>
#include <functional>

struct RecordingSession {
    std::string recording_id;
    std::string guild_id;
    std::string channel_id;
    std::string user_id;
    std::unique_ptr<DualChannelRecorder> recorder;
    std::chrono::steady_clock::time_point start_time;
    nlohmann::json config;
    bool active;
};

class RecordingManager {
public:
    RecordingManager(std::shared_ptr<TranscriptionService> transcription_service);
    ~RecordingManager();

    bool initialize(const std::string& recordings_path);
    
    // Recording lifecycle
    std::string startRecording(const std::string& guild_id, 
                              const std::string& channel_id,
                              const std::string& user_id,
                              const nlohmann::json& config);
    bool stopRecording(const std::string& guild_id);
    bool pauseRecording(const std::string& guild_id);
    bool resumeRecording(const std::string& guild_id);
    
    // Audio data handling
    void processAudioData(const std::string& guild_id, 
                         const DiscordCoreAPI::AudioFrameData& audio_data);
    void onUserSpeaking(const std::string& guild_id, 
                       const std::string& user_id, 
                       bool speaking);
    
    // Session management
    RecordingSession* getSession(const std::string& guild_id);
    std::vector<std::string> getActiveRecordings() const;
    bool isRecording(const std::string& guild_id) const;
    
    // Configuration
    void setDefaultConfig(const nlohmann::json& config) { default_config_ = config; }
    void setRecordingsPath(const std::string& path) { recordings_path_ = path; }
    
    // Callbacks
    void setTranscriptionCallback(std::function<void(const nlohmann::json&)> callback) {
        transcription_callback_ = callback;
    }
    void setRecordingEventCallback(std::function<void(const nlohmann::json&)> callback) {
        recording_event_callback_ = callback;
    }

private:
    std::shared_ptr<TranscriptionService> transcription_service_;
    std::unordered_map<std::string, std::unique_ptr<RecordingSession>> active_sessions_;
    mutable std::mutex sessions_mutex_;
    
    std::string recordings_path_;
    nlohmann::json default_config_;
    
    // Callbacks
    std::function<void(const nlohmann::json&)> transcription_callback_;
    std::function<void(const nlohmann::json&)> recording_event_callback_;
    
    // Private methods
    std::string generateRecordingId();
    std::string getRecordingPath(const std::string& recording_id) const;
    void cleanupSession(const std::string& guild_id);
    void onTranscriptionComplete(const TranscriptionResult& result);
    void notifyRecordingEvent(const std::string& event_type, 
                             const std::string& guild_id,
                             const nlohmann::json& data = {});
};