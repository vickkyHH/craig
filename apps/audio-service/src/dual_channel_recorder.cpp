#include "dual_channel_recorder.hpp"
#include "transcription_service.hpp"
#include <fstream>
#include <iostream>
#include <filesystem>
#include <algorithm>

DualChannelRecorder::DualChannelRecorder(const std::string& recording_id, 
                                       const std::string& output_path,
                                       std::shared_ptr<TranscriptionService> transcription_service)
    : recording_id_(recording_id)
    , output_path_(output_path)
    , transcription_service_(transcription_service)
    , last_audio_time_(std::chrono::steady_clock::now()) {
}

DualChannelRecorder::~DualChannelRecorder() {
    stop();
}

bool DualChannelRecorder::initialize() {
    try {
        // Create output directory if it doesn't exist
        std::filesystem::create_directories(output_path_);
        
        // Initialize file streams
        track_a_file_ = std::make_unique<std::ofstream>(
            getTrackFilename(RecordingTrack::TRACK_A), 
            std::ios::binary
        );
        track_b_file_ = std::make_unique<std::ofstream>(
            getTrackFilename(RecordingTrack::TRACK_B), 
            std::ios::binary
        );
        metadata_file_ = std::make_unique<std::ofstream>(
            getMetadataFilename()
        );
        
        if (!track_a_file_->is_open() || !track_b_file_->is_open() || !metadata_file_->is_open()) {
            std::cerr << "Failed to open output files for recording " << recording_id_ << std::endl;
            return false;
        }
        
        // Write initial metadata
        nlohmann::json initial_metadata = {
            {"recording_id", recording_id_},
            {"start_time", std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count()},
            {"dual_channel_enabled", true},
            {"silence_threshold_ms", silence_threshold_.count()},
            {"tracks", {
                {"track_a", getTrackFilename(RecordingTrack::TRACK_A)},
                {"track_b", getTrackFilename(RecordingTrack::TRACK_B)}
            }}
        };
        writeMetadata(initial_metadata);
        
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to initialize dual channel recorder: " << e.what() << std::endl;
        return false;
    }
}

void DualChannelRecorder::start() {
    if (recording_.load()) {
        return; // Already recording
    }
    
    recording_.store(true);
    should_stop_.store(false);
    current_track_.store(RecordingTrack::TRACK_A);
    last_audio_time_ = std::chrono::steady_clock::now();
    
    // Start worker threads
    recording_thread_ = std::thread(&DualChannelRecorder::recordingWorker, this);
    silence_monitor_thread_ = std::thread(&DualChannelRecorder::silenceMonitorWorker, this);
    
    if (transcription_enabled_.load()) {
        transcription_thread_ = std::thread(&DualChannelRecorder::transcriptionWorker, this);
    }
    
    std::cout << "Started dual channel recording for " << recording_id_ << std::endl;
}

void DualChannelRecorder::stop() {
    if (!recording_.load()) {
        return; // Not recording
    }
    
    should_stop_.store(true);
    recording_.store(false);
    
    // Notify all waiting threads
    cv_.notify_all();
    
    // Join worker threads
    if (recording_thread_.joinable()) {
        recording_thread_.join();
    }
    if (silence_monitor_thread_.joinable()) {
        silence_monitor_thread_.join();
    }
    if (transcription_thread_.joinable()) {
        transcription_thread_.join();
    }
    
    // Flush remaining buffers
    flushTrackBuffer(RecordingTrack::TRACK_A);
    flushTrackBuffer(RecordingTrack::TRACK_B);
    
    // Close files
    if (track_a_file_) track_a_file_->close();
    if (track_b_file_) track_b_file_->close();
    if (metadata_file_) metadata_file_->close();
    
    // Write final metadata
    nlohmann::json final_metadata = {
        {"recording_id", recording_id_},
        {"end_time", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count()},
        {"total_chunks", total_chunks_.load()},
        {"final_track", current_track_.load() == RecordingTrack::TRACK_A ? "track_a" : "track_b"}
    };
    writeMetadata(final_metadata);
    
    std::cout << "Stopped dual channel recording for " << recording_id_ << std::endl;
}

