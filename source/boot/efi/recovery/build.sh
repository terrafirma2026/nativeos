#!/bin/bash
set -eu
cd "$(dirname "$0")"
exec bash ../build.sh rescue -O2
