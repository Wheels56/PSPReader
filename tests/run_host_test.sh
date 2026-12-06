#!/bin/bash
# Runs the host-side tests (no PSP SDK required). Works in WSL/Linux/macOS.
cd "$(dirname "$0")/.." && make host-test "$@"
