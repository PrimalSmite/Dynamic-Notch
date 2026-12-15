import { definePluginSettings } from "@api/Settings";
import definePlugin, { OptionType, PluginNative } from "@utils/types";
import { findByPropsLazy, findStoreLazy } from "@webpack";
import {
    ChannelStore,
    GuildStore,
    RestAPI,
    SelectedChannelStore,
    UserStore
} from "@webpack/common";

const Native = VencordNative.pluginHelpers.DynamicNotchCalls as PluginNative<typeof import("./native")>;

const ChannelActions = findByPropsLazy("selectVoiceChannel", "disconnect");
const CallActions = findByPropsLazy("stopRinging", "ring");
const MediaEngineActions = findByPropsLazy("toggleSelfMute", "toggleSelfDeaf");
const MediaEngineStore = findStoreLazy("MediaEngineStore");
const NavigationRouter = findByPropsLazy("transitionTo");

const settings = definePluginSettings({
    quickshellPath: {
        type: OptionType.STRING,
        description: "Optional path to Dynamic Notch (leave empty to auto-detect running `qs` instance)",
        default: ""
    },
    trackServerVoice: {
        type: OptionType.BOOLEAN,
        description: "Show active Live Activity when connected to a server voice channel (not just DM/Group calls)",
        default: true
    }
});

let running = false;
let activeRingingChannelId: string | null = null;
let activeVoiceChannelId: string | null = null;
let lastSentMuted: boolean | null = null;
let lastSentDeafened: boolean | null = null;

interface CallMeta {
    caller: string;
    avatar: string;
    subtitle: string;
    isDmOrGroup: boolean;
}

function send(method: string, ...args: (string | boolean)[]) {
    if (!Native?.sendIpc) return;
    Native.sendIpc(
        settings.store.quickshellPath || "",
        method,
        args.map(a => String(a))
    ).catch(() => {});
}

function getCallMeta(channelId: string): CallMeta {
    const ch = ChannelStore.getChannel(channelId);
    if (!ch) {
        return { caller: "Discord Call", avatar: "", subtitle: "Discord · Incoming call", isDmOrGroup: true };
    }

    // 1 = DM, 3 = Group DM
    const isDm = ch.type === 1;
    const isGroupDm = ch.type === 3;

    if (isDm) {
        const peerId = Array.isArray(ch.recipients) ? ch.recipients[0] : undefined;
        const user = peerId ? UserStore.getUser(peerId) : null;
        const name = user ? (user.globalName || user.username || "Unknown") : "Direct Call";
        let avatar = "";
        try {
            if (user && typeof user.getAvatarURL === "function") {
                avatar = user.getAvatarURL(undefined, 128, false) || "";
            }
        } catch {
            avatar = "";
        }
        return {
            caller: name,
            avatar,
            subtitle: "Discord · Incoming call",
            isDmOrGroup: true
        };
    }

    if (isGroupDm) {
        let name = ch.name || "";
        if (!name && Array.isArray(ch.recipients)) {
            name = ch.recipients
                .map((uid: string) => {
                    const u = UserStore.getUser(uid);
                    return u ? (u.globalName || u.username) : "";
                })
                .filter(Boolean)
                .slice(0, 3)
                .join(", ");
        }
        const avatar = ch.icon
            ? `https://cdn.discordapp.com/channel-icons/${ch.id}/${ch.icon}.png?size=128`
            : "";
        return {
            caller: name || "Group Call",
            avatar,
            subtitle: "Discord · Group call",
            isDmOrGroup: true
        };
    }

    // Server voice channel
    const guild = ch.guild_id ? GuildStore.getGuild(ch.guild_id) : null;
    const guildName = guild?.name || "Discord";
    const avatar = guild?.icon
        ? `https://cdn.discordapp.com/icons/${guild.id}/${guild.icon}.png?size=128`
        : "";
    return {
        caller: ch.name || "Voice Channel",
        avatar,
        subtitle: guildName,
        isDmOrGroup: false
    };
}

function getSelfVoiceFlags(): { muted: boolean; deafened: boolean } {
    try {
        const muted = Boolean(MediaEngineStore?.isSelfMute?.());
        const deafened = Boolean(MediaEngineStore?.isSelfDeaf?.());
        return { muted, deafened };
    } catch {
        return { muted: false, deafened: false };
    }
}

function syncVoiceState() {
    const currentVoiceId = SelectedChannelStore.getVoiceChannelId?.() || null;

    if (currentVoiceId !== activeVoiceChannelId) {
        const prevVoiceId = activeVoiceChannelId;
        activeVoiceChannelId = currentVoiceId;

        if (currentVoiceId) {
            const meta = getCallMeta(currentVoiceId);
            if (!meta.isDmOrGroup && !settings.store.trackServerVoice) {
                if (prevVoiceId) send("callEnd", prevVoiceId);
                return;
            }
            if (activeRingingChannelId === currentVoiceId) {
                activeRingingChannelId = null;
            }
            const { muted, deafened } = getSelfVoiceFlags();
            lastSentMuted = muted;
            lastSentDeafened = deafened;
            send("callActive", currentVoiceId, meta.caller, "Discord", meta.avatar, meta.subtitle);
            if (muted || deafened) {
                send("callUpdate", currentVoiceId, muted, deafened);
            }
        } else if (prevVoiceId) {
            lastSentMuted = null;
            lastSentDeafened = null;
            send("callEnd", prevVoiceId);
        }
        return;
    }

    if (activeVoiceChannelId) {
        const { muted, deafened } = getSelfVoiceFlags();
        if (muted !== lastSentMuted || deafened !== lastSentDeafened) {
            lastSentMuted = muted;
            lastSentDeafened = deafened;
            send("callUpdate", activeVoiceChannelId, muted, deafened);
        }
    }
}

