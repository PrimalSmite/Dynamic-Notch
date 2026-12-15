#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

// XDG-aware configuration and persistence compatible with the QML shell:
//   ${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/preferences.json  (shared with QML)
//   ${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/native.json       (optional live runtime overlay)
//   ${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/pins.json
//   ${XDG_CONFIG_HOME:-~/.config}/dynamic-notch/hidden-apps.json
//   ${XDG_STATE_HOME:-~/.local/state}/dynamic-notch/launcher-usage.json
class PrefsService {
public:
    ~PrefsService();

    void init(EventLoop* loop = nullptr);
    void shutdown();

    const std::string& homeDir() const { return homeDir_; }
    const std::string& xdgConfigHome() const { return xdgConfigHome_; }
    const std::string& xdgStateHome() const { return xdgStateHome_; }
    const std::string& xdgDataHome() const { return xdgDataHome_; }
    const std::string& xdgCacheHome() const { return xdgCacheHome_; }
    const std::string& configDir() const { return configDir_; }
    const std::string& stateDir() const { return stateDir_; }
    std::string nativeConfigPath() const { return configDir_ + "/native.json"; }

    // Reload defaults -> preferences.json -> native.json
    void loadPreferences();

    // Live runtime mutation & inspection (used by IPC `set`, `get`, `dumpConfig`, `writeDefaultConfig`, `resetConfig`)
    bool setRuntimeKey(const std::string& key, const std::string& valueStr, bool persist, std::string& outMsg);
    bool getRuntimeKey(const std::string& key, std::string& outVal) const;
    std::string dumpRuntimeConfigJson() const;
    bool writeDefaultNativeConfig() const;
    bool resetNativeConfig();

    std::vector<std::string> loadPins() const;
    void savePins(const std::vector<std::string>& pins) const;

    std::vector<std::string> loadHiddenApps() const;
    void saveHiddenApps(const std::vector<std::string>& hidden) const;

    std::unordered_map<std::string, int> loadUsage() const;
    void saveUsage(const std::unordered_map<std::string, int>& usage) const;

    // Invoked whenever preferences.json or native.json changes on disk (or via setRuntimeKey)
    std::function<void()> onPreferencesReloaded;

private:
    void startWatcher();
    void handleInotify(short revents);
    void applyJsonOverlay(const std::string& path);
    static bool writeAtomicFile(const std::string& path, const std::string& content);
    static bool readFileToString(const std::string& path, std::string& out);

    EventLoop* loop_ = nullptr;
    int inotifyFd_ = -1;
    int watchWd_ = -1;
    bool suppressWatchOnce_ = false;

    std::string homeDir_;
    std::string xdgConfigHome_;
    std::string xdgStateHome_;
    std::string xdgDataHome_;
    std::string xdgCacheHome_;
    std::string configDir_;
    std::string stateDir_;
};

} // namespace dn
