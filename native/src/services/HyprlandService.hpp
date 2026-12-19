#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dn {

struct MonitorInfo {
    std::string name;
    int id = 0;
    int activeWorkspaceId = 1;
    bool focused = false;
    bool hasFullscreen = false;
};

// Direct Hyprland UNIX socket client (.socket.sock for JSON queries & dispatch,
// .socket2.sock registered on EventLoop for zero-polling event-driven updates).
class HyprlandService {
public:
    ~HyprlandService();

    bool init(EventLoop& loop);
    void shutdown();

    bool isConnected() const { return eventFd_ >= 0; }

    // Queries
    int activeWorkspaceForMonitor(const std::string& monitorName) const;
    bool isWorkspaceOccupied(int wsId) const;
    bool isMonitorFocused(const std::string& monitorName) const;
    bool isGameActiveOnMonitor(const std::string& monitorName) const;

    const std::string& focusedMonitor() const { return focusedMonitor_; }
    const std::string& kbShortCode() const { return kbShortCode_; }
    const std::string& kbLayoutName() const { return kbLayoutName_; }
    const std::string& submap() const { return submap_; }
    bool capsLock() const { return capsLock_; }

    // Commands
    void switchWorkspace(int wsId);
    void nextKeyboardLayout();
    void resetSubmap();
    void dispatchKeyword(const std::string& key, const std::string& value);
    std::string getOptionJson(const std::string& key) const;
    void syncCapsTimer();

    // Callbacks
    std::function<void()> onChanged;
    std::function<void()> onLayoutChanged;
    std::function<void(const std::string&)> onSubmapChanged;
    std::function<void(bool)> onCapsLockChanged;

private:
    bool connectEventSocket();
    void handleEventReadable(short revents);
    void processEventLine(const std::string& line, bool& needStateRefresh);
    std::string sendRequest(const std::string& req) const;
    void refreshAll();
    void refreshMonitorsAndWorkspaces();
    void refreshActiveWindow();
    void refreshKeyboardLayout();
    void scanCapsLeds();
    void pollCapsLock();
    static std::string shortCodeFromLayout(const std::string& layoutName);

    EventLoop* loop_ = nullptr;
    std::string cmdSocketPath_;
    std::string eventSocketPath_;
    int eventFd_ = -1;
    std::string eventBuf_;

    std::unordered_map<std::string, MonitorInfo> monitors_;
    std::unordered_set<int> occupiedWorkspaces_;
    std::string focusedMonitor_;
    int focusedWorkspaceId_ = 1;

    // Active window state for fullscreen/game detection (matches Island.qml)
    std::string activeWinClass_;
    std::string activeWinInitialClass_;
    std::string activeWinMonitor_;
    bool activeWinFullscreen_ = false;
    bool activeWinGameTag_ = false;

    // Keyboard layout, submap & Caps Lock state
    std::string mainKbName_;
    std::string kbLayoutName_ = "English (US)";
    std::string kbShortCode_ = "EN";
    std::string submap_;
    bool capsLock_ = false;
    bool capsPrimed_ = false;
    std::vector<std::string> capsLedPaths_;
    uint64_t capsTimerId_ = 0;
    int activeCapsPollMs_ = 0;
};

} // namespace dn
