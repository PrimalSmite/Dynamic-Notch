#include "PrefsService.hpp"
#include "../core/Theme.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <sys/inotify.h>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;
using json = nlohmann::json;

static std::string envOr(const char* key, const std::string& fallback) {
    const char* v = std::getenv(key);
    return (v && v[0] != '\0') ? std::string(v) : fallback;
}

static bool parseHexColor(const std::string& s, Color& out) {
    if (s.size() == 7 && s[0] == '#') {
        try {
            uint32_t rgb = static_cast<uint32_t>(std::stoul(s.substr(1), nullptr, 16));
            out = Color::hex(rgb, 1.0f);
            return true;
        } catch (...) {
            return false;
        }
    }
    if (s.size() == 9 && s[0] == '#') {
        try {
            uint32_t rgba = static_cast<uint32_t>(std::stoul(s.substr(1), nullptr, 16));
            uint32_t rgb = (rgba >> 8) & 0xFFFFFFu;
            float a = static_cast<float>(rgba & 0xFFu) / 255.0f;
            out = Color::hex(rgb, a);
            return true;
        } catch (...) {
            return false;
        }
    }
    return false;
}

static std::string formatHexColor(const Color& c) {
    int r = std::clamp(static_cast<int>(std::lround(c.r * 255.0f)), 0, 255);
    int g = std::clamp(static_cast<int>(std::lround(c.g * 255.0f)), 0, 255);
    int b = std::clamp(static_cast<int>(std::lround(c.b * 255.0f)), 0, 255);
    int a = std::clamp(static_cast<int>(std::lround(c.a * 255.0f)), 0, 255);
    char buf[16];
    if (a == 255) {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    } else {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", r, g, b, a);
    }
    return buf;
}

static bool parseBoolStr(const std::string& raw, bool& out) {
    std::string s = raw;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (s == "true" || s == "1" || s == "yes" || s == "on") { out = true; return true; }
    if (s == "false" || s == "0" || s == "no" || s == "off") { out = false; return true; }
    return false;
}

