#!/bin/bash
set -eu
cd "$(dirname "$0")"
dir=$(realpath -m "${BUILD_DIR:-build}")
mkdir -p "$dir"
(cd ../../native && bash version.sh "$dir")
exec bash ../build.sh menu -O3
