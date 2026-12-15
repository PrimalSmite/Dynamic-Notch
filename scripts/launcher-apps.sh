#!/bin/sh
set -u

# Manage AppImage installation and user-local .desktop entry removal for Dynamic Notch.
# Subcommands:
#   install <source-path>
#   list-user
#   remove <desktop-id>

DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
APPIMAGE_DIR="$DATA_HOME/appimages"
BIN_DIR="$DATA_HOME/bin"
ICON_DIR="$APPIMAGE_DIR/icons"
DESKTOP_DIR="$DATA_HOME/applications"
MANAGED_PREFIX="dynamic-notch-appimage-"
MANAGED_BIN_PREFIX="dynamic-notch-bin-"

json_escape() {
    printf '%s' "$1" | sed 's/\\/\\\\/g; s/"/\\"/g; s/\t/\\t/g' | tr -d '\n\r'
}

json_err() {
    printf '{"ok":false,"error":"%s"}\n' "$(json_escape "$1")"
    exit 1
}

slugify() {
    printf '%s' "$1" \
        | tr '[:upper:]' '[:lower:]' \
        | sed 's/[^a-z0-9._-]/-/g; s/--*/-/g; s/^-//; s/-$//'
}

clean_filename_title() {
    base="$(basename -- "$1")"
    # Strip .AppImage / .sh / .run / .bin extension (case-insensitive)
    base="$(printf '%s' "$base" | sed -E 's/\.(appimage|sh|run|bin)$//I')"
    # Strip trailing arch/version suffixes like -1.2.3-x86_64 or _x86_64
    base="$(printf '%s' "$base" | sed -E 's/[-_](x86_64|amd64|arm64|aarch64|i386|i686)$//I; s/[-_][vV]?[0-9]+(\.[0-9]+)+([-_a-zA-Z0-9.]*)?$//')"
    # Replace underscores/hyphens with spaces and trim
    base="$(printf '%s' "$base" | tr '_-' '  ' | sed 's/  */ /g; s/^ //; s/ $//')"
    [ -n "$base" ] || base="AppImage"
    printf '%s' "$base"
}

