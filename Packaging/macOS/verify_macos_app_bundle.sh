#!/usr/bin/env bash
set -euo pipefail

usage()
{
    cat <<'USAGE'
Verify a deployed and signed ChronoPulse.app bundle.

Usage:
  verify_macos_app_bundle.sh APP_PATH EXPECTED_VERSION EXPECTED_BUNDLE_ID
USAGE
}

fail()
{
    echo "ERROR: macOS bundle verification failed: $*" >&2
    exit 1
}

[[ $# -eq 3 ]] || { usage >&2; exit 2; }
[[ "$(uname -s)" == "Darwin" ]] || fail "this verifier must run on macOS."

APP="$1"
EXPECTED_VERSION="$2"
EXPECTED_BUNDLE_ID="$3"
PLIST="$APP/Contents/Info.plist"
EXECUTABLE="$APP/Contents/MacOS/ChronoPulse"
PLIST_BUDDY="/usr/libexec/PlistBuddy"

[[ -d "$APP" ]] || fail "application bundle was not found: $APP"
[[ -f "$PLIST" ]] || fail "Info.plist was not found: $PLIST"
[[ -x "$EXECUTABLE" ]] || fail "main executable was not found or is not executable: $EXECUTABLE"
[[ -x "$PLIST_BUDDY" ]] || fail "PlistBuddy was not found."

plutil -lint "$PLIST" >/dev/null

plist_value()
{
    "$PLIST_BUDDY" -c "Print :$1" "$PLIST" 2>/dev/null || true
}

require_plist_value()
{
    local key="$1" expected="$2" actual
    actual="$(plist_value "$key")"
    [[ -n "$actual" ]] || fail "Info.plist key $key is missing or empty."
    [[ "$actual" == "$expected" ]] || fail \
        "Info.plist key $key is '$actual'; expected '$expected'."
}

require_plist_value CFBundleExecutable ChronoPulse
require_plist_value CFBundleIdentifier "$EXPECTED_BUNDLE_ID"
require_plist_value CFBundleName ChronoPulse
require_plist_value CFBundleDisplayName ChronoPulse
require_plist_value CFBundlePackageType APPL
require_plist_value CFBundleShortVersionString "$EXPECTED_VERSION"
require_plist_value CFBundleVersion "$EXPECTED_VERSION"

MICROPHONE_TEXT="$(plist_value NSMicrophoneUsageDescription)"
[[ -n "$MICROPHONE_TEXT" ]] || fail \
    "NSMicrophoneUsageDescription is missing from Info.plist."

ICON_NAME="$(plist_value CFBundleIconFile)"
[[ -n "$ICON_NAME" ]] || fail "CFBundleIconFile is missing from Info.plist."
[[ -f "$APP/Contents/Resources/$ICON_NAME" ]] || fail \
    "the bundle icon declared by CFBundleIconFile was not deployed: $ICON_NAME"

QT_NETWORK_FRAMEWORK="$APP/Contents/Frameworks/QtNetwork.framework"
[[ -d "$QT_NETWORK_FRAMEWORK" ]] || fail \
    "QtNetwork.framework is missing. Internet SNTP calibration will not run."
find "$QT_NETWORK_FRAMEWORK" -type f -name QtNetwork -perm -111 -print -quit \
    | grep -q . || fail "the QtNetwork framework binary is missing or not executable."
otool -L "$EXECUTABLE" | grep -q 'QtNetwork.framework' || fail \
    "ChronoPulse is not linked to QtNetwork.framework."

codesign --verify --deep --strict --verbose=2 "$APP"

ENTITLEMENTS_FILE="$(mktemp -t chronopulse-entitlements)"
trap 'rm -f "$ENTITLEMENTS_FILE"' EXIT
if ! codesign -d --entitlements :- "$EXECUTABLE" \
        >"$ENTITLEMENTS_FILE" 2>/dev/null; then
    fail "unable to read entitlements from the signed ChronoPulse executable."
fi
plutil -lint "$ENTITLEMENTS_FILE" >/dev/null

AUDIO_INPUT="$($PLIST_BUDDY -c \
    'Print :com.apple.security.device.audio-input' \
    "$ENTITLEMENTS_FILE" 2>/dev/null || true)"
[[ "$AUDIO_INPUT" == "true" ]] || fail \
    "com.apple.security.device.audio-input is not enabled on the executable."

APP_SANDBOX="$($PLIST_BUDDY -c \
    'Print :com.apple.security.app-sandbox' \
    "$ENTITLEMENTS_FILE" 2>/dev/null || true)"
[[ "$APP_SANDBOX" != "true" ]] || fail \
    "App Sandbox is unexpectedly enabled. The current installer is a non-sandboxed direct distribution."

echo "macOS bundle verification passed:"
echo "  Bundle ID:     $EXPECTED_BUNDLE_ID"
echo "  Version:       $EXPECTED_VERSION"
echo "  QtNetwork:     deployed and linked"
echo "  Audio input:   entitled"
echo "  App Sandbox:   disabled"
