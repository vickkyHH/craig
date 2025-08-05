#include "recording_manager.hpp"
#include <iostream>
#include <filesystem>
#include <random>
#include <sstream>
#include <iomanip>

RecordingManager::RecordingManager(std::shared_ptr<TranscriptionService> transcription_service)
    : transcription_service_(transcription_service) {
}

RecordingManager::~RecordingManager() {
    // Stop all active sessions
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    for (auto& [guild_id, session] : active_sessions_) {
        if (session && session->active) {
            session->recorder->stop();
        }
    }
}

bool RecordingManager::initialize(const std::string& recordings_path) {
    recordings_path_ = recordings_path;
    
    try {
        // Create recordings directory if it doesn't exist
        std::filesystem::create_directories(recordings_path);
        
        // Set default configuration
        default_config_ = {
            {"silence_threshold_ms", 3000},
            {"transcription_enabled", true},
            {"output_format", "dual_channel"},
            {"max_recording_hours", 6}
        };
        
        std::cout << "Recording manager initialized with path: " << recordings_path << std::endl;
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to initialize recording manager: " << e.what() << std::endl;
        return false;
    }
}

std::string RecordingManager::startRecording(const std::string& guild_id, 
                                           const std::string& channel_id,
                                           const std::string& user_id,
                                           const nlohmann::json& config) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    // Check if recording already exists for this guild
    if (active_sessions_.find(guild_id) != active_sessions_.end()) {
        std::cerr << "Recording already active for guild " << guild_id << std::endl;
        return "";
    }
    
    try {
        // Generate unique recording ID
        std::string recording_id = generateRecordingId();
        std::string recording_path = getRecordingPath(recording_id);
        
        // Merge config with defaults
        nlohmann::json merged_config = default_config_;
        merged_config.update(config);
        
        // Create recording session
        auto session = std::make_unique<RecordingSession>();
        session->recording_id = recording_id;
        session->guild_id = guild_id;
        session->channel_id = channel_id;
        session->user_id = user_id;
        session->start_time = std::chrono::steady_clock::now();
        session->config = merged_config;
        session->active = false;
        
        // Create dual channel recorder
        session->recorder = std::make_unique<DualChannelRecorder>(
            recording_id, recording_path, transcription_service_
        );
        
        // Configure recorder
        if (merged_config.contains("silence_threshold_ms")) {
            session->recorder->setSilenceThreshold(
                std::chrono::milliseconds(merged_config["silence_threshold_ms"])
            );
        }
        
        if (merged_config.contains("transcription_enabled")) {
            session->recorder->setTranscriptionEnabled(merged_config["transcription_enabled"]);
        }
        
        // Initialize recorder
        if (!session->recorder->initialize()) {
            std::cerr << "Failed to initialize recorder for " << recording_id << std::endl;
            return "";
        }
        
        // Start recording
        session->recorder->start();
        session->active = true;
        
        // Store session
        active_sessions_[guild_id] = std::move(session);
        
        std::cout << "Started recording " << recording_id << " for guild " << guild_id << std::endl;
        
        // Notify recording event
        notifyRecordingEvent("recording_started", guild_id, {
            {"recording_id", recording_id},
            {"channel_id", channel_id},
            {"user_id", user_id},
            {"config", merged_config}
        });
        
        return recording_id;
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to start recording for guild " << guild_id << ": " << e.what() << std::endl;
        return "";
    }
}

