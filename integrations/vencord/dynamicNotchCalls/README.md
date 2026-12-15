# DynamicNotchCalls — Vencord Userplugin

Syncs Discord incoming calls, group calls, and active voice channels with **Dynamic Notch** (`Calls.qml` + Call ILA/LA) and enables direct **Accept / Decline / Mute / Hangup / Focus** actions from the notch.

## How It Works

- **Discord → Dynamic Notch:** `index.tsx` listens to Discord Flux events (`CALL_CREATE`, `CALL_UPDATE`, `CALL_DELETE`, `VOICE_STATE_UPDATES`, `VOICE_CHANNEL_SELECT`, `AUDIO_TOGGLE_SELF_MUTE`, `AUDIO_TOGGLE_SELF_DEAF`) and calls `qs ipc call island callIncoming | callActive | callUpdate | callEnd` via `native.ts`.
- **Dynamic Notch → Discord:** `native.ts` listens on `$XDG_RUNTIME_DIR/dynamic-notch-calls.sock` (permissions `0600`). Clicking Accept, Decline, Mute, Hangup, or Focus in Dynamic Notch sends a JSON line to that socket, which `index.tsx` executes immediately inside Discord.

## Quick Install (Recommended)

Run from the root of the Dynamic Notch repository:

```bash
./integrations/vencord/install.sh
```

Then:
1. Fully restart Discord (quit from system tray, then launch again).
2. Open **Settings → Vencord → Plugins** and enable **DynamicNotchCalls**.

### Vesktop Users

```bash
./integrations/vencord/install.sh --no-inject
```

Then in Vesktop open **Settings → Vesktop Settings → Vencord Location** and select `~/Vencord/dist`.

## Manual Installation

Vencord userplugins require a local Vencord build (copy the folder instead of symlinking so `esbuild` resolves Vencord's `tsconfig.json` aliases):

```bash
git clone https://github.com/Vendicated/Vencord.git ~/Vencord
cd ~/Vencord
pnpm install --frozen-lockfile
mkdir -p src/userplugins
cp -r /path/to/dynamic-notch/integrations/vencord/dynamicNotchCalls src/userplugins/dynamicNotchCalls
pnpm build
pnpm inject
```

## Plugin Settings

- **quickshellPath**: Leave empty to auto-detect the running `qs` process, or set your Dynamic Notch folder path.
- **trackServerVoice**: Enabled by default; disable if you only want DM / Group DM calls in the notch.
