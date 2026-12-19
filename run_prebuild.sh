#!/usr/bin/env bash
set -e
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
if ! command -v 7z >/dev/null; then
    export PATH="$PATH:/c/Program Files/7-Zip"
fi
exec bash CI/before_script.msvc.sh -k -p Win64 -v 2022 -V