void DualChannelRecorder::processAudioData(const DiscordCoreAPI::AudioFrameData& audio_data) {
    if (!recording_.load()) {
        return;
    }
    
    auto now = std::chrono::steady_clock::now();
    last_audio_time_ = now;
    
    // Create audio chunk
    AudioChunk chunk;
    chunk.data.assign(audio_data.audioData.begin(), audio_data.audioData.end());
    chunk.timestamp = now;
    chunk.user_id = std::to_string(audio_data.userId);
    chunk.sequence_number = total_chunks_.fetch_add(1);
    
    // Add to appropriate track buffer
    RecordingTrack current = current_track_.load();
    if (current == RecordingTrack::TRACK_A) {
        std::lock_guard<std::mutex> lock(track_a_mutex_);
        track_a_buffer_.push(std::move(chunk));
    } else {
        std::lock_guard<std::mutex> lock(track_b_mutex_);
        track_b_buffer_.push(std::move(chunk));
    }
    
    // Update silence state
    updateSilenceState();
    
    // Notify recording worker
    cv_.notify_one();
}

void DualChannelRecorder::onUserSpeaking(const std::string& user_id, bool speaking) {
    std::lock_guard<std::mutex> lock(user_state_mutex_);
    user_speaking_state_[user_id] = speaking;
    
    if (speaking) {
        last_audio_time_ = std::chrono::steady_clock::now();
        updateSilenceState();
    }
}

void DualChannelRecorder::recordingWorker() {
    while (!should_stop_.load()) {
        std::unique_lock<std::mutex> lock(state_mutex_);
        cv_.wait(lock, [this] { 
            return should_stop_.load() || 
                   (!track_a_buffer_.empty() || !track_b_buffer_.empty()); 
        });
        
        if (should_stop_.load()) break;
        
        // Process track A buffer
        {
            std::lock_guard<std::mutex> track_lock(track_a_mutex_);
            while (!track_a_buffer_.empty()) {
                writeAudioChunk(track_a_buffer_.front(), RecordingTrack::TRACK_A);
                track_a_buffer_.pop();
            }
        }
        
        // Process track B buffer
        {
            std::lock_guard<std::mutex> track_lock(track_b_mutex_);
            while (!track_b_buffer_.empty()) {
                writeAudioChunk(track_b_buffer_.front(), RecordingTrack::TRACK_B);
                track_b_buffer_.pop();
            }
        }
    }
}

void DualChannelRecorder::silenceMonitorWorker() {
    while (!should_stop_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        
        auto now = std::chrono::steady_clock::now();
        auto silence_duration = now - last_audio_time_;
        
        bool currently_silent = silence_duration >= silence_threshold_;
        bool was_silent = in_silence_.load();
        
        if (currently_silent && !was_silent && !isAnySpeaking()) {
            // Entering silence - switch tracks
            in_silence_.store(true);
            
            RecordingTrack current = current_track_.load();
            RecordingTrack new_track = (current == RecordingTrack::TRACK_A) ? 
                                      RecordingTrack::TRACK_B : RecordingTrack::TRACK_A;
            
            switchToTrack(new_track);
            
            // Trigger transcription of the completed track
            if (transcription_enabled_.load()) {
                triggerTranscription(current);
            }
            
            std::cout << "Silence detected, switched from " 
                     << (current == RecordingTrack::TRACK_A ? "Track A" : "Track B")
                     << " to " 
                     << (new_track == RecordingTrack::TRACK_A ? "Track A" : "Track B")
                     << std::endl;
        } else if (!currently_silent && was_silent) {
            // Exiting silence
            in_silence_.store(false);
        }
    }
}

void DualChannelRecorder::transcriptionWorker() {
    // This worker handles transcription coordination
    // The actual transcription is handled by TranscriptionService
    while (!should_stop_.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        // Transcription requests are triggered by silence detection
        // This thread could be used for periodic transcription status checks
    }
}

void DualChannelRecorder::switchToTrack(RecordingTrack new_track) {
    RecordingTrack old_track = current_track_.exchange(new_track);
    
    // Flush the old track buffer
    flushTrackBuffer(old_track);
    
    // Log the switch
    nlohmann::json switch_metadata = {
        {"event", "track_switch"},
        {"timestamp", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count()},
        {"from_track", old_track == RecordingTrack::TRACK_A ? "track_a" : "track_b"},
        {"to_track", new_track == RecordingTrack::TRACK_A ? "track_a" : "track_b"},
        {"reason", "silence_detected"}
    };
    writeMetadata(switch_metadata);
}