desktop_get() {
    file="$1"
    key="$2"
    awk -v k="$key" '
        BEGIN { in_entry = 0 }
        /^\[Desktop Entry\]/ { in_entry = 1; next }
        /^\[/ { if (in_entry) exit }
        in_entry && index($0, k "=") == 1 {
            sub(/^[^=]*=/, "", $0)
            print $0
            exit
        }
    ' "$file"
}

desktop_quote_exec() {
    # Escape backslashes and double quotes for .desktop Exec="..."
    escaped="$(printf '%s' "$1" | sed 's/\\/\\\\/g; s/"/\\"/g; s/%/%%/g')"
    printf '"%s" %%U' "$escaped"
}

cmd_list_user() {
    [ -d "$DESKTOP_DIR" ] || exit 0
    find "$DESKTOP_DIR" -maxdepth 3 \( -type f -o -type l \) -name '*.desktop' 2>/dev/null \
        | while IFS= read -r f; do
            rel="${f#$DESKTOP_DIR/}"
            id="${rel%.desktop}"
            printf '%s\n' "$id"
        done | LC_ALL=C sort -u
}

cmd_install() {
    src="${1:-}"
    [ -n "$src" ] || json_err "Missing AppImage path"
    [ -f "$src" ] && [ -r "$src" ] || json_err "File not found or not readable: $src"

    mkdir -p "$APPIMAGE_DIR" "$BIN_DIR" "$ICON_DIR" "$DESKTOP_DIR" || json_err "Failed to create XDG directories"

    is_appimage=0
    case "$src" in
        *.[Aa][Pp][Pp][Ii][Mm][Aa][Gg][Ee]) is_appimage=1 ;;
    esac

    workdir="$(mktemp -d)" || json_err "Failed to create temp directory"
    staged="$APPIMAGE_DIR/.staging.$$"
    trap 'rm -rf -- "$workdir" "$staged"' EXIT INT TERM

    if [ "$is_appimage" -eq 1 ]; then
        cp -f -- "$src" "$staged" || json_err "Failed to copy file"
        chmod 755 "$staged" || json_err "Failed to mark file executable"
    else
        [ -x "$src" ] || chmod +x "$src" 2>/dev/null || true
    fi

    extract_root="$workdir/squashfs-root"
    desktop_src=""
    if [ "$is_appimage" -eq 1 ]; then
        # Extract metadata (.desktop and icon) in isolated temp directory
        (
            cd "$workdir" || exit 1
            if command -v timeout >/dev/null 2>&1; then
                timeout 10 "$staged" --appimage-extract '*.desktop' >/dev/null 2>&1 || true
                timeout 10 "$staged" --appimage-extract '.DirIcon' >/dev/null 2>&1 || true
            else
                "$staged" --appimage-extract '*.desktop' >/dev/null 2>&1 || true
                "$staged" --appimage-extract '.DirIcon' >/dev/null 2>&1 || true
            fi
        )

        # Fallback extraction for Type 1 or non-standard archives if no .desktop was found
        if [ -d "$extract_root" ]; then
            desktop_src="$(find "$extract_root" -maxdepth 3 -type f -name '*.desktop' 2>/dev/null | head -n 1)"
        fi
        if [ -z "$desktop_src" ]; then
            mkdir -p "$extract_root"
            if command -v bsdtar >/dev/null 2>&1; then
                bsdtar -xf "$staged" -C "$extract_root" '*.desktop' '.DirIcon' >/dev/null 2>&1 || true
            elif command -v 7z >/dev/null 2>&1; then
                7z x -y -o"$extract_root" "$staged" '*.desktop' '.DirIcon' >/dev/null 2>&1 || true
            fi
            desktop_src="$(find "$extract_root" -maxdepth 3 -type f -name '*.desktop' 2>/dev/null | head -n 1)"
        fi
    fi

    app_name=""
    app_comment=""
    app_generic=""
    app_categories=""
    app_wmclass=""
    app_terminal="false"
    app_icon_name=""

    if [ -n "$desktop_src" ] && [ -f "$desktop_src" ]; then
        app_name="$(desktop_get "$desktop_src" "Name")"
        app_comment="$(desktop_get "$desktop_src" "Comment")"
        app_generic="$(desktop_get "$desktop_src" "GenericName")"
        app_categories="$(desktop_get "$desktop_src" "Categories")"
        app_wmclass="$(desktop_get "$desktop_src" "StartupWMClass")"
        term_val="$(desktop_get "$desktop_src" "Terminal")"
        [ "$term_val" = "true" ] && app_terminal="true"
        app_icon_name="$(desktop_get "$desktop_src" "Icon")"
    fi

    [ -n "$app_name" ] || app_name="$(clean_filename_title "$src")"
    [ -n "$app_categories" ] || app_categories="Utility;"

    slug="$(slugify "$app_name")"
    [ -n "$slug" ] || slug="$(slugify "$(basename -- "$src")")"
    [ -n "$slug" ] || slug="appimage"

    if [ "$is_appimage" -eq 1 ]; then
        desktop_id="${MANAGED_PREFIX}${slug}"
        target_appimage="$APPIMAGE_DIR/${desktop_id}.AppImage"
        # Atomically move staged AppImage into place
        mv -f -- "$staged" "$target_appimage" || json_err "Failed to install AppImage"
    else
        desktop_id="${MANAGED_BIN_PREFIX}${slug}"
        target_appimage="$(CDPATH='' cd -- "$(dirname -- "$src")" && pwd)/$(basename -- "$src")"
    fi
    target_desktop="$DESKTOP_DIR/${desktop_id}.desktop"

    action="added"
    [ -e "$target_desktop" ] && action="updated"

    # Resolve icon file
    icon_src=""
    if [ -L "$extract_root/.DirIcon" ]; then
        link_target="$(readlink "$extract_root/.DirIcon" 2>/dev/null || true)"
        link_target="${link_target#./}"
        link_target="${link_target#/}"
        if [ -n "$link_target" ]; then
            (
                cd "$workdir" || exit 1
                if command -v timeout >/dev/null 2>&1; then
                    timeout 10 "$staged" --appimage-extract "$link_target" >/dev/null 2>&1 || true
                else
                    "$staged" --appimage-extract "$link_target" >/dev/null 2>&1 || true
                fi
            )
            [ -f "$extract_root/$link_target" ] && icon_src="$extract_root/$link_target"
        fi
    elif [ -f "$extract_root/.DirIcon" ]; then
        icon_src="$extract_root/.DirIcon"
    fi

    if [ -z "$icon_src" ] && [ -n "$app_icon_name" ]; then
        (
            cd "$workdir" || exit 1
            if command -v timeout >/dev/null 2>&1; then
                timeout 10 "$staged" --appimage-extract "${app_icon_name}.png" >/dev/null 2>&1 || true
                timeout 10 "$staged" --appimage-extract "${app_icon_name}.svg" >/dev/null 2>&1 || true
                timeout 10 "$staged" --appimage-extract "usr/share/icons/*/${app_icon_name}.*" >/dev/null 2>&1 || true
            fi
        )
        icon_src="$(find "$extract_root" -type f \( -name "${app_icon_name}.png" -o -name "${app_icon_name}.svg" -o -name "${app_icon_name}.xpm" \) 2>/dev/null | head -n 1)"
    fi

    if [ -z "$icon_src" ] && [ "$is_appimage" -eq 1 ]; then
        icon_src="$(find "$extract_root" -maxdepth 2 -type f \( -name '*.png' -o -name '*.svg' \) 2>/dev/null | head -n 1)"
    fi

    if [ -z "$icon_src" ] && [ "$is_appimage" -eq 0 ]; then
        src_dir="$(dirname -- "$target_appimage")"
        icon_src="$(find "$src_dir" -maxdepth 5 -type f \( -iname '*icon*.png' -o -iname '*icon*.svg' -o -iname '*.png' -o -iname '*.svg' -o -iname '*icon*.ico' -o -iname '*.ico' \) 2>/dev/null | head -n 1)"
    fi

    # Remove old icons for this slug before installing new one
    rm -f -- "$ICON_DIR/${desktop_id}".*
    icon_value="application-x-executable"
    if [ -n "$icon_src" ] && [ -s "$icon_src" ]; then
        ext=""
        case "$icon_src" in
            *.svg|*.SVG) ext="svg" ;;
            *.png|*.PNG) ext="png" ;;
            *.xpm|*.XPM) ext="xpm" ;;
            *.ico|*.ICO) ext="ico" ;;
            *)
                if command -v file >/dev/null 2>&1; then
                    mime="$(file -b --mime-type "$icon_src" 2>/dev/null || true)"
                    case "$mime" in
                        image/svg+xml) ext="svg" ;;
                        image/png) ext="png" ;;
                        image/x-xpixmap) ext="xpm" ;;
                    esac
                fi
                ;;
        esac
        [ -n "$ext" ] || ext="png"
        target_icon="$ICON_DIR/${desktop_id}.${ext}"
        if cp -f -- "$icon_src" "$target_icon" 2>/dev/null; then
            icon_value="$target_icon"
        fi
    fi

    # Write .desktop file atomically
    tmp_desktop="$target_desktop.tmp.$$"
    {
        printf '[Desktop Entry]\n'
        printf 'Type=Application\n'
        printf 'Name=%s\n' "$app_name"
        [ -n "$app_generic" ] && printf 'GenericName=%s\n' "$app_generic"
        [ -n "$app_comment" ] && printf 'Comment=%s\n' "$app_comment"
        printf 'Exec=%s\n' "$(desktop_quote_exec "$target_appimage")"
        [ "$is_appimage" -eq 0 ] && printf 'Path=%s\n' "$(dirname -- "$target_appimage")"
        printf 'Icon=%s\n' "$icon_value"
        printf 'Terminal=%s\n' "$app_terminal"
        printf 'Categories=%s\n' "$app_categories"
        [ -n "$app_wmclass" ] && printf 'StartupWMClass=%s\n' "$app_wmclass"
        printf 'X-DynamicNotch-AppImage=true\n'
    } > "$tmp_desktop" || {
        rm -f -- "$tmp_desktop"
        json_err "Failed to write desktop entry"
    }
    mv -f -- "$tmp_desktop" "$target_desktop" || json_err "Failed to finalize desktop entry"

    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$DESKTOP_DIR" >/dev/null 2>&1 || true
    fi

    printf '{"ok":true,"action":"%s","id":"%s","name":"%s","icon":"%s","exec":"%s"}\n' \
        "$action" \
        "$(json_escape "$desktop_id")" \
        "$(json_escape "$app_name")" \
        "$(json_escape "$icon_value")" \
        "$(json_escape "$target_appimage")"
}