// Single source of truth for all runtime-configurable settings.
// Adding a field here automatically wires JSON load, dump, and `ipc get`/`ipc set`!
namespace {

enum class SettingKind { Bool, Int, Double, Float, String, Color, StringList };

struct SettingDesc {
    const char* key;
    SettingKind kind;
    void* ptr;
    double minVal = 0.0;
    double maxVal = 0.0;
};

static const std::vector<SettingDesc>& settingDescriptors() {
    auto& t = Theme::instance();
    static const std::vector<SettingDesc> kDescs = {
        // ── Shared Appearance & Behavior (preferences.json + native.json) ──
        {"uiScale", SettingKind::Double, &t.uiScale, 0.6, 2.5},
        {"fontSize", SettingKind::Int, &t.baseFontSize, 9, 22},
        {"fontFamily", SettingKind::String, &t.fontFamily},
        {"monoFamily", SettingKind::String, &t.monoFamily},
        {"iconFamily", SettingKind::String, &t.iconFamily},
        {"fontHintStyle", SettingKind::String, &t.fontHintStyle},
        {"textPixelSnap", SettingKind::Bool, &t.textPixelSnap},
        {"textGamma", SettingKind::Float, &t.textGamma, 0.8, 2.5},
        {"textSupersample", SettingKind::Int, &t.textSupersample, 1, 2},
        {"accentColor", SettingKind::Color, &t.accentColor},

        {"showSeconds", SettingKind::Bool, &t.showSeconds},
        {"compactWidget", SettingKind::String, &t.compactWidget},
        {"showVolumeOsd", SettingKind::Bool, &t.showVolumeOsd},
        {"showLayoutOsd", SettingKind::Bool, &t.showLayoutOsd},
        {"autoCollapse", SettingKind::Bool, &t.autoCollapse},
        {"hideInGames", SettingKind::Bool, &t.hideInGames},
        {"showOsdInGames", SettingKind::Bool, &t.showOsdInGames},

        // ── Live Activity & ILA toggles ──
        {"liveWingsEnabled", SettingKind::Bool, &t.liveWingsEnabled},
        {"liveMediaEnabled", SettingKind::Bool, &t.liveMediaEnabled},
        {"liveMediaShowTitle", SettingKind::Bool, &t.liveMediaShowTitle},
        {"liveRecorder", SettingKind::Bool, &t.liveRecorder},
        {"liveClipboardPulse", SettingKind::Bool, &t.liveClipboardPulse},
        {"liveClipboardPreview", SettingKind::Bool, &t.liveClipboardPreview},
        {"liveMicPrivacy", SettingKind::Bool, &t.liveMicPrivacy},
        {"liveThermalAlert", SettingKind::Bool, &t.liveThermalAlert},
        {"liveSystemModes", SettingKind::Bool, &t.liveSystemModes},
        {"liveAudioMuted", SettingKind::Bool, &t.liveAudioMuted},
        {"liveCapsLock", SettingKind::Bool, &t.liveCapsLock},
        {"liveTrackOsd", SettingKind::Bool, &t.liveTrackOsd},
        {"liveModeOsd", SettingKind::Bool, &t.liveModeOsd},
        {"liveGamepadOsd", SettingKind::Bool, &t.liveGamepadOsd},
        {"liveUsbOsd", SettingKind::Bool, &t.liveUsbOsd},
        {"liveCpuProfileOsd", SettingKind::Bool, &t.liveCpuProfileOsd},
        {"liveAmbientGlow", SettingKind::Bool, &t.liveAmbientGlow},
        {"ambientGlowFull", SettingKind::Bool, &t.ambientGlowFull},
        {"recCountdown", SettingKind::Int, &t.recCountdown, 0, 10},

        // ── Geometry (unscaled logical px) ──
        {"compactH", SettingKind::Double, &t.compactHBase, 24.0, 80.0},
        {"hoverGrowW", SettingKind::Double, &t.hoverGrowWBase, 0.0, 48.0},
        {"hoverGrowH", SettingKind::Double, &t.hoverGrowHBase, 0.0, 24.0},
        {"notchFillet", SettingKind::Double, &t.notchFilletBase, 0.0, 28.0},
        {"compactRadius", SettingKind::Double, &t.compactRadiusBase, 4.0, 36.0},
        {"expandedRadius", SettingKind::Double, &t.expandedRadiusBase, 8.0, 48.0},
        {"osdW", SettingKind::Double, &t.osdWBase, 160.0, 520.0},
        {"osdH", SettingKind::Double, &t.osdHBase, 28.0, 96.0},
        {"notifW", SettingKind::Double, &t.notifWBase, 220.0, 600.0},
        {"notifH", SettingKind::Double, &t.notifHBase, 44.0, 120.0},
        {"stripH", SettingKind::Double, &t.stripHBase, 72.0, 140.0},
        {"dashTopH", SettingKind::Double, &t.dashTopHBase, 32.0, 72.0},
        {"pad", SettingKind::Double, &t.padBase, 6.0, 32.0},
        {"minWorkspaces", SettingKind::Int, &t.minWorkspacesVal, 1, 10},

        {"instantOsdW", SettingKind::Double, &t.instantOsdWBase, 140.0, 360.0},
        {"sinkOsdW", SettingKind::Double, &t.sinkOsdWBase, 160.0, 420.0},
        {"cpuProfileOsdW", SettingKind::Double, &t.cpuProfileOsdWBase, 180.0, 400.0},
        {"timerDoneOsdW", SettingKind::Double, &t.timerDoneOsdWBase, 180.0, 400.0},
        {"screenshotOsdW", SettingKind::Double, &t.screenshotOsdWBase, 200.0, 420.0},
        {"deviceOsdW", SettingKind::Double, &t.deviceOsdWBase, 180.0, 420.0},
        {"deviceOsdOpenW", SettingKind::Double, &t.deviceOsdOpenWBase, 220.0, 460.0},
        {"trackOsdW", SettingKind::Double, &t.trackOsdWBase, 220.0, 480.0},
        {"trackOsdH", SettingKind::Double, &t.trackOsdHBase, 48.0, 110.0},
        {"trackArtSize", SettingKind::Double, &t.trackArtSizeBase, 28.0, 80.0},
        {"recSavedW", SettingKind::Double, &t.recSavedWBase, 220.0, 460.0},
        {"recSavedH", SettingKind::Double, &t.recSavedHBase, 52.0, 110.0},

        // ── Motion & Timing ──
        {"reducedMotion", SettingKind::Bool, &t.reducedMotion},
        {"springK", SettingKind::Double, &t.springK, 1.0, 20.0},
        {"springDamp", SettingKind::Double, &t.springDamp, 0.1, 1.5},
        {"fadeInMs", SettingKind::Double, &t.fadeInMs, 10.0, 600.0},
        {"fadeOutMs", SettingKind::Double, &t.fadeOutMs, 10.0, 400.0},
        {"hoverFadeMs", SettingKind::Double, &t.hoverFadeMs, 10.0, 500.0},
        {"autoCollapseDelayMs", SettingKind::Double, &t.autoCollapseDelayMs, 50.0, 5000.0},

        {"osdMs", SettingKind::Double, &t.osdMs, 300.0, 10000.0},
        {"layoutOsdMs", SettingKind::Double, &t.layoutOsdMs, 300.0, 5000.0},
        {"instantOsdMs", SettingKind::Double, &t.instantOsdMs, 300.0, 6000.0},
        {"sinkOsdMs", SettingKind::Double, &t.sinkOsdMs, 400.0, 6000.0},
        {"cpuProfileOsdMs", SettingKind::Double, &t.cpuProfileOsdMs, 400.0, 6000.0},
        {"trackOsdMs", SettingKind::Double, &t.trackOsdMs, 600.0, 10000.0},
        {"screenshotOsdMs", SettingKind::Double, &t.screenshotOsdMs, 600.0, 10000.0},
        {"deviceOsdMs", SettingKind::Double, &t.deviceOsdMs, 600.0, 10000.0},
        {"deviceOpenOsdMs", SettingKind::Double, &t.deviceOpenOsdMs, 600.0, 12000.0},
        {"recSavedOsdMs", SettingKind::Double, &t.recSavedOsdMs, 600.0, 12000.0},
        {"notifMs", SettingKind::Double, &t.notifMs, 800.0, 15000.0},
        {"timerDoneOsdMs", SettingKind::Double, &t.timerDoneOsdMs, 1000.0, 30000.0},
        {"mediaPauseGraceMs", SettingKind::Double, &t.mediaPauseGraceMs, 0.0, 120000.0},
        {"ipcDoneClearMs", SettingKind::Double, &t.ipcDoneClearMs, 500.0, 30000.0},

        // ── Service Tuning ──
        {"thermalTempThreshold", SettingKind::Int, &t.thermalTempThreshold, 40, 110},
        {"thermalCritTemp", SettingKind::Int, &t.thermalCritTemp, 50, 120},
        {"memAlertThreshold", SettingKind::Double, &t.memAlertThreshold, 0.50, 0.99},
        {"memCritThreshold", SettingKind::Double, &t.memCritThreshold, 0.55, 0.99},
        {"sysInfoPollMs", SettingKind::Int, &t.sysInfoPollMs, 500, 30000},
        {"capsPollMs", SettingKind::Int, &t.capsPollMs, 100, 2000},

        {"volumeStep", SettingKind::Double, &t.volumeStep, 0.01, 0.25},
        {"wheelVolumeStep", SettingKind::Double, &t.wheelVolumeStep, 0.01, 0.25},
        {"spectrumFramerate", SettingKind::Int, &t.spectrumFramerate, 5, 60},
        {"spectrumNoiseReduction", SettingKind::Int, &t.spectrumNoiseReduction, 0, 100},
        {"spectrumPower", SettingKind::Double, &t.spectrumPower, 0.5, 3.0},

        {"nightTemp", SettingKind::Int, &t.nightTemp, 1500, 6500},
        {"recFps", SettingKind::Int, &t.recFps, 15, 240},
        {"recBitrateKbps", SettingKind::Int, &t.recBitrateKbps, 1000, 200000},
        {"recCodec", SettingKind::String, &t.recCodec},
        {"recAudioDesktop", SettingKind::Bool, &t.recAudioDesktop},
        {"recAudioMic", SettingKind::Bool, &t.recAudioMic},
        {"recShowCursor", SettingKind::Bool, &t.recShowCursor},

        {"glowWidthPx", SettingKind::Float, &t.glowWidthPx, 0.5, 6.0},
        {"glowOpacityCompact", SettingKind::Float, &t.glowOpacityCompact, 0.0, 1.0},
        {"glowOpacityOsd", SettingKind::Float, &t.glowOpacityOsd, 0.0, 1.0},
        {"dockOrder", SettingKind::StringList, &t.dockOrder},

        // ── Palette Colors ──
        {"colorBg", SettingKind::Color, &Theme::bg},
        {"colorSurface", SettingKind::Color, &Theme::surface},
        {"colorText", SettingKind::Color, &Theme::text},
        {"colorText2", SettingKind::Color, &Theme::text2},
        {"colorText3", SettingKind::Color, &Theme::text3},
        {"colorCard", SettingKind::Color, &Theme::card},
        {"colorCardHover", SettingKind::Color, &Theme::cardHover},
        {"colorBlue", SettingKind::Color, &Theme::blue},
        {"colorGreen", SettingKind::Color, &Theme::green},
        {"colorOrange", SettingKind::Color, &Theme::orange},
        {"colorYellow", SettingKind::Color, &Theme::yellow},
        {"colorRed", SettingKind::Color, &Theme::red},
        {"colorPurple", SettingKind::Color, &Theme::purple},
        {"colorTeal", SettingKind::Color, &Theme::teal},
        {"colorMint", SettingKind::Color, &Theme::mint},
    };
    return kDescs;
}

static const SettingDesc* findDesc(const std::string& key) {
    for (const auto& d : settingDescriptors()) {
        if (key == d.key) return &d;
    }
    return nullptr;
}

static void applyJsonValue(const SettingDesc& d, const json& val) {
    switch (d.kind) {
        case SettingKind::Bool:
            if (val.is_boolean()) *static_cast<bool*>(d.ptr) = val.get<bool>();
            break;
        case SettingKind::Int:
            if (val.is_number()) {
                int v = static_cast<int>(std::lround(val.get<double>()));
                *static_cast<int*>(d.ptr) = std::clamp(v, static_cast<int>(d.minVal), static_cast<int>(d.maxVal));
            }
            break;
        case SettingKind::Double:
            if (val.is_number()) {
                *static_cast<double*>(d.ptr) = std::clamp(val.get<double>(), d.minVal, d.maxVal);
            }
            break;
        case SettingKind::Float:
            if (val.is_number()) {
                *static_cast<float*>(d.ptr) = static_cast<float>(std::clamp(val.get<double>(), d.minVal, d.maxVal));
            }
            break;
        case SettingKind::String:
            if (val.is_string()) {
                std::string s = val.get<std::string>();
                if (!s.empty()) *static_cast<std::string*>(d.ptr) = std::move(s);
            }
            break;
        case SettingKind::Color:
            if (val.is_string()) {
                Color c;
                if (parseHexColor(val.get<std::string>(), c)) {
                    *static_cast<Color*>(d.ptr) = c;
                }
            }
            break;
        case SettingKind::StringList:
            if (val.is_array()) {
                std::vector<std::string> list;
                for (const auto& el : val) {
                    if (el.is_string() && !el.get<std::string>().empty()) {
                        list.push_back(el.get<std::string>());
                    }
                }
                if (!list.empty()) *static_cast<std::vector<std::string>*>(d.ptr) = std::move(list);
            }
            break;
    }
}

static json readJsonValue(const SettingDesc& d) {
    switch (d.kind) {
        case SettingKind::Bool: return *static_cast<const bool*>(d.ptr);
        case SettingKind::Int: return *static_cast<const int*>(d.ptr);
        case SettingKind::Double: return *static_cast<const double*>(d.ptr);
        case SettingKind::Float: return static_cast<double>(*static_cast<const float*>(d.ptr));
        case SettingKind::String: return *static_cast<const std::string*>(d.ptr);
        case SettingKind::Color: return formatHexColor(*static_cast<const Color*>(d.ptr));
        case SettingKind::StringList: return *static_cast<const std::vector<std::string>*>(d.ptr);
    }
    return nullptr;
}

static void resetThemeToDefaults() {
    uint64_t rev = Theme::instance().configRevision;
    Theme::instance() = Theme{};
    Theme::instance().configRevision = rev;

    Theme::bg = Color::hex(0x000000, 1.0f);
    Theme::surface = Color::rgba(1.0f, 1.0f, 1.0f, 0.06f);
    Theme::text = Color::hex(0xFFFFFF, 1.0f);
    Theme::text2 = Color::rgba(1.0f, 1.0f, 1.0f, 0.65f);
    Theme::text3 = Color::rgba(1.0f, 1.0f, 1.0f, 0.35f);
    Theme::card = Color::rgba(1.0f, 1.0f, 1.0f, 0.08f);
    Theme::cardHover = Color::rgba(1.0f, 1.0f, 1.0f, 0.13f);
    Theme::blue = Color::hex(0x0A84FF, 1.0f);
    Theme::green = Color::hex(0x30D158, 1.0f);
    Theme::orange = Color::hex(0xFF9F0A, 1.0f);
    Theme::yellow = Color::hex(0xFFD60A, 1.0f);
    Theme::red = Color::hex(0xFF453A, 1.0f);
    Theme::purple = Color::hex(0xBF5AF2, 1.0f);
    Theme::teal = Color::hex(0x64D2FF, 1.0f);
    Theme::mint = Color::hex(0x42D9A7, 1.0f);
}

} // namespace

