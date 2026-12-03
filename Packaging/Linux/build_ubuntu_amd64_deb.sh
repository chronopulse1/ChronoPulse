#!/usr/bin/env bash
# Create the Ubuntu amd64 package used by both Intel and AMD x86-64 systems.
set -euo pipefail
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
exec "${SCRIPT_DIR}/build_linux_deb.sh" --target ubuntu-amd64 "$@"