cmd_remove() {
    id="${1:-}"
    id="${id%.desktop}"
    [ -n "$id" ] || json_err "Missing desktop ID"

    case "$id" in
        */*|*..*) json_err "Invalid desktop ID" ;;
    esac
    if ! printf '%s' "$id" | grep -Eq '^[A-Za-z0-9._-]+$'; then
        json_err "Invalid desktop ID characters"
    fi

    desktop_file="$DESKTOP_DIR/${id}.desktop"
    [ -e "$desktop_file" ] || [ -L "$desktop_file" ] || json_err "User desktop entry not found: $id"

    rm -f -- "$desktop_file" || json_err "Failed to remove desktop entry"

    case "$id" in
        "${MANAGED_PREFIX}"*)
            rm -f -- "$APPIMAGE_DIR/${id}.AppImage" "$ICON_DIR/${id}".*
            ;;
        "${MANAGED_BIN_PREFIX}"*)
            rm -f -- "$ICON_DIR/${id}".*
            ;;
    esac

    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$DESKTOP_DIR" >/dev/null 2>&1 || true
    fi

    printf '{"ok":true,"id":"%s"}\n' "$(json_escape "$id")"
}

subcmd="${1:-}"
[ $# -gt 0 ] && shift
case "$subcmd" in
    install) cmd_install "$@" ;;
    list-user) cmd_list_user ;;
    remove) cmd_remove "$@" ;;
    *) json_err "Unknown command: $subcmd" ;;
esac
