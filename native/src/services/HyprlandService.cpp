#include "HyprlandService.hpp"
#include "../core/Theme.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace dn {

static std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

HyprlandService::~HyprlandService() {
    shutdown();
}

void HyprlandService::shutdown() {
    if (loop_ && capsTimerId_) {
        loop_->cancelTimer(capsTimerId_);
        capsTimerId_ = 0;
    }
    if (eventFd_ >= 0) {
        if (loop_) loop_->removeFd(eventFd_);
        close(eventFd_);
        eventFd_ = -1;
    }
}

bool HyprlandService::init(EventLoop& loop) {
    loop_ = &loop;
    const char* sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
    const char* run = std::getenv("XDG_RUNTIME_DIR");
    if (!sig || !sig[0]) {
        std::fprintf(stderr, "HyprlandService: HYPRLAND_INSTANCE_SIGNATURE not set\n");
        scanCapsLeds();
        syncCapsTimer();
        return false;
    }

    std::string base = (run && run[0])
                           ? (std::string(run) + "/hypr/" + sig)
                           : (std::string("/tmp/hypr/") + sig);
    cmdSocketPath_ = base + "/.socket.sock";
    eventSocketPath_ = base + "/.socket2.sock";

    refreshAll();
    dispatchKeyword("misc:disable_splash_rendering", "true");
    connectEventSocket();
    scanCapsLeds();
    syncCapsTimer();
    return true;
}

bool HyprlandService::connectEventSocket() {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, eventSocketPath_.c_str(), sizeof(addr.sun_path) - 1);

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 && errno != EINPROGRESS) {
        close(fd);
        return false;
    }

    eventFd_ = fd;
    loop_->addFd(eventFd_, POLLIN, [this](short revents) {
        handleEventReadable(revents);
    });
    return true;
}

std::string HyprlandService::sendRequest(const std::string& req) const {
    if (cmdSocketPath_.empty()) return {};

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return {};

    struct timeval tv {0, 250000}; // 250ms timeout
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, cmdSocketPath_.c_str(), sizeof(addr.sun_path) - 1);

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        close(fd);
        return {};
    }

    ssize_t w = write(fd, req.data(), req.size());
    (void)w;

    std::string out;
    char buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n > 0) out.append(buf, static_cast<size_t>(n));
        else break;
    }
    close(fd);
    return out;
}

void HyprlandService::handleEventReadable(short revents) {
    if (revents & (POLLERR | POLLHUP)) {
        shutdown();
        return;
    }
    char buf[4096];
    for (;;) {
        ssize_t n = read(eventFd_, buf, sizeof(buf));
        if (n > 0) {
            eventBuf_.append(buf, static_cast<size_t>(n));
        } else {
            if (n == 0) shutdown();
            break;
        }
    }

    bool needStateRefresh = false;
    size_t pos = 0;
    while ((pos = eventBuf_.find('\n')) != std::string::npos) {
        std::string line = eventBuf_.substr(0, pos);
        eventBuf_.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) processEventLine(line, needStateRefresh);
    }
    if (needStateRefresh) {
        refreshMonitorsAndWorkspaces();
        refreshActiveWindow();
        if (onChanged) onChanged();
    }
}

void HyprlandService::processEventLine(const std::string& line, bool& needStateRefresh) {
    auto sep = line.find(">>");
    if (sep == std::string::npos) return;
    std::string ev = line.substr(0, sep);
    std::string data = line.substr(sep + 2);

    if (ev == "workspace" || ev == "workspacev2" || ev == "focusedmon" || ev == "focusedmonv2" ||
        ev == "createworkspace" || ev == "destroyworkspace" || ev == "moveworkspace" ||
        ev == "openwindow" || ev == "closewindow" || ev == "movewindow" ||
        ev == "fullscreen" || ev == "activewindow" || ev == "activewindowv2" ||
        ev == "monitoradded" || ev == "monitorremoved") {
        needStateRefresh = true;
    } else if (ev == "activelayout") {
        // Format: KEYBOARD_NAME,LAYOUT_NAME
        auto comma = data.find(',');
        if (comma != std::string::npos) {
            std::string kbName = data.substr(0, comma);
            std::string layout = data.substr(comma + 1);
            if (!layout.empty()) {
                if (mainKbName_.empty() || kbName == mainKbName_) {
                    bool changed = (layout != kbLayoutName_);
                    kbLayoutName_ = layout;
                    kbShortCode_ = shortCodeFromLayout(layout);
                    if (changed && onLayoutChanged) onLayoutChanged();
                    if (onChanged) onChanged();
                }
            }
        }
    } else if (ev == "submap") {
        std::string next = data;
        while (!next.empty() && (next.back() == ' ' || next.back() == '\t')) next.pop_back();
        if (next != submap_) {
            submap_ = next;
            if (onSubmapChanged) onSubmapChanged(submap_);
            if (onChanged) onChanged();
        }
    }
}

