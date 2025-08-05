#include "transcription_service.hpp"
#include <iostream>
#include <fstream>
#include <algorithm>
#include <cstring>

TranscriptionService::TranscriptionService() 
    : whisper_ctx_(nullptr) {
}

TranscriptionService::~TranscriptionService() {
    stop();
    if (whisper_ctx_) {
        whisper_free(whisper_ctx_);
    }
}

bool TranscriptionService::initialize(const std::string& model_path) {
    model_path_ = model_path;
    
    // Initialize Whisper context
    whisper_ctx_ = whisper_init_from_file(model_path.c_str());
    if (!whisper_ctx_) {
        std::cerr << "Failed to initialize Whisper model from " << model_path << std::endl;
        return false;
    }
    
    initialized_.store(true);
    std::cout << "Transcription service initialized with model: " << model_path << std::endl;
    return true;
}

void TranscriptionService::start() {
    if (!initialized_.load()) {
        std::cerr << "Transcription service not initialized" << std::endl;
        return;
    }
    
    if (running_.load()) {
        return; // Already running
    }
    
    running_.store(true);
    should_stop_.store(false);
    
    // Start worker threads
    worker_threads_.clear();
    for (int i = 0; i < worker_count_; ++i) {
        worker_threads_.emplace_back(&TranscriptionService::workerThread, this);
    }
    
    std::cout << "Transcription service started with " << worker_count_ << " workers" << std::endl;
}

void TranscriptionService::stop() {
    if (!running_.load()) {
        return;
    }
    
    should_stop_.store(true);
    running_.store(false);
    
    // Notify all workers
    queue_cv_.notify_all();
    
    // Join worker threads
    for (auto& thread : worker_threads_) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    worker_threads_.clear();
    
    // Clear pending requests
    std::lock_guard<std::mutex> lock(queue_mutex_);
    while (!request_queue_.empty()) {
        request_queue_.pop();
    }
    
    std::cout << "Transcription service stopped" << std::endl;
}

void TranscriptionService::transcribeAudio(const TranscriptionRequest& request) {
    if (!running_.load()) {
        std::cerr << "Transcription service not running" << std::endl;
        return;
    }
    
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        request_queue_.push(request);
    }
    queue_cv_.notify_one();
}

void TranscriptionService::transcribeAudioAsync(const std::string& recording_id,
                                               const std::string& audio_file_path,
                                               const std::string& track_name,
                                               std::function<void(const TranscriptionResult&)> callback) {
    TranscriptionRequest request;
    request.recording_id = recording_id;
    request.audio_file_path = audio_file_path;
    request.track_name = track_name;
    request.start_time = std::chrono::steady_clock::now();
    request.callback = [callback](const nlohmann::json& result_json) {
        // Convert JSON back to TranscriptionResult
        TranscriptionResult result;
        result.recording_id = result_json["recording_id"];
        result.track_name = result_json["track_name"];
        result.text = result_json["text"];
        result.confidence = result_json["confidence"];
        result.processed_at = std::chrono::steady_clock::now();
        
        if (result_json.contains("segments")) {
            for (const auto& seg : result_json["segments"]) {
                result.segments.push_back(seg["text"]);
                result.timestamps.emplace_back(seg["start"], seg["end"]);
            }
        }
        
        callback(result);
    };
    
    transcribeAudio(request);
}

size_t TranscriptionService::getQueueSize() const {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    return request_queue_.size();
}

void TranscriptionService::workerThread() {
    while (!should_stop_.load()) {
        TranscriptionRequest request;
        
        // Wait for a request
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            queue_cv_.wait(lock, [this] { 
                return should_stop_.load() || !request_queue_.empty(); 
            });
            
            if (should_stop_.load()) break;
            
            if (request_queue_.empty()) continue;
            
            request = request_queue_.front();
            request_queue_.pop();
        }
        
        // Process the transcription
        try {
            TranscriptionResult result = processTranscription(request);
            
            // Call the callback with the result
            if (request.callback) {
                nlohmann::json result_json = resultToJson(result);
                request.callback(result_json);
            }
        } catch (const std::exception& e) {
            std::cerr << "Transcription error for " << request.recording_id 
                     << ": " << e.what() << std::endl;
        }
    }
}

