#!/bin/bash

# Enhanced Craig Startup Script
# Starts both the C++ audio service and Node.js bot

set -e

echo "🎙️ Starting Enhanced Craig with DiscordCoreAPI..."

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

# Function to print colored output
print_status() {
    echo -e "${BLUE}[$(date '+%Y-%m-%d %H:%M:%S')]${NC} $1"
}

print_success() {
    echo -e "${GREEN}[$(date '+%Y-%m-%d %H:%M:%S')]${NC} ✅ $1"
}

print_warning() {
    echo -e "${YELLOW}[$(date '+%Y-%m-%d %H:%M:%S')]${NC} ⚠️  $1"
}

print_error() {
    echo -e "${RED}[$(date '+%Y-%m-%d %H:%M:%S')]${NC} ❌ $1"
}

# Check if audio service is built
if [ ! -f "apps/audio-service/build/craig-audio-service" ]; then
    print_warning "Audio service not built. Building now..."
    cd apps/audio-service
    ./build.sh
    cd ../..
    print_success "Audio service built successfully"
fi

# Check if Whisper model exists
if [ ! -f "apps/audio-service/models/ggml-base.en.bin" ]; then
    print_warning "Whisper model not found. Downloading..."
    mkdir -p apps/audio-service/models
    wget -q --show-progress https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin \
         -O apps/audio-service/models/ggml-base.en.bin
    print_success "Whisper model downloaded"
fi

# Check if configuration exists
if [ ! -f "apps/audio-service/config.json" ]; then
    print_error "Audio service configuration not found!"
    print_error "Please copy and configure apps/audio-service/config.json"
    exit 1
fi

# Check if Discord token is configured
if grep -q "YOUR_DISCORD_BOT_TOKEN_HERE" apps/audio-service/config.json; then
    print_error "Discord token not configured in audio service config!"
    print_error "Please update apps/audio-service/config.json with your bot token"
    exit 1
fi

# Function to cleanup on exit
cleanup() {
    print_status "Shutting down services..."
    if [ ! -z "$AUDIO_SERVICE_PID" ]; then
        kill $AUDIO_SERVICE_PID 2>/dev/null || true
        print_status "Audio service stopped"
    fi
    if [ ! -z "$BOT_PID" ]; then
        kill $BOT_PID 2>/dev/null || true
        print_status "Bot stopped"
    fi
    print_success "Shutdown complete"
}

# Set up signal handlers
trap cleanup EXIT INT TERM

# Start audio service
print_status "Starting C++ audio service..."
cd apps/audio-service/build
./craig-audio-service ../config.json > ../../../audio-service.log 2>&1 &
AUDIO_SERVICE_PID=$!
cd ../../..

# Wait a moment for audio service to start
sleep 3

# Check if audio service is running
if ! kill -0 $AUDIO_SERVICE_PID 2>/dev/null; then
    print_error "Audio service failed to start!"
    print_error "Check audio-service.log for details"
    exit 1
fi

print_success "Audio service started (PID: $AUDIO_SERVICE_PID)"

# Check if Node.js bot is built
if [ ! -d "apps/bot/dist" ]; then
    print_warning "Bot not built. Building now..."
    cd apps/bot
    npm run build
    cd ../..
    print_success "Bot built successfully"
fi

# Start Node.js bot
print_status "Starting Node.js bot..."
cd apps/bot
npm start > ../../bot.log 2>&1 &
BOT_PID=$!
cd ../..

# Wait a moment for bot to start
sleep 3

# Check if bot is running
if ! kill -0 $BOT_PID 2>/dev/null; then
    print_error "Bot failed to start!"
    print_error "Check bot.log for details"
    exit 1
fi

print_success "Bot started (PID: $BOT_PID)"

print_success "Enhanced Craig is now running!"
echo ""
print_status "📊 Service Status:"
print_status "   Audio Service: PID $AUDIO_SERVICE_PID (C++ with DiscordCoreAPI)"
print_status "   Bot Service:   PID $BOT_PID (Node.js with enhanced recording)"
echo ""
print_status "📁 Log Files:"
print_status "   Audio Service: audio-service.log"
print_status "   Bot:          bot.log"
echo ""
print_status "🔧 Features Enabled:"
print_status "   ✅ Dual Channel-Redundancy Recording (Track A + B)"
print_status "   ✅ 3-Second Pause Detection & Track Switching"
print_status "   ✅ Real-Time Transcription with Whisper"
print_status "   ✅ High-Performance C++ Audio Processing"
print_status "   ✅ WebSocket Communication Between Services"
echo ""
print_status "Press Ctrl+C to stop all services..."

# Wait for services to run
wait