void HyprlandService::refreshAll() {
    refreshMonitorsAndWorkspaces();
    refreshActiveWindow();
    refreshKeyboardLayout();
}

void HyprlandService::refreshMonitorsAndWorkspaces() {
    std::string monJson = sendRequest("j/monitors");
    if (!monJson.empty()) {
        try {
            auto arr = nlohmann::json::parse(monJson);
            if (arr.is_array()) {
                monitors_.clear();
                for (const auto& m : arr) {
                    MonitorInfo info;
                    info.name = m.value("name", "");
                    info.id = m.value("id", 0);
                    info.focused = m.value("focused", false);
                    if (m.contains("activeWorkspace") && m["activeWorkspace"].is_object()) {
                        info.activeWorkspaceId = m["activeWorkspace"].value("id", 1);
                    }
                    if (info.focused) {
                        focusedMonitor_ = info.name;
                        focusedWorkspaceId_ = info.activeWorkspaceId;
                    }
                    if (!info.name.empty()) {
                        monitors_[info.name] = info;
                    }
                }
            }
        } catch (...) {}
    }

    std::string wsJson = sendRequest("j/workspaces");
    if (!wsJson.empty()) {
        try {
            auto arr = nlohmann::json::parse(wsJson);
            if (arr.is_array()) {
                occupiedWorkspaces_.clear();
                for (const auto& ws : arr) {
                    int id = ws.value("id", 0);
                    int windows = ws.value("windows", 0);
                    bool hasFs = ws.value("hasfullscreen", false);
                    std::string mon = ws.value("monitor", "");
                    if (id > 0 && windows > 0) {
                        occupiedWorkspaces_.insert(id);
                    }
                    auto mit = monitors_.find(mon);
                    if (mit != monitors_.end() && mit->second.activeWorkspaceId == id) {
                        mit->second.hasFullscreen = hasFs;
                    }
                }
            }
        } catch (...) {}
    }
}

void HyprlandService::refreshActiveWindow() {
    activeWinClass_.clear();
    activeWinInitialClass_.clear();
    activeWinMonitor_.clear();
    activeWinFullscreen_ = false;
    activeWinGameTag_ = false;

    std::string winJson = sendRequest("j/activewindow");
    if (winJson.empty()) return;
    try {
        auto j = nlohmann::json::parse(winJson);
        if (!j.is_object() || j.empty()) return;
        activeWinClass_ = toLowerAscii(j.value("class", ""));
        activeWinInitialClass_ = toLowerAscii(j.value("initialClass", ""));
        int monId = j.value("monitor", -1);
        for (const auto& [name, info] : monitors_) {
            if (info.id == monId) {
                activeWinMonitor_ = name;
                break;
            }
        }
        int fs = j.value("fullscreen", 0);
        int fsClient = j.value("fullscreenClient", 0);
        activeWinFullscreen_ = (fs != 0 || fsClient != 0);
        if (j.contains("tags") && j["tags"].is_array()) {
            for (const auto& t : j["tags"]) {
                if (t.is_string() && t.get<std::string>() == "game") {
                    activeWinGameTag_ = true;
                    break;
                }
            }
        }
    } catch (...) {}
}

void HyprlandService::refreshKeyboardLayout() {
    std::string devJson = sendRequest("j/devices");
    if (devJson.empty()) return;
    try {
        auto j = nlohmann::json::parse(devJson);
        if (!j.is_object() || !j.contains("keyboards") || !j["keyboards"].is_array()) return;
        for (const auto& kb : j["keyboards"]) {
            if (kb.value("main", false)) {
                mainKbName_ = kb.value("name", "");
                std::string km = kb.value("active_keymap", "");
                if (!km.empty()) {
                    kbLayoutName_ = km;
                    kbShortCode_ = shortCodeFromLayout(km);
                }
                return;
            }
        }
        if (!j["keyboards"].empty()) {
            const auto& kb = j["keyboards"][0];
            mainKbName_ = kb.value("name", "");
            std::string km = kb.value("active_keymap", "");
            if (!km.empty()) {
                kbLayoutName_ = km;
                kbShortCode_ = shortCodeFromLayout(km);
            }
        }
    } catch (...) {}
}

