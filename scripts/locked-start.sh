#!/usr/bin/env sh
# Crash-resilient lockscreen supervisor for Hyprland --locked-cmd.
# Keeps a runtime sentinel while locked so unexpected qs exits restart locked
# and fall back to native hyprlock on repeated crashes.

DIR="$(cd "$(dirname "$0")/.." && pwd)"
RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
SENTINEL="$RUNTIME_DIR/dynamic-notch-lock-active"

mkdir -p "$RUNTIME_DIR"
: > "$SENTINEL"

crash_count=0
last_crash=0

while true; do
    DYNAMIC_NOTCH_LOCK_ON_START=1 "$DIR/scripts/run.sh" "$@"
    rc=$?

    # Normal exit after user unlocked (sentinel removed by Lock.finishUnlock)
    if [ ! -f "$SENTINEL" ]; then
        exit "$rc"
    fi

    now="$(date +%s)"
    if [ $((now - last_crash)) -le 15 ]; then
        crash_count=$((crash_count + 1))
    else
        crash_count=1
    fi
    last_crash="$now"

    if [ "$crash_count" -ge 2 ]; then
        # Native C++ fallback while compositor remains locked
        if command -v hyprlock >/dev/null 2>&1; then
            /usr/bin/hyprlock --immediate --immediate-render
            hl_rc=$?
            if [ "$hl_rc" -eq 0 ]; then
                rm -f "$SENTINEL"
                exec "$DIR/scripts/run.sh" "$@"
            fi
        fi
    fi

    sleep 0.2
done