TranscriptionResult TranscriptionService::processTranscription(const TranscriptionRequest& request) {
    TranscriptionResult result;
    result.recording_id = request.recording_id;
    result.track_name = request.track_name;
    result.processed_at = std::chrono::steady_clock::now();
    
    // Load audio file
    std::vector<float> audio_data = loadAudioFile(request.audio_file_path);
    if (audio_data.empty()) {
        result.text = "";
        result.confidence = 0.0f;
        return result;
    }
    
    // Preprocess audio
    if (!preprocessAudio(audio_data)) {
        result.text = "";
        result.confidence = 0.0f;
        return result;
    }
    
    // Set up Whisper parameters
    whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.language = language_.c_str();
    params.n_threads = thread_count_;
    params.translate = false;
    params.no_context = false;
    params.single_segment = false;
    params.print_realtime = false;
    params.print_progress = false;
    params.print_timestamps = true;
    params.print_special = false;
    
    // Run transcription
    int ret = whisper_full(whisper_ctx_, params, audio_data.data(), audio_data.size());
    if (ret != 0) {
        std::cerr << "Whisper transcription failed with code " << ret << std::endl;
        result.text = "";
        result.confidence = 0.0f;
        return result;
    }
    
    // Extract results
    const int n_segments = whisper_full_n_segments(whisper_ctx_);
    std::string full_text;
    float total_confidence = 0.0f;
    int confidence_count = 0;
    
    for (int i = 0; i < n_segments; ++i) {
        const char* text = whisper_full_get_segment_text(whisper_ctx_, i);
        const int64_t start_time = whisper_full_get_segment_t0(whisper_ctx_, i);
        const int64_t end_time = whisper_full_get_segment_t1(whisper_ctx_, i);
        
        if (text && strlen(text) > 0) {
            std::string segment_text(text);
            
            // Remove leading/trailing whitespace
            segment_text.erase(0, segment_text.find_first_not_of(" \t\n\r"));
            segment_text.erase(segment_text.find_last_not_of(" \t\n\r") + 1);
            
            if (!segment_text.empty()) {
                if (!full_text.empty()) full_text += " ";
                full_text += segment_text;
                
                result.segments.push_back(segment_text);
                result.timestamps.emplace_back(
                    start_time / 100.0f,  // Convert to seconds
                    end_time / 100.0f
                );
                
                // Estimate confidence (Whisper doesn't provide direct confidence scores)
                // Use segment length as a proxy for confidence
                float segment_confidence = std::min(1.0f, segment_text.length() / 50.0f);
                total_confidence += segment_confidence;
                confidence_count++;
            }
        }
    }
    
    result.text = full_text;
    result.confidence = confidence_count > 0 ? total_confidence / confidence_count : 0.0f;
    
    return result;
}

std::vector<float> TranscriptionService::loadAudioFile(const std::string& file_path) {
    std::ifstream file(file_path, std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "Failed to open audio file: " << file_path << std::endl;
        return {};
    }
    
    // Get file size
    file.seekg(0, std::ios::end);
    size_t file_size = file.tellg();
    file.seekg(0, std::ios::beg);
    
    // For raw audio files, we need to skip the header information
    // and read the actual audio data
    std::vector<uint8_t> raw_data(file_size);
    file.read(reinterpret_cast<char*>(raw_data.data()), file_size);
    file.close();
    
    // Convert raw audio data to float samples
    // This is a simplified conversion - in practice, you'd need to handle
    // different audio formats, sample rates, etc.
    std::vector<float> audio_samples;
    
    // Skip headers and process audio chunks
    size_t offset = 0;
    while (offset + sizeof(uint64_t) + sizeof(uint32_t) * 3 < raw_data.size()) {
        // Read chunk header
        uint64_t timestamp;
        uint32_t user_id_hash;
        uint32_t sequence_number;
        uint32_t data_size;
        
        std::memcpy(&timestamp, raw_data.data() + offset, sizeof(timestamp));
        offset += sizeof(timestamp);
        std::memcpy(&user_id_hash, raw_data.data() + offset, sizeof(user_id_hash));
        offset += sizeof(user_id_hash);
        std::memcpy(&sequence_number, raw_data.data() + offset, sizeof(sequence_number));
        offset += sizeof(sequence_number);
        std::memcpy(&data_size, raw_data.data() + offset, sizeof(data_size));
        offset += sizeof(data_size);
        
        if (offset + data_size > raw_data.size()) break;
        
        // Convert audio data to float samples
        // Assuming 16-bit PCM audio at 48kHz (Discord's format)
        const int16_t* audio_data = reinterpret_cast<const int16_t*>(raw_data.data() + offset);
        size_t sample_count = data_size / sizeof(int16_t);
        
        for (size_t i = 0; i < sample_count; ++i) {
            audio_samples.push_back(audio_data[i] / 32768.0f);
        }
        
        offset += data_size;
    }
    
    return audio_samples;
}

bool TranscriptionService::preprocessAudio(std::vector<float>& audio_data) {
    if (audio_data.empty()) return false;
    
    // Normalize audio
    float max_amplitude = 0.0f;
    for (float sample : audio_data) {
        max_amplitude = std::max(max_amplitude, std::abs(sample));
    }
    
    if (max_amplitude > 0.0f) {
        float scale = 0.95f / max_amplitude;
        for (float& sample : audio_data) {
            sample *= scale;
        }
    }
    
    // Resample to 16kHz if needed (Whisper expects 16kHz)
    // This is a simplified resampling - in practice, you'd use a proper resampling library
    const int target_sample_rate = 16000;
    const int source_sample_rate = 48000; // Discord's sample rate
    
    if (source_sample_rate != target_sample_rate) {
        std::vector<float> resampled;
        float ratio = static_cast<float>(source_sample_rate) / target_sample_rate;
        
        for (size_t i = 0; i < audio_data.size(); i += static_cast<size_t>(ratio)) {
            resampled.push_back(audio_data[i]);
        }
        
        audio_data = std::move(resampled);
    }
    
    return true;
}

nlohmann::json TranscriptionService::resultToJson(const TranscriptionResult& result) {
    nlohmann::json json_result;
    json_result["recording_id"] = result.recording_id;
    json_result["track_name"] = result.track_name;
    json_result["text"] = result.text;
    json_result["confidence"] = result.confidence;
    json_result["processed_at"] = std::chrono::duration_cast<std::chrono::milliseconds>(
        result.processed_at.time_since_epoch()).count();
    
    json_result["segments"] = nlohmann::json::array();
    for (size_t i = 0; i < result.segments.size() && i < result.timestamps.size(); ++i) {
        nlohmann::json segment;
        segment["text"] = result.segments[i];
        segment["start"] = result.timestamps[i].first;
        segment["end"] = result.timestamps[i].second;
        json_result["segments"].push_back(segment);
    }
    
    return json_result;
}