PrefsService::~PrefsService() {
    shutdown();
}

void PrefsService::init(EventLoop* loop) {
    loop_ = loop;
    homeDir_ = envOr("HOME", "/tmp");
    xdgConfigHome_ = envOr("XDG_CONFIG_HOME", homeDir_ + "/.config");
    xdgStateHome_ = envOr("XDG_STATE_HOME", homeDir_ + "/.local/state");
    xdgDataHome_ = envOr("XDG_DATA_HOME", homeDir_ + "/.local/share");
    xdgCacheHome_ = envOr("XDG_CACHE_HOME", homeDir_ + "/.cache");
    configDir_ = xdgConfigHome_ + "/dynamic-notch";
    stateDir_ = xdgStateHome_ + "/dynamic-notch";

    loadPreferences();
    if (loop_) {
        startWatcher();
    }
}

void PrefsService::shutdown() {
    if (inotifyFd_ >= 0) {
        if (loop_) loop_->removeFd(inotifyFd_);
        if (watchWd_ >= 0) {
            inotify_rm_watch(inotifyFd_, watchWd_);
            watchWd_ = -1;
        }
        close(inotifyFd_);
        inotifyFd_ = -1;
    }
    loop_ = nullptr;
}

void PrefsService::startWatcher() {
    std::error_code ec;
    fs::create_directories(configDir_, ec);
    inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotifyFd_ < 0) return;

    watchWd_ = inotify_add_watch(inotifyFd_, configDir_.c_str(),
                                 IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE);
    if (watchWd_ < 0) {
        close(inotifyFd_);
        inotifyFd_ = -1;
        return;
    }
    loop_->addFd(inotifyFd_, POLLIN, [this](short revents) {
        handleInotify(revents);
    });
}

