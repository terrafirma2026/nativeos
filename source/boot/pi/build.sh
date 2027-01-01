#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
exec bash boot/arm64/build.sh boot/pi cortex-a72 "${BUILD_DIR:-build}/pi" kernel8.img
