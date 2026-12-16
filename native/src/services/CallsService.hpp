#pragma once

#include "../core/EventLoop.hpp"
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace dn {

// Discord / Vencord Call LA & ILA state tracker and Unix-socket action bridge.
// 1:1 port of services/Calls.qml with native AF_UNIX socket client & async avatar fetch.
// Zero idle CPU: duration timer runs only while a call is active.
class CallsService {
public:
    ~CallsService();

    void init(EventLoop& loop);
    void shutdown();

    // State: "idle" | "ringing" | "active"
    const std::string& state() const { return state_; }
    bool active() const { return state_ != "idle"; }
    bool ringing() const { return state_ == "ringing"; }
    bool inCall() const { return state_ == "active"; }

    const std::string& callId() const { return callId_; }
    const std::string& app() const { return app_; }
    const std::string& caller() const { return caller_; }
    const std::string& subtitle() const { return subtitle_; }
    const std::string& avatarUrl() const { return avatar_; }
    const std::string& avatarLocalPath() const { return avatarLocalPath_; }
    bool muted() const { return muted_; }
    bool deafened() const { return deafened_; }
    bool ilaDismissed() const { return ilaDismissed_; }
    int elapsedSec() const { return elapsedSec_; }
    std::string elapsedText() const;

    // External IPC state updates (matches IslandIpc.qml)
    void incoming(const std::string& id, const std::string& callerName,
                  const std::string& appName = "Discord",
                  const std::string& avatarUrl = "",
                  const std::string& subText = "");
    void setActive(const std::string& id, const std::string& callerName,
                   const std::string& appName = "Discord",
                   const std::string& avatarUrl = "",
                   const std::string& subText = "",
                   int isMuted = -1, int isDeafened = -1);
    void updateState(const std::string& id, bool isMuted, bool isDeafened,
                     const std::string& callerName = "",
                     const std::string& subText = "");
    void end(const std::string& id = "");

    // User actions (sent to Vencord/external bridge over $XDG_RUNTIME_DIR/dynamic-notch-calls.sock)
    void minimizeIla();
    void expandIla();
    void accept();
    void decline();
    void hangup();
    void toggleMute();
    void toggleDeafen();
    void focusApp();

    static std::string formatDuration(int sec);

    std::function<void()> onChanged;
    std::function<void()> onIncomingStarted;
    std::function<void()> onExpandRequested;
    std::function<void()> onCallEnded;

private:
    void syncTickTimer();
    void sendAction(const std::string& action) const;
    void resolveAvatarAsync(const std::string& url);
    void handleWakeFd(short revents);
    void notifyMainThread();

    EventLoop* loop_ = nullptr;
    uint64_t tickTimerId_ = 0;
    int wakeFd_ = -1;

    std::string socketPath_;
    std::string avatarCacheDir_;

    std::string state_ = "idle";
    std::string callId_;
    std::string app_ = "Discord";
    std::string caller_;
    std::string subtitle_;
    std::string avatar_;
    std::string avatarLocalPath_;
    bool muted_ = false;
    bool deafened_ = false;
    bool ilaDismissed_ = false;

    uint64_t startedAtMs_ = 0;
    int elapsedSec_ = 0;

    // Async avatar download
    std::mutex avatarMutex_;
    uint64_t avatarGen_ = 0;
    uint64_t pendingAvatarGen_ = 0;
    std::string pendingAvatarPath_;
    bool avatarReady_ = false;
    std::thread avatarThread_;
};

} // namespace dn
