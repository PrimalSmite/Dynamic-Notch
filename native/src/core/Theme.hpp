#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace dn {

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_, float a_ = 1.0f)
        : r(r_), g(g_), b(b_), a(a_) {}

    static constexpr Color rgba(float r_, float g_, float b_, float a_ = 1.0f) {
        return Color(r_, g_, b_, a_);
    }

    static constexpr Color hex(uint32_t rgb, float a_ = 1.0f) {
        return Color(
            static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
            static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
            static_cast<float>(rgb & 0xFF) / 255.0f,
            a_
        );
    }

    constexpr Color withAlpha(float newAlpha) const {
        return Color(r, g, b, newAlpha);
    }

    constexpr Color mulAlpha(float factor) const {
        return Color(r, g, b, a * factor);
    }

    static constexpr Color lerp(const Color& a, const Color& b, float t) {
        float c = std::clamp(t, 0.0f, 1.0f);
        return Color(
            a.r + (b.r - a.r) * c,
            a.g + (b.g - a.g) * c,
            a.b + (b.b - a.b) * c,
            a.a + (b.a - a.a) * c
        );
    }

    bool operator==(const Color& o) const {
        return std::abs(r - o.r) < 1e-4f &&
               std::abs(g - o.g) < 1e-4f &&
               std::abs(b - o.b) < 1e-4f &&
               std::abs(a - o.a) < 1e-4f;
    }
    bool operator!=(const Color& o) const { return !(*this == o); }
};

// Dynamic runtime theme & configuration (synced live from preferences.json + native.json + IPC).
struct Theme {
    // ── Shared Preferences (preferences.json — 1-to-1 with IslandPrefs.qml) ──
    double uiScale = 1.15;
    int baseFontSize = 13;
    std::string fontFamily = "SF Pro Rounded";
    std::string monoFamily = "JetBrainsMono Nerd Font Mono";
    std::string iconFamily = "Material Symbols Rounded";
    std::string glyphFamily = "Hack Nerd Font Propo";
    std::string fontHintStyle = "slight"; // "none" | "slight" | "medium" | "full"
    bool textPixelSnap = true;
    float textGamma = 1.55f;
    int textSupersample = 2; // 1 = 1x + nearest snap, 2 = 2x SSAA + smooth linear (zero motion blur & jitter) // light-on-dark sRGB glyph coverage gamma (matches Qt6/Skia crispness)

    bool showSeconds = false;
    std::string compactWidget = "weather"; // "weather" | "cpu" | "net" | "none"
    bool showVolumeOsd = true;
    bool showLayoutOsd = true;
    bool autoCollapse = true;
    bool hideInGames = true;
    bool showOsdInGames = false;

    // Live Activity Wings & ILA Preferences
    bool liveWingsEnabled = true;
    bool liveMediaEnabled = true;
    bool liveMediaShowTitle = false;
    bool liveRecorder = true;
    bool liveClipboardPulse = true;
    bool liveClipboardPreview = false;
    bool liveMicPrivacy = true;
    bool liveThermalAlert = true;
    bool liveSystemModes = true;
    bool liveAudioMuted = true;
    bool liveCapsLock = true;
    bool liveTrackOsd = true;
    bool liveModeOsd = true;
    bool liveGamepadOsd = true;
    bool liveUsbOsd = true;
    bool liveCpuProfileOsd = true;
    bool liveAmbientGlow = true;
    bool ambientGlowFull = true;
    int recCountdown = 3;

    Color accentColor = Color::hex(0xFFFFFF, 1.0f);

    // ── Runtime-Tunable Geometry (unscaled logical units, native.json) ──
    double compactHBase = 38.0;
    double hoverGrowWBase = 16.0;
    double hoverGrowHBase = 5.0;
    double notchFilletBase = 10.0;
    double compactRadiusBase = 15.0;
    double expandedRadiusBase = 30.0;
    double osdWBase = 290.0;
    double osdHBase = 42.0;
    double notifWBase = 380.0;
    double notifHBase = 64.0;
    double stripHBase = 94.0;
    double dashTopHBase = 46.0;
    double padBase = 14.0;
    int minWorkspacesVal = 5;

    // ILA specific logical dimensions
    double instantOsdWBase = 196.0;
    double sinkOsdWBase = 244.0;
    double cpuProfileOsdWBase = 252.0;
    double timerDoneOsdWBase = 254.0;
    double screenshotOsdWBase = 268.0;
    double deviceOsdWBase = 268.0;
    double deviceOsdOpenWBase = 296.0;
    double trackOsdWBase = 330.0;
    double trackOsdHBase = 68.0;
    double trackArtSizeBase = 46.0;
    double recSavedWBase = 296.0;
    double recSavedHBase = 72.0;

    // ── Runtime-Tunable Motion & Durations (native.json) ──
    bool reducedMotion = false;
    double springK = 5.8;
    double springDamp = 0.46;
    double fadeInMs = 180.0;
    double fadeOutMs = 90.0;
    double fadeDelayMs = 40.0;
    double hoverFadeMs = 140.0;
    double autoCollapseDelayMs = 450.0;

    // OSD / ILA auto-dismiss durations (ms)
    double osdMs = 1300.0;
    double layoutOsdMs = 900.0;
    double instantOsdMs = 1200.0;
    double sinkOsdMs = 1400.0;
    double cpuProfileOsdMs = 1500.0;
    double trackOsdMs = 2200.0;
    double screenshotOsdMs = 2600.0;
    double deviceOsdMs = 2200.0;
    double deviceOpenOsdMs = 3200.0;
    double recSavedOsdMs = 3200.0;
    double notifMs = 4000.0;
    double timerDoneOsdMs = 5000.0;
    double mediaPauseGraceMs = 15000.0;
    double ipcDoneClearMs = 3000.0;

