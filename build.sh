#!/bin/bash
# Build helper: run from WSL (or any Linux with PSPDEV installed).
#   wsl -d Ubuntu -- bash build.sh [make args]
set -e
export PSPDEV=${PSPDEV:-/usr/local/pspdev}
export PATH="$PSPDEV/bin:$PATH"
cd "$(dirname "$0")"
make -j8 "$@"
