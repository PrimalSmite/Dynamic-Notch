#!/usr/bin/env sh
# Lightweight helpers for hyprlock Liquid Glass lockscreen.
set -u

case "${1:-}" in
    network)
        # Matches services/Lock.qml network icon logic (Material Symbols Rounded ligature)
        W=0
        E=0
        for p in /sys/class/net/*; do
            [ -r "$p/operstate" ] || continue
            [ "$(cat "$p/operstate" 2>/dev/null)" = "up" ] || continue
            n=$(basename "$p")
            case "$n" in
                wl*) W=1 ;;
                en*|eth*) E=1 ;;
            esac
        done
        if [ "$W" = "1" ]; then
            printf 'wifi\n'
        elif [ "$E" = "1" ]; then
            printf 'lan\n'
        else
            printf 'wifi_off\n'
        fi
        ;;

    caps)
        # Prints a gold Caps Lock indicator only when Caps Lock is active
        on=0
        for f in /sys/class/leds/*capslock*/brightness; do
            [ -r "$f" ] || continue
            if [ "$(cat "$f" 2>/dev/null)" = "1" ]; then
                on=1
                break
            fi
        done
        if [ "$on" = "1" ]; then
            printf '<span foreground="#ffd60a" font_desc="Material Symbols Rounded 11">keyboard_capslock</span> <span foreground="#ffd60a" font_desc="SF Pro Display Bold 9">CAPS</span>\n'
        fi
        ;;

    avatar)
        # Matches services/Lock.qml avatar lookup
        for f in "$HOME/.face" "$HOME/.face.icon" "/var/lib/AccountsService/icons/$USER"; do
            if [ -r "$f" ] && [ -s "$f" ]; then
                printf '%s\n' "$f"
                exit 0
            fi
        done
        ;;

    initial)
        # First uppercase letter of username (shown inside frosted avatar circle when no ~/.face)
        for f in "$HOME/.face" "$HOME/.face.icon" "/var/lib/AccountsService/icons/$USER"; do
            if [ -r "$f" ] && [ -s "$f" ]; then
                exit 0
            fi
        done
        printf '%s' "${USER:-U}" | cut -c1 | tr '[:lower:]' '[:upper:]'
        printf '\n'
        ;;

    wallpaper)
        for w in "${XDG_CACHE_HOME:-$HOME/.cache}/dynamic-notch/wallpaper" "$HOME/.cache/dynamic-notch-wallpaper"; do
            if [ -r "$w" ]; then
                P=$(cat "$w" 2>/dev/null)
                if [ -n "$P" ] && [ -r "$P" ]; then
                    printf '%s\n' "$P"
                    exit 0
                fi
            fi
        done
        if [ -r "${XDG_CACHE_HOME:-$HOME/.cache}/dynamic-notch/current-wallpaper" ]; then
            readlink -f "${XDG_CACHE_HOME:-$HOME/.cache}/dynamic-notch/current-wallpaper"
            exit 0
        fi
        ;;

    switch-layout)
        # Switch keyboard layout on the main keyboard (falls back to all)
        if command -v hyprctl >/dev/null 2>&1; then
            MAIN=$(hyprctl devices -j 2>/dev/null | python3 -c "
import sys, json
try:
    d = json.load(sys.stdin)
    for k in d.get('keyboards', []):
        if k.get('main'):
            print(k['name'])
            break
except Exception:
    pass
" 2>/dev/null)
            if [ -n "$MAIN" ]; then
                hyprctl switchxkblayout "$MAIN" next >/dev/null 2>&1 || true
            else
                hyprctl switchxkblayout all next >/dev/null 2>&1 || true
            fi
        fi
        ;;

    media-card)
        # Fast-path check before spawning Python when no player is active
        if ! command -v playerctl >/dev/null 2>&1; then
            exit 0
        fi
        STATUS=$(playerctl status 2>/dev/null || true)
        if [ "$STATUS" != "Playing" ] && [ "$STATUS" != "Paused" ]; then
            exit 0
        fi
        DIR="$(cd "$(dirname "$0")" && pwd)"
        exec python3 "$DIR/hyprlock-media-card.py"
        ;;

    notifs)
        # Fast-path check: only invoke Python if snapshot exists and has items
        RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
        JSON="$RUNTIME_DIR/dynamic-notch-notifs.json"
        if [ ! -s "$JSON" ]; then
            exit 0
        fi
        if [ "$(cat "$JSON" 2>/dev/null)" = "[]" ]; then
            exit 0
        fi
        DIR="$(cd "$(dirname "$0")" && pwd)"
        exec python3 "$DIR/hyprlock-notifs.py" "$JSON"
        ;;
esac
