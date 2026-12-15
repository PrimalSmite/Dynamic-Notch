#!/usr/bin/env bash
set -euo pipefail

# One-command installer for the DynamicNotchCalls Vencord userplugin.
# Usage:
#   ./integrations/vencord/install.sh              # clone/update Vencord, build, and inject into Discord
#   ./integrations/vencord/install.sh --no-inject  # build only (e.g. for Vesktop custom Vencord location)
#   VENCORD_DIR=/path/to/Vencord ./integrations/vencord/install.sh

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PLUGIN_SRC="$SCRIPT_DIR/dynamicNotchCalls"
VENCORD_DIR="${VENCORD_DIR:-$HOME/Vencord}"
DO_INJECT=1
DO_PULL=1

for arg in "$@"; do
    case "$arg" in
        --no-inject) DO_INJECT=0 ;;
        --no-pull)   DO_PULL=0 ;;
        -h|--help)
            echo "Usage: $0 [--no-inject] [--no-pull]"
            echo "Env:   VENCORD_DIR (default: \$HOME/Vencord)"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

for cmd in git pnpm; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "Error: '$cmd' is required but not installed." >&2
        exit 1
    fi
done

if [ ! -d "$PLUGIN_SRC" ]; then
    echo "Error: Plugin source not found at $PLUGIN_SRC" >&2
    exit 1
fi

if [ ! -d "$VENCORD_DIR/.git" ]; then
    echo "==> Cloning Vencord into $VENCORD_DIR..."
    git clone https://github.com/Vendicated/Vencord.git "$VENCORD_DIR"
elif [ "$DO_PULL" -eq 1 ]; then
    echo "==> Updating Vencord in $VENCORD_DIR..."
    git -C "$VENCORD_DIR" pull --ff-only || true
fi

echo "==> Installing dependencies..."
(cd "$VENCORD_DIR" && pnpm install --frozen-lockfile)

echo "==> Copying DynamicNotchCalls userplugin..."
mkdir -p "$VENCORD_DIR/src/userplugins"
rm -rf "$VENCORD_DIR/src/userplugins/dynamicNotchCalls"
cp -r "$PLUGIN_SRC" "$VENCORD_DIR/src/userplugins/dynamicNotchCalls"

echo "==> Building Vencord..."
(cd "$VENCORD_DIR" && pnpm build)

if [ "$DO_INJECT" -eq 1 ]; then
    echo "==> Injecting Vencord into Discord..."
    (cd "$VENCORD_DIR" && pnpm inject)
fi

cat <<EOF

Done!
Next steps:
  1. Fully restart Discord (Quit from tray, then launch Discord again).
  2. Open Discord Settings -> Vencord -> Plugins -> enable "DynamicNotchCalls".

Tip for Vesktop users:
  Run with --no-inject and set Vesktop's "Vencord Location" to:
    $VENCORD_DIR/dist
EOF
