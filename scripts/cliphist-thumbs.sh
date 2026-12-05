#!/bin/sh
SCRIPT_DIR="$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)" || exit 1
MAGICK_CONFIGURE_PATH="$SCRIPT_DIR/magick-policy"
export MAGICK_CONFIGURE_PATH

# Warm cache of clipboard-image thumbnails, driven by Clipboard.qml on every
# clipboard change. Only image entries get a thumbnail (named by cliphist id);
# missing ones are decoded through the ImageMagick decode cage
# (MAGICK_CONFIGURE_PATH above — clipboard bytes are untrusted input), and
# thumbs whose source entry no longer exists are pruned.
command -v cliphist >/dev/null 2>&1 || exit 0

IM_CMD=""
if command -v magick >/dev/null 2>&1; then
    IM_CMD="magick"
elif command -v convert >/dev/null 2>&1; then
    IM_CMD="convert"
else
    exit 0
fi

cache="${XDG_CACHE_HOME:-$HOME/.cache}/dynamic-notch/cliphist-thumbs"
mkdir -p "$cache"

# One cliphist list snapshot drives both passes, so a refresh never prunes and
# regenerates against two different states.
list="$(cliphist list 2>/dev/null)" || exit 0

# If history was wiped (empty stdout with exit 0), remove all cached thumbs and stale temps.
if [ -z "$list" ]; then
    find "$cache" -maxdepth 1 -type f \( -name '*.png' -o -name '*.tmp*' \) -delete
    exit 0
fi

ids="$(mktemp)"
have="$(mktemp)"
trap 'rm -f "$ids" "$have"' EXIT INT TERM

printf '%s\n' "$list" | cut -f1 | LC_ALL=C sort -u > "$ids"
find "$cache" -maxdepth 1 -type f -name '*.png' -printf '%f\n' | sed 's/\.png$//' \
    | LC_ALL=C sort -u > "$have"
comm -23 "$have" "$ids" | while IFS= read -r id; do
    case "$id" in ''|*[!0-9]*) continue ;; esac
    rm -f -- "$cache/$id.png"
done

printf '%s\n' "$list" | awk -F '\t' '/\[\[ binary data / && /(png|jpg|jpeg|gif|bmp|webp)/ {print $1}' | while IFS= read -r id; do
    case "$id" in ''|*[!0-9]*) continue ;; esac
    thumb="$cache/$id.png"
    [ -s "$thumb" ] && continue
    tmp="$thumb.tmp.$$"
    if cliphist decode "$id" 2>/dev/null | "$IM_CMD" "-[0]" -strip -resize 128x128 "png:$tmp" 2>/dev/null; then
        if [ -s "$tmp" ]; then
            mv -f -- "$tmp" "$thumb"
        else
            rm -f -- "$tmp"*
        fi
    else
        rm -f -- "$tmp"*
    fi
done