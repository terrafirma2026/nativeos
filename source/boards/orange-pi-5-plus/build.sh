#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
exec bash boot/arm64/build.sh boards/orange-pi-5-plus cortex-a55 "${BUILD_DIR:-build}/opi5plus" native.img