void PrefsService::handleInotify(short revents) {
    if (revents & (POLLERR | POLLHUP)) {
        shutdown();
        return;
    }
    alignas(struct inotify_event) char buf[4096];
    bool prefsChanged = false;
    for (;;) {
        ssize_t n = read(inotifyFd_, buf, sizeof(buf));
        if (n <= 0) break;
        ssize_t offset = 0;
        while (offset < n) {
            const auto* ev = reinterpret_cast<const struct inotify_event*>(buf + offset);
            if (ev->len > 0 &&
                (std::strcmp(ev->name, "preferences.json") == 0 ||
                 std::strcmp(ev->name, "native.json") == 0)) {
                prefsChanged = true;
            }
            offset += static_cast<ssize_t>(sizeof(struct inotify_event) + ev->len);
        }
    }
    if (prefsChanged) {
        if (suppressWatchOnce_) {
            suppressWatchOnce_ = false;
            return;
        }
        loadPreferences();
        if (onPreferencesReloaded) onPreferencesReloaded();
    }
}

bool PrefsService::readFileToString(const std::string& path, std::string& out) {
    std::ifstream f(path);
    if (!f.is_open()) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool PrefsService::writeAtomicFile(const std::string& path, const std::string& content) {
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::string tmp = path + ".tmp." + std::to_string(getpid());
    {
        std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
        if (!f.is_open()) return false;
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!f.good()) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

void PrefsService::applyJsonOverlay(const std::string& path) {
    std::string text;
    if (!readFileToString(path, text) || text.empty()) return;
    try {
        auto j = json::parse(text);
        if (!j.is_object()) return;
        for (const auto& d : settingDescriptors()) {
            if (j.contains(d.key)) {
                applyJsonValue(d, j[d.key]);
            }
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "PrefsService: failed to parse %s: %s\n", path.c_str(), e.what());
    }
}

void PrefsService::loadPreferences() {
    resetThemeToDefaults();
    applyJsonOverlay(configDir_ + "/preferences.json");
    applyJsonOverlay(nativeConfigPath());
    Theme::instance().configRevision++;
}

bool PrefsService::setRuntimeKey(const std::string& key, const std::string& valueStr,
                                 bool persist, std::string& outMsg) {
    const SettingDesc* d = findDesc(key);
    if (!d) {
        outMsg = "Unknown setting: " + key;
        return false;
    }

    json jVal;
    try {
        switch (d->kind) {
            case SettingKind::Bool: {
                bool b = false;
                if (!parseBoolStr(valueStr, b)) {
                    outMsg = "Invalid bool for " + key + ": " + valueStr;
                    return false;
                }
                jVal = b;
                break;
            }
            case SettingKind::Int: {
                int v = std::stoi(valueStr);
                jVal = std::clamp(v, static_cast<int>(d->minVal), static_cast<int>(d->maxVal));
                break;
            }
            case SettingKind::Double: {
                double v = std::stod(valueStr);
                jVal = std::clamp(v, d->minVal, d->maxVal);
                break;
            }
            case SettingKind::Float: {
                double v = std::stod(valueStr);
                jVal = std::clamp(v, d->minVal, d->maxVal);
                break;
            }
            case SettingKind::String:
                jVal = valueStr;
                break;
            case SettingKind::Color: {
                Color c;
                if (!parseHexColor(valueStr, c)) {
                    outMsg = "Invalid hex color for " + key + " (expected #RRGGBB or #RRGGBBAA)";
                    return false;
                }
                jVal = formatHexColor(c);
                break;
            }
            case SettingKind::StringList: {
                json arr = json::array();
                std::istringstream ss(valueStr);
                std::string tok;
                while (std::getline(ss, tok, ',')) {
                    while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.front()))) tok.erase(tok.begin());
                    while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.back()))) tok.pop_back();
                    if (!tok.empty()) arr.push_back(tok);
                }
                if (arr.empty()) {
                    outMsg = "Empty list for " + key;
                    return false;
                }
                jVal = std::move(arr);
                break;
            }
        }
    } catch (...) {
        outMsg = "Failed to parse value for " + key + ": " + valueStr;
        return false;
    }

    applyJsonValue(*d, jVal);
    Theme::instance().configRevision++;

    if (persist) {
        json overlay = json::object();
        std::string existing;
        if (readFileToString(nativeConfigPath(), existing) && !existing.empty()) {
            try {
                auto parsed = json::parse(existing);
                if (parsed.is_object()) overlay = std::move(parsed);
            } catch (...) {}
        }
        overlay[key] = jVal;
        suppressWatchOnce_ = true;
        writeAtomicFile(nativeConfigPath(), overlay.dump(2) + "\n");
    }

    if (onPreferencesReloaded) onPreferencesReloaded();
    std::string cur;
    getRuntimeKey(key, cur);
    outMsg = key + " = " + cur;
    return true;
}

