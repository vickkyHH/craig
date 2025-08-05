#pragma once

#include <whisper.h>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>
#include <memory>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <functional>

struct TranscriptionRequest {
    std::string recording_id;
    std::string audio_file_path;
    std::string track_name;
    std::chrono::steady_clock::time_point start_time;
    std::chrono::steady_clock::time_point end_time;
    std::function<void(const nlohmann::json&)> callback;
};

struct TranscriptionResult {
    std::string recording_id;
    std::string track_name;
    std::string text;
    std::vector<std::pair<float, float>> timestamps; // start, end times
    std::vector<std::string> segments;
    float confidence;
    std::chrono::steady_clock::time_point processed_at;
};

class TranscriptionService {
public:
    TranscriptionService();
    ~TranscriptionService();

    bool initialize(const std::string& model_path = "models/ggml-base.en.bin");
    void start();
    void stop();
    
    // Transcription requests
    void transcribeAudio(const TranscriptionRequest& request);
    void transcribeAudioAsync(const std::string& recording_id,
                             const std::string& audio_file_path,
                             const std::string& track_name,
                             std::function<void(const TranscriptionResult&)> callback);
    
    // Configuration
    void setLanguage(const std::string& language) { language_ = language; }
    void setThreadCount(int threads) { thread_count_ = threads; }
    void setMaxSegmentLength(int max_len) { max_segment_length_ = max_len; }
    
    // Status
    bool isInitialized() const { return initialized_.load(); }
    bool isRunning() const { return running_.load(); }
    size_t getQueueSize() const;

private:
    whisper_context* whisper_ctx_;
    std::atomic<bool> initialized_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> should_stop_{false};
    
    // Configuration
    std::string model_path_;
    std::string language_{"en"};
    int thread_count_{4};
    int max_segment_length_{30}; // seconds
    
    // Request queue
    std::queue<TranscriptionRequest> request_queue_;
    std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    
    // Worker threads
    std::vector<std::thread> worker_threads_;
    int worker_count_{2};
    
    // Private methods
    void workerThread();
    TranscriptionResult processTranscription(const TranscriptionRequest& request);
    std::vector<float> loadAudioFile(const std::string& file_path);
    bool preprocessAudio(std::vector<float>& audio_data);
    nlohmann::json resultToJson(const TranscriptionResult& result);
};