    // ── Runtime-Tunable Service Parameters (native.json) ──
    int thermalTempThreshold = 80;
    int thermalCritTemp = 90;
    double memAlertThreshold = 0.90;
    double memCritThreshold = 0.94;
    int sysInfoPollMs = 2500;
    int capsPollMs = 220;

    double volumeStep = 0.05;
    double wheelVolumeStep = 0.04;
    int spectrumFramerate = 20;
    int spectrumNoiseReduction = 32;
    double spectrumPower = 1.4;

    int nightTemp = 4200;
    int recFps = 60;
    int recBitrateKbps = 30000;
    std::string recCodec = "auto"; // "auto" | "hevc" | "h264"
    bool recAudioDesktop = true;
    bool recAudioMic = false;
    bool recShowCursor = true;

    // Ambient glow intensities
    float glowWidthPx = 1.35f;
    float glowOpacityCompact = 0.24f;
    float glowOpacityOsd = 0.40f;

    // Configurable dock panel order (empty = default order)
    std::vector<std::string> dockOrder = {
        "launcher", "notifications", "mixer", "sysmon", "recorder",
        "timer", "wallpaper", "clipboard", "notes", "settings", "power"
    };

    // Monotonic revision bumped whenever preferences/native.json/IPC change
    uint64_t configRevision = 1;

    static Theme& instance() {
        static Theme inst;
        return inst;
    }

    int px(double v) const {
        return static_cast<int>(std::lround(v * uiScale));
    }

    int fpx(double v) const {
        double fontScale = static_cast<double>(baseFontSize) / 13.0;
        return std::max(8, static_cast<int>(std::lround(v * uiScale * fontScale)));
    }

    float pxf(double v) const {
        return static_cast<float>(std::lround(v * uiScale));
    }

    // ── Scaled Dimension Accessors ──
    int compactH() const { return px(compactHBase); }
    int hoverGrowW() const { return px(hoverGrowWBase); }
    int hoverGrowH() const { return px(hoverGrowHBase); }
    int notchFillet() const { return px(notchFilletBase); }
    int compactRadius() const { return px(compactRadiusBase); }
    int expandedRadius() const { return px(expandedRadiusBase); }
    int osdW() const { return px(osdWBase); }
    int osdH() const { return px(osdHBase); }
    int notifW() const { return px(notifWBase); }
    int notifH() const { return px(notifHBase); }
    int stripH() const { return px(stripHBase); }
    int pad() const { return px(padBase); }
    int minWorkspaces() const { return std::clamp(minWorkspacesVal, 1, 10); }

    // ── Typography ──
    int fs() const { return px(baseFontSize); }
    int fsSmall() const { return px(std::max(9, baseFontSize - 2)); }
    int fsTitle() const { return px(baseFontSize + 2); }
    int iconSize() const { return px(17); }

    Color textOnAccent() const {
        float lum = 0.299f * accentColor.r + 0.587f * accentColor.g + 0.114f * accentColor.b;
        return lum > 0.58f ? Color::hex(0x000000, 1.0f) : Color::hex(0xFFFFFF, 1.0f);
    }

    // ── Colors (runtime-mutable palette with Apple/Dynamic Notch defaults) ──
    static inline Color bg          = Color::hex(0x000000, 1.0f);
    static inline Color surface     = Color::rgba(1.0f, 1.0f, 1.0f, 0.06f);
    static inline Color text        = Color::hex(0xFFFFFF, 1.0f);
    static inline Color text2       = Color::rgba(1.0f, 1.0f, 1.0f, 0.65f);
    static inline Color text3       = Color::rgba(1.0f, 1.0f, 1.0f, 0.35f);
    static inline Color card        = Color::rgba(1.0f, 1.0f, 1.0f, 0.08f);
    static inline Color cardHover   = Color::rgba(1.0f, 1.0f, 1.0f, 0.13f);
    static inline Color track       = Color::rgba(1.0f, 1.0f, 1.0f, 0.14f);
    static inline Color divider     = Color::rgba(1.0f, 1.0f, 1.0f, 0.10f);

    static inline Color controlFill  = Color::hex(0xFFFFFF, 1.0f);
    static inline Color controlTrack = Color::rgba(1.0f, 1.0f, 1.0f, 0.14f);
    static inline Color controlMuted = Color::rgba(1.0f, 1.0f, 1.0f, 0.25f);

    static inline Color warn   = Color::hex(0xFF9F0A, 1.0f);
    static inline Color alert  = Color::hex(0xFF453A, 1.0f);
    static inline Color ok     = Color::hex(0x30D158, 1.0f);

    static inline Color blue   = Color::hex(0x0A84FF, 1.0f);
    static inline Color green  = Color::hex(0x30D158, 1.0f);
    static inline Color orange = Color::hex(0xFF9F0A, 1.0f);
    static inline Color yellow = Color::hex(0xFFD60A, 1.0f);
    static inline Color red    = Color::hex(0xFF453A, 1.0f);
    static inline Color pink   = Color::hex(0xFF375F, 1.0f);
    static inline Color purple = Color::hex(0xBF5AF2, 1.0f);
    static inline Color teal   = Color::hex(0x64D2FF, 1.0f);
    static inline Color mint   = Color::hex(0x42D9A7, 1.0f);
    static inline Color accent = Color::hex(0xFFFFFF, 1.0f);
};

} // namespace dn