bool PrefsService::getRuntimeKey(const std::string& key, std::string& outVal) const {
    const SettingDesc* d = findDesc(key);
    if (!d) return false;
    json v = readJsonValue(*d);
    outVal = v.is_string() ? v.get<std::string>() : v.dump();
    return true;
}

std::string PrefsService::dumpRuntimeConfigJson() const {
    json out = json::object();
    for (const auto& d : settingDescriptors()) {
        out[d.key] = readJsonValue(d);
    }
    return out.dump(2);
}

bool PrefsService::writeDefaultNativeConfig() const {
    return writeAtomicFile(nativeConfigPath(), dumpRuntimeConfigJson() + "\n");
}

bool PrefsService::resetNativeConfig() {
    std::error_code ec;
    suppressWatchOnce_ = true;
    fs::remove(nativeConfigPath(), ec);
    loadPreferences();
    if (onPreferencesReloaded) onPreferencesReloaded();
    return true;
}

std::vector<std::string> PrefsService::loadPins() const {
    std::vector<std::string> res;
    std::string text;
    if (!readFileToString(configDir_ + "/pins.json", text) || text.empty()) return res;
    try {
        auto j = json::parse(text);
        if (j.is_array()) {
            for (const auto& item : j) {
                if (item.is_string()) res.push_back(item.get<std::string>());
            }
        }
    } catch (...) {}
    return res;
}