void DualChannelRecorder::flushTrackBuffer(RecordingTrack track) {
    if (track == RecordingTrack::TRACK_A) {
        std::lock_guard<std::mutex> lock(track_a_mutex_);
        while (!track_a_buffer_.empty()) {
            writeAudioChunk(track_a_buffer_.front(), RecordingTrack::TRACK_A);
            track_a_buffer_.pop();
        }
        if (track_a_file_) track_a_file_->flush();
    } else {
        std::lock_guard<std::mutex> lock(track_b_mutex_);
        while (!track_b_buffer_.empty()) {
            writeAudioChunk(track_b_buffer_.front(), RecordingTrack::TRACK_B);
            track_b_buffer_.pop();
        }
        if (track_b_file_) track_b_file_->flush();
    }
}

void DualChannelRecorder::writeAudioChunk(const AudioChunk& chunk, RecordingTrack track) {
    std::ofstream* file = (track == RecordingTrack::TRACK_A) ? track_a_file_.get() : track_b_file_.get();
    
    if (file && file->is_open()) {
        // Write chunk header (timestamp, user_id, sequence_number, data_size)
        uint64_t timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            chunk.timestamp.time_since_epoch()).count();
        uint32_t user_id_hash = std::hash<std::string>{}(chunk.user_id);
        uint32_t data_size = static_cast<uint32_t>(chunk.data.size());
        
        file->write(reinterpret_cast<const char*>(&timestamp), sizeof(timestamp));
        file->write(reinterpret_cast<const char*>(&user_id_hash), sizeof(user_id_hash));
        file->write(reinterpret_cast<const char*>(&chunk.sequence_number), sizeof(chunk.sequence_number));
        file->write(reinterpret_cast<const char*>(&data_size), sizeof(data_size));
        
        // Write audio data
        file->write(reinterpret_cast<const char*>(chunk.data.data()), chunk.data.size());
    }
}

void DualChannelRecorder::writeMetadata(const nlohmann::json& metadata) {
    if (metadata_file_ && metadata_file_->is_open()) {
        *metadata_file_ << metadata.dump() << std::endl;
        metadata_file_->flush();
    }
}

bool DualChannelRecorder::isAnySpeaking() const {
    std::lock_guard<std::mutex> lock(user_state_mutex_);
    return std::any_of(user_speaking_state_.begin(), user_speaking_state_.end(),
                      [](const auto& pair) { return pair.second; });
}

void DualChannelRecorder::updateSilenceState() {
    auto now = std::chrono::steady_clock::now();
    auto silence_duration = now - last_audio_time_;
    
    bool should_be_silent = silence_duration >= silence_threshold_ && !isAnySpeaking();
    in_silence_.store(should_be_silent);
}

void DualChannelRecorder::triggerTranscription(RecordingTrack completed_track) {
    if (!transcription_service_) {
        return;
    }
    
    std::string track_file = getTrackFilename(completed_track);
    std::string track_name = (completed_track == RecordingTrack::TRACK_A) ? "track_a" : "track_b";
    
    // Create transcription request
    TranscriptionRequest request;
    request.recording_id = recording_id_;
    request.audio_file_path = track_file;
    request.track_name = track_name;
    request.start_time = std::chrono::steady_clock::now();
    request.callback = [this, track_name](const nlohmann::json& result) {
        nlohmann::json transcription_metadata = {
            {"event", "transcription_complete"},
            {"timestamp", std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count()},
            {"track", track_name},
            {"result", result}
        };
        writeMetadata(transcription_metadata);
    };
    
    transcription_service_->transcribeAudio(request);
}

std::string DualChannelRecorder::getTrackFilename(RecordingTrack track) const {
    std::string track_suffix = (track == RecordingTrack::TRACK_A) ? "_track_a.raw" : "_track_b.raw";
    return output_path_ + "/" + recording_id_ + track_suffix;
}

std::string DualChannelRecorder::getMetadataFilename() const {
    return output_path_ + "/" + recording_id_ + "_metadata.jsonl";
}