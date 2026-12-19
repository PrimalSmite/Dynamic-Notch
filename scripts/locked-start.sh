#!/usr/bin/env sh
# Crash-resilient hyprlock supervisor for Hyprland --locked-cmd.
# Ensures the session stays locked until hyprlock exits cleanly (code 0).

RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
rm -f "$RUNTIME_DIR/dynamic-notch-lock-active" 2>/dev/null || true

while true; do
    /usr/bin/hyprlock --immediate-render --grace 0
    rc=$?
    if [ "$rc" -eq 0 ]; then
        exit 0
    fi
    sleep 0.2
done
