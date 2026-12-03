#!/usr/bin/env bash
set -euo pipefail

AUTOSTART_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/autostart"
DESKTOP_FILE="$AUTOSTART_DIR/chronopulse.desktop"
CHRONOPULSE_EXEC="/usr/bin/chronopulse"

usage() {
    cat <<'EOF'
Usage:
  chronopulse-autostart.sh enable
  chronopulse-autostart.sh disable
  chronopulse-autostart.sh status
  chronopulse-autostart.sh toggle

This controls whether ChronoPulse starts automatically when the current
user logs in to the Raspberry Pi desktop.
EOF
}

enable_autostart() {
    if [[ ! -x "$CHRONOPULSE_EXEC" ]]; then
        echo "Error: ChronoPulse launcher was not found at:"
        echo "  $CHRONOPULSE_EXEC"
        echo "Install ChronoPulse first, or update CHRONOPULSE_EXEC in this script."
        exit 1
    fi

    mkdir -p "$AUTOSTART_DIR"

    cat > "$DESKTOP_FILE" <<EOF
[Desktop Entry]
Type=Application
Name=ChronoPulse
Comment=Start ChronoPulse automatically after desktop login
Exec=$CHRONOPULSE_EXEC
Icon=chronopulse
Terminal=false
X-GNOME-Autostart-enabled=true
Hidden=false
NoDisplay=false
StartupNotify=true
EOF

    chmod 644 "$DESKTOP_FILE"

    echo "ChronoPulse autostart enabled."
    echo "It will launch the next time this user logs in to the desktop."
}

disable_autostart() {
    if [[ -e "$DESKTOP_FILE" ]]; then
        rm -f "$DESKTOP_FILE"
        echo "ChronoPulse autostart disabled."
    else
        echo "ChronoPulse autostart is already disabled."
    fi
}

show_status() {
    if [[ -f "$DESKTOP_FILE" ]]; then
        echo "ChronoPulse autostart is ENABLED."
        echo "Desktop file: $DESKTOP_FILE"
    else
        echo "ChronoPulse autostart is DISABLED."
    fi
}

case "${1:-}" in
    enable)
        enable_autostart
        ;;
    disable)
        disable_autostart
        ;;
    status)
        show_status
        ;;
    toggle)
        if [[ -f "$DESKTOP_FILE" ]]; then
            disable_autostart
        else
            enable_autostart
        fi
        ;;
    *)
        usage
        exit 1
        ;;
esac