function handleCallEvent(event: { channelId?: string; ringing?: string[] }) {
    const channelId = event?.channelId;
    if (!channelId) return;

    const me = UserStore.getCurrentUser();
    const myId = me?.id;
    const ringingList = Array.isArray(event.ringing) ? event.ringing : [];
    const ringingMe = Boolean(myId && ringingList.includes(myId));
    const alreadyInChannel = SelectedChannelStore.getVoiceChannelId?.() === channelId;

    if (ringingMe && !alreadyInChannel) {
        if (activeRingingChannelId !== channelId) {
            activeRingingChannelId = channelId;
            const meta = getCallMeta(channelId);
            send("callIncoming", channelId, meta.caller, "Discord", meta.avatar, meta.subtitle);
        }
    } else if (activeRingingChannelId === channelId) {
        activeRingingChannelId = null;
        if (!alreadyInChannel) {
            send("callEnd", channelId);
        }
    }
}

function handleCallDelete(event: { channelId?: string }) {
    const channelId = event?.channelId;
    if (!channelId) return;
    if (activeRingingChannelId === channelId) {
        activeRingingChannelId = null;
        if (activeVoiceChannelId !== channelId) {
            send("callEnd", channelId);
        }
    }
}

function handleNotchAction(action: string, callId: string) {
    const targetId = callId || activeRingingChannelId || activeVoiceChannelId || "";

    switch (action) {
        case "accept": {
            if (!targetId) return;
            try {
                ChannelActions?.selectVoiceChannel?.(targetId);
            } catch {
                // Ignore if Discord changed action signature
            }
            break;
        }
        case "decline": {
            if (!targetId) return;
            activeRingingChannelId = null;
            try {
                if (typeof CallActions?.stopRinging === "function") {
                    CallActions.stopRinging(targetId);
                } else {
                    RestAPI?.post?.({
                        url: `/channels/${targetId}/call/stop-ringing`,
                        body: {}
                    });
                }
            } catch {
                // Ignore decline errors
            }
            break;
        }
        case "hangup": {
            try {
                if (typeof ChannelActions?.selectVoiceChannel === "function") {
                    ChannelActions.selectVoiceChannel(null);
                } else if (typeof ChannelActions?.disconnect === "function") {
                    ChannelActions.disconnect();
                }
            } catch {
                // Ignore hangup errors
            }
            break;
        }
        case "toggleMute": {
            try {
                MediaEngineActions?.toggleSelfMute?.();
            } catch {
                // Ignore mute errors
            }
            break;
        }
        case "toggleDeafen": {
            try {
                MediaEngineActions?.toggleSelfDeaf?.();
            } catch {
                // Ignore deafen errors
            }
            break;
        }
        case "focus": {
            if (!targetId) return;
            try {
                const ch = ChannelStore.getChannel(targetId);
                const guildPart = ch?.guild_id ? ch.guild_id : "@me";
                NavigationRouter?.transitionTo?.(`/channels/${guildPart}/${targetId}`);
            } catch {
                // Ignore navigation errors
            }
            break;
        }
    }
}

async function runActionLoop() {
    while (running) {
        try {
            const msg = await Native.waitNextAction();
            if (!running) break;
            if (msg && msg.action) {
                handleNotchAction(msg.action, msg.callId);
            } else {
                // Brief pause if socket closed unexpectedly before retrying
                await new Promise(r => setTimeout(r, 500));
            }
        } catch {
            if (!running) break;
            await new Promise(r => setTimeout(r, 1000));
        }
    }
}

export default definePlugin({
    name: "DynamicNotchCalls",
    description: "Syncs Discord incoming and active calls with Dynamic Notch ILA/LA and enables Accept/Decline/Mute/Hangup controls.",
    authors: [{ name: "Dynamic Notch", id: 0n }],
    settings,

    flux: {
        CALL_CREATE(event: any) {
            handleCallEvent(event);
        },
        CALL_UPDATE(event: any) {
            handleCallEvent(event);
        },
        CALL_DELETE(event: any) {
            handleCallDelete(event);
        },
        VOICE_STATE_UPDATES() {
            syncVoiceState();
        },
        VOICE_CHANNEL_SELECT() {
            syncVoiceState();
        },
        AUDIO_TOGGLE_SELF_MUTE() {
            syncVoiceState();
        },
        AUDIO_TOGGLE_SELF_DEAF() {
            syncVoiceState();
        }
    },

    async start() {
        running = true;
        activeRingingChannelId = null;
        activeVoiceChannelId = null;
        lastSentMuted = null;
        lastSentDeafened = null;

        if (Native?.startBridge) {
            await Native.startBridge();
            runActionLoop();
        }

        // Sync immediately if Discord is already in a voice channel on plugin start
        syncVoiceState();
    },

    async stop() {
        running = false;
        const prev = activeVoiceChannelId || activeRingingChannelId;
        activeRingingChannelId = null;
        activeVoiceChannelId = null;
        lastSentMuted = null;
        lastSentDeafened = null;
        if (prev) send("callEnd", prev);
        if (Native?.stopBridge) {
            await Native.stopBridge();
        }
    }
});
