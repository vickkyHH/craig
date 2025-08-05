# Craig Audio Service

High-performance Discord voice recording service using DiscordCoreAPI with dual channel-redundancy recording and real-time transcription.

## Features

### 🎙️ Dual Channel-Redundancy Recording
- **Track A + B System**: Simultaneous recording on two tracks for zero data loss
- **3-Second Pause Detection**: Automatically switches tracks when silence is detected
- **Seamless Transitions**: No audio gaps during track switching
- **Redundancy Guarantee**: If one track fails, the other continues recording

### 📝 Real-Time Transcription
- **Whisper Integration**: Uses OpenAI Whisper for high-quality speech-to-text
- **Background Processing**: Transcribes completed tracks while recording continues
- **Multiple Languages**: Configurable language support
- **Confidence Scoring**: Quality metrics for transcription accuracy

### ⚡ High Performance
- **DiscordCoreAPI**: C++ library for maximum efficiency and low latency
- **Asynchronous Processing**: Non-blocking audio handling and transcription
- **Memory Efficient**: Optimized buffer management and cleanup
- **Scalable**: Supports multiple concurrent recordings

### 🔗 Node.js Integration
- **WebSocket Communication**: Real-time events and control messages
- **Seamless Fallback**: Automatic fallback to legacy recording if service unavailable
- **Status Monitoring**: Real-time recording status and health checks

## Architecture

```
┌─────────────────┐    WebSocket    ┌──────────────────────┐
│   Node.js Bot   │ ◄──────────────► │   C++ Audio Service  │
│   (Discord UI)  │                  │   (DiscordCoreAPI)   │
└─────────────────┘                  └──────────────────────┘
                                               │
                                               ▼
                                     ┌─────────────────┐
                                     │ Dual Recording  │
                                     │   Track A + B   │
                                     └─────────────────┘
                                               │
                                               ▼
                                     ┌─────────────────┐
                                     │  Transcription  │
                                     │   (Whisper)     │
                                     └─────────────────┘
```

## Installation

### Prerequisites

- **C++20 Compiler**: GCC 10+ or Clang 12+
- **CMake**: Version 3.20 or higher
- **Git**: For fetching dependencies
- **OpenSSL**: For Discord API connections
- **ALSA/PulseAudio**: For audio processing (Linux)

### Build Instructions

1. **Clone and navigate to the audio service directory**:
   ```bash
   cd apps/audio-service
   ```

2. **Run the build script**:
   ```bash
   ./build.sh
   ```

3. **Download a Whisper model** (required for transcription):
   ```bash
   mkdir -p models
   wget https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin -O models/ggml-base.en.bin
   ```

### Manual Build

If you prefer to build manually:

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```

## Configuration

Edit `config.json` to configure the service:

```json
{
  "discord": {
    "token": "YOUR_DISCORD_BOT_TOKEN",
    "intents": ["guilds", "guild_voice_states", "guild_messages"]
  },
  "websocket": {
    "port": 8080,
    "host": "0.0.0.0"
  },
  "recording": {
    "output_path": "./recordings",
    "silence_threshold_ms": 3000,
    "transcription_enabled": true
  },
  "transcription": {
    "model_path": "models/ggml-base.en.bin",
    "language": "en",
    "thread_count": 4
  }
}
```

### Key Configuration Options

- **`silence_threshold_ms`**: Time in milliseconds before switching tracks (default: 3000)
- **`transcription_enabled`**: Enable/disable real-time transcription
- **`thread_count`**: Number of threads for transcription processing
- **`output_path`**: Directory for storing recordings

## Usage

### Starting the Service

```bash
cd build
./craig-audio-service ../config.json
```

### Node.js Bot Configuration

Update your Node.js bot configuration to enable enhanced recording:

```json
{
  "craig": {
    "useEnhancedRecording": true,
    "audioService": {
      "host": "localhost",
      "port": 8080
    }
  }
}
```

### Recording Process

1. **Start Recording**: Node.js bot sends start command via WebSocket
2. **Dual Track Recording**: Service begins recording on Track A
3. **Silence Detection**: After 3 seconds of silence, switches to Track B
4. **Transcription**: Begins transcribing Track A while Track B records
5. **Track Switching**: Continues alternating between tracks as needed
6. **Stop Recording**: Node.js bot sends stop command, finalizes both tracks

## API Reference

### WebSocket Messages

#### Start Recording
```json
{
  "type": "start_recording",
  "guild_id": "123456789",
  "channel_id": "987654321",
  "user_id": "555666777",
  "config": {
    "silence_threshold_ms": 3000,
    "transcription_enabled": true
  }
}
```

#### Stop Recording
```json
{
  "type": "stop_recording",
  "guild_id": "123456789"
}
```

#### Events from Service
```json
{
  "type": "recording_event",
  "data": {
    "type": "track_switch",
    "guild_id": "123456789",
    "from_track": "track_a",
    "to_track": "track_b"
  }
}
```

```json
{
  "type": "transcription_result",
  "data": {
    "recording_id": "abc123",
    "track_name": "track_a",
    "text": "Hello, this is a test recording.",
    "confidence": 0.95,
    "segments": [...]
  }
}
```

## File Output

### Recording Files
- **`{recording_id}_track_a.raw`**: Raw audio data for Track A
- **`{recording_id}_track_b.raw`**: Raw audio data for Track B
- **`{recording_id}_metadata.jsonl`**: Recording metadata and events

### Metadata Format
Each line in the metadata file is a JSON object:
```json
{"event": "track_switch", "timestamp": 1234567890, "from_track": "track_a", "to_track": "track_b"}
{"event": "transcription_complete", "track": "track_a", "result": {...}}
```

## Performance Tuning

### Memory Usage
- Adjust `audio_buffer_size` for memory vs. latency trade-off
- Set `memory_limit_mb` to prevent excessive memory usage
- Configure `cleanup_old_recordings` for automatic cleanup

### CPU Usage
- Increase `thread_count` for faster transcription (uses more CPU)
- Adjust `worker_count` for concurrent transcription jobs
- Use appropriate Whisper model size (base, small, medium, large)

### Network
- Configure WebSocket `host` and `port` for your network setup
- Ensure firewall allows connections on the configured port

## Troubleshooting

### Common Issues

1. **Build Failures**
   - Ensure C++20 compiler is available
   - Check CMake version (3.20+ required)
   - Verify all dependencies are installed

2. **Connection Issues**
   - Check Discord token is valid and has necessary permissions
   - Verify WebSocket port is not in use
   - Ensure Node.js bot can reach the audio service

3. **Audio Issues**
   - Verify Discord bot has voice permissions in the channel
   - Check audio device permissions (Linux)
   - Ensure DiscordCoreAPI can access voice data

4. **Transcription Issues**
   - Verify Whisper model file exists and is readable
   - Check available memory for model loading
   - Ensure sufficient CPU resources for transcription

### Logging

The service provides detailed logging. Check the console output or log file for:
- Connection status
- Recording events
- Transcription progress
- Error messages

### Debug Mode

For development, build in debug mode:
```bash
cmake .. -DCMAKE_BUILD_TYPE=Debug
make -j$(nproc)
```

## Contributing

When contributing to the audio service:

1. Follow C++20 best practices
2. Add appropriate error handling
3. Update documentation for new features
4. Test with various Discord server configurations
5. Ensure thread safety for concurrent operations

## License

This audio service is part of the Craig Discord bot project and follows the same license terms.