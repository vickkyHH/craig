#!/bin/bash

# Craig Audio Service Build Script
# This script builds the high-performance C++ audio service using DiscordCoreAPI

set -e

echo "🎙️ Building Craig Audio Service with DiscordCoreAPI..."

# Create build directory
mkdir -p build
cd build

# Configure with CMake
echo "📋 Configuring build with CMake..."
cmake .. \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_STANDARD=20 \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

# Build the project
echo "🔨 Building project..."
make -j$(nproc)

echo "✅ Build complete!"
echo ""
echo "📁 Binary location: build/craig-audio-service"
echo "⚙️  Configuration: config.json"
echo ""
echo "🚀 To run the service:"
echo "   cd build && ./craig-audio-service ../config.json"
echo ""
echo "📝 Make sure to:"
echo "   1. Update config.json with your Discord bot token"
echo "   2. Download a Whisper model to models/ directory"
echo "   3. Ensure the Node.js bot is configured to connect to this service"