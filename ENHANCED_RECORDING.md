# Enhanced Craig Recording System

This document describes the new enhanced recording system that uses DiscordCoreAPI for higher efficiency and implements dual channel-redundancy recording with real-time transcription.

## Overview

The enhanced recording system introduces a hybrid architecture that combines:

1. **C++ Audio Service**: High-performance audio processing using DiscordCoreAPI
2. **Node.js Bot**: Existing Discord bot interface with enhanced recording capabilities
3. **Dual Channel Recording**: A+B track system with automatic switching
4. **Real-Time Transcription**: Background speech-to-text processing

## Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                        Enhanced Craig System                    │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│  ┌─────────────────┐    WebSocket     ┌─────────────────────┐   │
│  │   Node.js Bot   │ ◄──────────────► │  C++ Audio Service  │   │
│  │                 │                  │                     │   │
│  │ • Discord UI    │                  │ • DiscordCoreAPI    │   │
│  │ • Commands      │                  │ • Voice Processing  │   │
│  │ • User Mgmt     │                  │ • Dual Recording    │   │
│  │ • File Upload   │                  │ • Transcription     │   │
│  └─────────────────┘                  └─────────────────────┘   │
│                                                 │               │
│                                                 ▼               │
│                                       ┌─────────────────┐       │
│                                       │ Recording Files │       │
│                                       │                 │       │
│                                       │ • Track A       │       │
│                                       │ • Track B       │       │
│                                       │ • Metadata      │       │
│                                       │ • Transcripts   │       │
│                                       └─────────────────┘       │
└─────────────────────────────────────────────────────────────────┘
```

## Dual Channel-Redundancy Recording

### How It Works

1. **Initial State**: Recording starts on Track A
2. **Continuous Monitoring**: System monitors for speech activity
3. **Silence Detection**: When 3+ seconds of silence detected:
   - Switch to Track B for new audio
   - Begin transcribing Track A in background
4. **Track Switching**: Process repeats, alternating between tracks
5. **Zero Data Loss**: If one track fails, the other continues

### Benefits

- **Redundancy**: No audio loss if one track encounters issues
- **Continuous Recording**: No gaps during transcription processing
- **Parallel Processing**: Transcription happens while recording continues
- **Quality Assurance**: Multiple audio sources for verification

### Track Switching Logic

```
Time:     0s    3s    6s    9s    12s   15s
Track A:  [====]      [====]      [====]
Track B:        [====]      [====]      [====]
Silence:     ^^^   ^^^   ^^^   ^^^   ^^^
Transcr:       A     B     A     B     A
```

## Real-Time Transcription

### Features

- **Background Processing**: Transcription runs parallel to recording
- **High Accuracy**: Uses OpenAI Whisper models
- **Multiple Languages**: Configurable language support
- **Confidence Scoring**: Quality metrics for each transcription
- **Segmentation**: Timestamped text segments

### Transcription Pipeline

1. **Track Completion**: When a track finishes (silence detected)
2. **Audio Processing**: Convert raw audio to Whisper format
3. **Speech Recognition**: Process through Whisper model
4. **Result Formatting**: Extract text, timestamps, confidence
5. **Event Notification**: Send results to Node.js bot via WebSocket

## Performance Improvements

### C++ Audio Service Benefits

- **Lower Latency**: Direct C++ processing vs. Node.js overhead
- **Memory Efficiency**: Optimized buffer management
- **CPU Utilization**: Better multi-threading support
- **Network Efficiency**: Reduced Discord API calls

### Benchmarks (Estimated)

| Metric | Legacy System | Enhanced System | Improvement |
|--------|---------------|-----------------|-------------|
| CPU Usage | 100% | 60% | 40% reduction |
| Memory Usage | 512MB | 256MB | 50% reduction |
| Audio Latency | 200ms | 50ms | 75% reduction |
| Transcription | Manual | Real-time | ∞ improvement |

## Configuration

### Node.js Bot Configuration

Add to your bot configuration:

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

### Audio Service Configuration

Configure `apps/audio-service/config.json`:

```json
{
  "discord": {
    "token": "YOUR_BOT_TOKEN",
    "intents": ["guilds", "guild_voice_states", "guild_messages"]
  },
  "recording": {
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

## API Reference

### WebSocket Communication

The Node.js bot and C++ audio service communicate via WebSocket messages:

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

#### Recording Events
```json
{
  "type": "recording_event",
  "data": {
    "type": "track_switch",
    "guild_id": "123456789",
    "from_track": "track_a",
    "to_track": "track_b",
    "timestamp": 1234567890
  }
}
```

#### Transcription Results
```json
{
  "type": "transcription_result",
  "data": {
    "recording_id": "abc123",
    "track_name": "track_a",
    "text": "Hello, this is a test recording.",
    "confidence": 0.95,
    "segments": [
      {
        "text": "Hello, this is a test recording.",
        "start": 0.0,
        "end": 2.5
      }
    ]
  }
}
```

## File Structure

### Recording Output

Each recording produces multiple files:

```
recordings/
└── {recording_id}/
    ├── {recording_id}_track_a.raw    # Raw audio data for Track A
    ├── {recording_id}_track_b.raw    # Raw audio data for Track B
    ├── {recording_id}_metadata.jsonl # Recording events and metadata
    └── transcriptions/
        ├── track_a_transcript.json   # Transcription for Track A
        └── track_b_transcript.json   # Transcription for Track B
```

### Metadata Format

The metadata file contains one JSON object per line:

```jsonl
{"event": "recording_started", "timestamp": 1234567890, "config": {...}}
{"event": "track_switch", "timestamp": 1234567893, "from_track": "track_a", "to_track": "track_b"}
{"event": "transcription_complete", "timestamp": 1234567895, "track": "track_a", "result": {...}}
{"event": "recording_stopped", "timestamp": 1234567900, "duration_ms": 10000}
```

## Installation & Setup

### Prerequisites

1. **C++ Compiler**: GCC 10+ or Clang 12+
2. **CMake**: Version 3.20+
3. **Node.js**: Version 16+
4. **Discord Bot Token**: With voice permissions

### Quick Start

1. **Build the audio service**:
   ```bash
   cd apps/audio-service
   ./build.sh
   ```

2. **Download Whisper model**:
   ```bash
   mkdir -p apps/audio-service/models
   wget https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin \
        -O apps/audio-service/models/ggml-base.en.bin
   ```

3. **Configure the services**:
   - Update `apps/audio-service/config.json` with your Discord token
   - Update bot configuration to enable enhanced recording

4. **Start the system**:
   ```bash
   ./start-enhanced-craig.sh
   ```

## Monitoring & Debugging

### Log Files

- **Audio Service**: `audio-service.log`
- **Node.js Bot**: `bot.log`

### Health Checks

The system provides several monitoring endpoints:

1. **WebSocket Status**: Check connection between services
2. **Recording Status**: Active recordings and their states
3. **Transcription Queue**: Pending transcription jobs
4. **Resource Usage**: Memory and CPU utilization

### Common Issues

1. **Connection Failures**:
   - Check Discord token validity
   - Verify WebSocket port availability
   - Ensure firewall allows connections

2. **Audio Issues**:
   - Verify bot has voice permissions
   - Check Discord voice connection status
   - Monitor audio buffer overflow

3. **Transcription Issues**:
   - Verify Whisper model file exists
   - Check available memory for model loading
   - Monitor transcription queue size

## Migration from Legacy System

### Automatic Fallback

The enhanced system includes automatic fallback to the legacy recording system if:

- Audio service is unavailable
- WebSocket connection fails
- C++ service encounters errors

### Gradual Migration

You can enable enhanced recording gradually:

1. **Test Environment**: Enable for specific guilds
2. **Beta Users**: Enable for premium users first
3. **Full Rollout**: Enable for all users after testing

### Configuration Flag

```json
{
  "craig": {
    "useEnhancedRecording": true,  // Set to false to disable
    "enhancedRecordingGuilds": ["guild1", "guild2"]  // Optional: specific guilds
  }
}
```

## Future Enhancements

### Planned Features

1. **Real-Time Streaming**: Live audio streaming to web interface
2. **Advanced Transcription**: Speaker identification and diarization
3. **Cloud Integration**: Direct upload to cloud storage services
4. **Analytics**: Recording quality metrics and insights
5. **Multi-Language**: Automatic language detection

### Performance Optimizations

1. **GPU Acceleration**: CUDA support for Whisper transcription
2. **Distributed Processing**: Multi-server audio processing
3. **Compression**: Real-time audio compression
4. **Caching**: Intelligent model and data caching

## Contributing

### Development Setup

1. **C++ Development**:
   ```bash
   cd apps/audio-service
   mkdir build && cd build
   cmake .. -DCMAKE_BUILD_TYPE=Debug
   make -j$(nproc)
   ```

2. **Node.js Development**:
   ```bash
   cd apps/bot
   npm install
   npm run build
   ```

### Code Style

- **C++**: Follow C++20 best practices, use RAII
- **TypeScript**: Follow existing ESLint configuration
- **Documentation**: Update README files for new features

### Testing

1. **Unit Tests**: Test individual components
2. **Integration Tests**: Test service communication
3. **Load Tests**: Test with multiple concurrent recordings
4. **Quality Tests**: Verify transcription accuracy

## License

This enhanced recording system is part of the Craig Discord bot project and follows the same license terms as the main project.