void PrefsService::savePins(const std::vector<std::string>& pins) const {
    json j = pins;
    writeAtomicFile(configDir_ + "/pins.json", j.dump());
}

std::vector<std::string> PrefsService::loadHiddenApps() const {
    std::vector<std::string> res;
    std::string text;
    if (!readFileToString(configDir_ + "/hidden-apps.json", text) || text.empty()) return res;
    try {
        auto j = json::parse(text);
        if (j.is_array()) {
            for (const auto& item : j) {
                if (item.is_string()) res.push_back(item.get<std::string>());
            }
        }
    } catch (...) {}
    return res;
}

void PrefsService::saveHiddenApps(const std::vector<std::string>& hidden) const {
    json j = hidden;
    writeAtomicFile(configDir_ + "/hidden-apps.json", j.dump());
}

std::unordered_map<std::string, int> PrefsService::loadUsage() const {
    std::unordered_map<std::string, int> res;
    std::string text;
    if (!readFileToString(stateDir_ + "/launcher-usage.json", text) || text.empty()) return res;
    try {
        auto j = json::parse(text);
        if (j.is_object()) {
            for (auto it = j.begin(); it != j.end(); ++it) {
                if (it.value().is_number_integer()) {
                    res[it.key()] = it.value().get<int>();
                }
            }
        }
    } catch (...) {}
    return res;
}

void PrefsService::saveUsage(const std::unordered_map<std::string, int>& usage) const {
    json j = usage;
    writeAtomicFile(stateDir_ + "/launcher-usage.json", j.dump());
}

} // namespace dn
