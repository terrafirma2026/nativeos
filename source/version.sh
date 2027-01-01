#!/bin/bash
set -eu
v=$(<VERSION)
[[ $v =~ ^[0-9]+\.[0-9]+$ ]]
printf '#define NATIVE_VERSION "%s"\n#define NATIVE_VERSION_W L"%s"\n' "$v" "$v" > "$1/version.h"
