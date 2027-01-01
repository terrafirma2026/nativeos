#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
exec bash boot/arm64/build.sh boards/raspberry-pi-4 cortex-a72 "${BUILD_DIR:-build}/pi" kernel8.img