bool RecordingManager::stopRecording(const std::string& guild_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = active_sessions_.find(guild_id);
    if (it == active_sessions_.end()) {
        std::cerr << "No active recording found for guild " << guild_id << std::endl;
        return false;
    }
    
    try {
        auto& session = it->second;
        
        if (session->active && session->recorder) {
            session->recorder->stop();
            session->active = false;
            
            std::cout << "Stopped recording " << session->recording_id << " for guild " << guild_id << std::endl;
            
            // Notify recording event
            notifyRecordingEvent("recording_stopped", guild_id, {
                {"recording_id", session->recording_id},
                {"duration_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - session->start_time).count()}
            });
        }
        
        // Clean up session
        cleanupSession(guild_id);
        
        return true;
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to stop recording for guild " << guild_id << ": " << e.what() << std::endl;
        return false;
    }
}

bool RecordingManager::pauseRecording(const std::string& guild_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = active_sessions_.find(guild_id);
    if (it == active_sessions_.end() || !it->second->active) {
        return false;
    }
    
    // For now, pause is implemented as stop
    // In a more advanced implementation, you could pause the recording
    // without stopping the underlying audio capture
    return stopRecording(guild_id);
}

bool RecordingManager::resumeRecording(const std::string& guild_id) {
    // Resume would require storing the session state and restarting
    // This is a placeholder for future implementation
    return false;
}

void RecordingManager::processAudioData(const std::string& guild_id, 
                                       const DiscordCoreAPI::AudioFrameData& audio_data) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = active_sessions_.find(guild_id);
    if (it != active_sessions_.end() && it->second->active && it->second->recorder) {
        it->second->recorder->processAudioData(audio_data);
    }
}

void RecordingManager::onUserSpeaking(const std::string& guild_id, 
                                     const std::string& user_id, 
                                     bool speaking) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = active_sessions_.find(guild_id);
    if (it != active_sessions_.end() && it->second->active && it->second->recorder) {
        it->second->recorder->onUserSpeaking(user_id, speaking);
    }
}

RecordingSession* RecordingManager::getSession(const std::string& guild_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = active_sessions_.find(guild_id);
    return (it != active_sessions_.end()) ? it->second.get() : nullptr;
}

std::vector<std::string> RecordingManager::getActiveRecordings() const {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    std::vector<std::string> active_recordings;
    for (const auto& [guild_id, session] : active_sessions_) {
        if (session && session->active) {
            active_recordings.push_back(guild_id);
        }
    }
    
    return active_recordings;
}

bool RecordingManager::isRecording(const std::string& guild_id) const {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = active_sessions_.find(guild_id);
    return (it != active_sessions_.end() && it->second->active);
}

std::string RecordingManager::generateRecordingId() {
    // Generate a unique recording ID using timestamp and random component
    auto now = std::chrono::system_clock::now();
    auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();
    
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(1000, 9999);
    
    std::stringstream ss;
    ss << std::hex << timestamp << "_" << dis(gen);
    return ss.str();
}

std::string RecordingManager::getRecordingPath(const std::string& recording_id) const {
    return recordings_path_ + "/" + recording_id;
}

void RecordingManager::cleanupSession(const std::string& guild_id) {
    auto it = active_sessions_.find(guild_id);
    if (it != active_sessions_.end()) {
        active_sessions_.erase(it);
    }
}

void RecordingManager::onTranscriptionComplete(const TranscriptionResult& result) {
    if (transcription_callback_) {
        nlohmann::json callback_data = {
            {"recording_id", result.recording_id},
            {"track_name", result.track_name},
            {"text", result.text},
            {"confidence", result.confidence},
            {"segments", nlohmann::json::array()}
        };
        
        for (size_t i = 0; i < result.segments.size() && i < result.timestamps.size(); ++i) {
            nlohmann::json segment = {
                {"text", result.segments[i]},
                {"start", result.timestamps[i].first},
                {"end", result.timestamps[i].second}
            };
            callback_data["segments"].push_back(segment);
        }
        
        transcription_callback_(callback_data);
    }
}

void RecordingManager::notifyRecordingEvent(const std::string& event_type, 
                                          const std::string& guild_id,
                                          const nlohmann::json& data) {
    if (recording_event_callback_) {
        nlohmann::json event = {
            {"type", event_type},
            {"guild_id", guild_id},
            {"timestamp", std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count()},
            {"data", data}
        };
        
        recording_event_callback_(event);
    }
}