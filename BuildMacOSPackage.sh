#!/usr/bin/env bash
set -euo pipefail

chmod +x "$(dirname "$0")/Packaging/macOS/build_macos_ifw_installer.sh"
exec "$(dirname "$0")/Packaging/macOS/build_macos_ifw_installer.sh" "$@"
