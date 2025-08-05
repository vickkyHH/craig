#pragma once

#include <DiscordCoreAPI/Index.hpp>
#include <nlohmann/json.hpp>
#include <memory>
#include <vector>
#include <chrono>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>

class TranscriptionService;

struct AudioChunk {
    std::vector<uint8_t> data;
    std::chrono::steady_clock::time_point timestamp;
    std::string user_id;
    uint32_t sequence_number;
};

enum class RecordingTrack {
    TRACK_A,
    TRACK_B
};

class DualChannelRecorder {
public:
    DualChannelRecorder(const std::string& recording_id, 
                       const std::string& output_path,
                       std::shared_ptr<TranscriptionService> transcription_service);
    ~DualChannelRecorder();

    bool initialize();
    void start();
    void stop();
    
    // Audio data handling
    void processAudioData(const DiscordCoreAPI::AudioFrameData& audio_data);
    void onUserSpeaking(const std::string& user_id, bool speaking);
    
    // Configuration
    void setSilenceThreshold(std::chrono::milliseconds threshold) { silence_threshold_ = threshold; }
    void setTranscriptionEnabled(bool enabled) { transcription_enabled_ = enabled; }
    
    // Status
    bool isRecording() const { return recording_.load(); }
    RecordingTrack getCurrentTrack() const { return current_track_.load(); }
    size_t getTotalChunks() const { return total_chunks_.load(); }

private:
    std::string recording_id_;
    std::string output_path_;
    std::shared_ptr<TranscriptionService> transcription_service_;
    
    // Recording state
    std::atomic<bool> recording_{false};
    std::atomic<bool> should_stop_{false};
    std::atomic<RecordingTrack> current_track_{RecordingTrack::TRACK_A};
    std::atomic<size_t> total_chunks_{0};
    
    // Timing and silence detection
    std::chrono::milliseconds silence_threshold_{3000}; // 3 seconds
    std::chrono::steady_clock::time_point last_audio_time_;
    std::atomic<bool> in_silence_{false};
    std::atomic<bool> transcription_enabled_{true};
    
    // Audio buffers for dual tracks
    std::queue<AudioChunk> track_a_buffer_;
    std::queue<AudioChunk> track_b_buffer_;
    std::mutex track_a_mutex_;
    std::mutex track_b_mutex_;
    
    // File handles
    std::unique_ptr<std::ofstream> track_a_file_;
    std::unique_ptr<std::ofstream> track_b_file_;
    std::unique_ptr<std::ofstream> metadata_file_;
    
    // Worker threads
    std::thread recording_thread_;
    std::thread silence_monitor_thread_;
    std::thread transcription_thread_;
    
    // Synchronization
    std::mutex state_mutex_;
    std::condition_variable cv_;
    
    // User tracking
    std::unordered_map<std::string, bool> user_speaking_state_;
    std::mutex user_state_mutex_;
    
    // Private methods
    void recordingWorker();
    void silenceMonitorWorker();
    void transcriptionWorker();
    
    void switchToTrack(RecordingTrack new_track);
    void flushTrackBuffer(RecordingTrack track);
    void writeAudioChunk(const AudioChunk& chunk, RecordingTrack track);
    void writeMetadata(const nlohmann::json& metadata);
    
    bool isAnySpeaking() const;
    void updateSilenceState();
    void triggerTranscription(RecordingTrack completed_track);
    
    std::string getTrackFilename(RecordingTrack track) const;
    std::string getMetadataFilename() const;
};