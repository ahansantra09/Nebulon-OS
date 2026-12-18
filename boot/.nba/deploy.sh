#!/bin/bash
# deploy.sh - Build splash NBA from Boot_Screen assets
# Phase 2.0 - NBA v2 format with dirty rectangles and RLE

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

echo "Building NBA v2 encoder..."
make -C . mknba 2>/dev/null || make rebuild

echo ""
echo "Generating splash NBA..."
./build/bin/mknba Boot_Screen splash.nba \
    --keyframe-interval 60 \
    --tile-size 32 \
    --verify

echo ""
echo "Done. splash.nba ready for embedding."
echo ""
ls -la splash.nba