std::string HyprlandService::shortCodeFromLayout(const std::string& layoutName) {
    std::string low = toLowerAscii(layoutName);
    if (low.find("russian") != std::string::npos) return "RU";
    if (low.find("english") != std::string::npos) return "EN";
    if (low.find("german") != std::string::npos) return "DE";
    if (low.find("french") != std::string::npos) return "FR";
    if (low.find("spanish") != std::string::npos) return "ES";
    if (low.find("ukrainian") != std::string::npos) return "UA";
    if (low.find("japanese") != std::string::npos) return "JP";
    if (low.find("korean") != std::string::npos) return "KR";
    if (low.find("polish") != std::string::npos) return "PL";
    if (layoutName.size() >= 2) {
        std::string code = layoutName.substr(0, 2);
        std::transform(code.begin(), code.end(), code.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return code;
    }
    return "EN";
}

int HyprlandService::activeWorkspaceForMonitor(const std::string& monitorName) const {
    auto it = monitors_.find(monitorName);
    if (it != monitors_.end()) return it->second.activeWorkspaceId;
    return focusedWorkspaceId_;
}

bool HyprlandService::isWorkspaceOccupied(int wsId) const {
    return occupiedWorkspaces_.count(wsId) > 0;
}

bool HyprlandService::isMonitorFocused(const std::string& monitorName) const {
    if (focusedMonitor_.empty() || monitorName.empty()) return true;
    return focusedMonitor_ == monitorName;
}

bool HyprlandService::isGameActiveOnMonitor(const std::string& monitorName) const {
    auto it = monitors_.find(monitorName);
    if (it != monitors_.end() && it->second.hasFullscreen) return true;

    bool sameMon = activeWinMonitor_.empty() || monitorName.empty() || activeWinMonitor_ == monitorName;
    if (!sameMon) return false;

    if (activeWinFullscreen_ || activeWinGameTag_) return true;
    const auto& cls = activeWinClass_;
    const auto& icls = activeWinInitialClass_;
    if (cls.rfind("steam_app_", 0) == 0 || icls.rfind("steam_app_", 0) == 0 ||
        cls == "gamescope" || icls == "gamescope" ||
        cls.rfind("heroic", 0) == 0 || cls.rfind("lutris", 0) == 0 ||
        cls.find(".exe") != std::string::npos || icls.find(".exe") != std::string::npos) {
        return true;
    }
    return false;
}

void HyprlandService::switchWorkspace(int wsId) {
    if (wsId < 1) return;
    sendRequest("dispatch workspace " + std::to_string(wsId));
}

void HyprlandService::nextKeyboardLayout() {
    std::string target = mainKbName_.empty() ? "all" : mainKbName_;
    sendRequest("switchxkblayout " + target + " next");
}

void HyprlandService::resetSubmap() {
    sendRequest("dispatch submap reset");
}

void HyprlandService::dispatchKeyword(const std::string& key, const std::string& value) {
    sendRequest("keyword " + key + " " + value);
}

std::string HyprlandService::getOptionJson(const std::string& key) const {
    return sendRequest("j/getoption " + key);
}

void HyprlandService::scanCapsLeds() {
    capsLedPaths_.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory("/sys/class/leds", ec)) return;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/leds", ec)) {
        std::string name = entry.path().filename().string();
        if (name.size() >= 10 && name.compare(name.size() - 10, 10, "::capslock") == 0) {
            std::string br = entry.path().string() + "/brightness";
            if (access(br.c_str(), R_OK) == 0) {
                capsLedPaths_.push_back(br);
            }
        }
    }
}

void HyprlandService::pollCapsLock() {
    if (capsLedPaths_.empty()) {
        scanCapsLeds();
        if (capsLedPaths_.empty()) return;
    }
    bool lit = false;
    bool anyFailed = false;
    for (const auto& path : capsLedPaths_) {
        int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            anyFailed = true;
            continue;
        }
        char buf[16];
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n > 0) {
            buf[n] = '\0';
            if (std::atoi(buf) > 0) lit = true;
        }
    }
    if (anyFailed) scanCapsLeds();

    if (!capsPrimed_) {
        capsPrimed_ = true;
        capsLock_ = lit;
        return;
    }
    if (lit != capsLock_) {
        capsLock_ = lit;
        if (onCapsLockChanged) onCapsLockChanged(capsLock_);
        if (onChanged) onChanged();
    }
}

void HyprlandService::syncCapsTimer() {
    if (!loop_) return;
    const auto& T = Theme::instance();
    bool need = T.liveCapsLock;
    int pollMs = std::clamp(T.capsPollMs, 100, 2000);
    if (need && (capsTimerId_ == 0 || activeCapsPollMs_ != pollMs)) {
        if (capsTimerId_ != 0) {
            loop_->cancelTimer(capsTimerId_);
            capsTimerId_ = 0;
        }
        if (capsLedPaths_.empty()) scanCapsLeds();
        pollCapsLock();
        if (!capsLedPaths_.empty()) {
            activeCapsPollMs_ = pollMs;
            capsTimerId_ = loop_->addTimer(pollMs, true, [this]() {
                pollCapsLock();
            });
        }
    } else if (!need && capsTimerId_ != 0) {
        loop_->cancelTimer(capsTimerId_);
        capsTimerId_ = 0;
        activeCapsPollMs_ = 0;
    }
}

} // namespace dn
