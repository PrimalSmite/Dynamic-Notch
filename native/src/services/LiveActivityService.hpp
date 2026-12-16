#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace dn {

struct LiveIpcTask {
    std::string id = "task";
    std::string label = "Task";
    std::string icon = "sync";
    double progress = -1.0; // 0..1 or <0 for indeterminate
    bool done = false;
    bool ok = true;
};

// Central priority aggregator for Live Activities (LA) — ported from services/LiveActivity.qml.
// - 1 active item -> split symmetrically across left wing ("left") and right wing ("right")
// - 2+ active items -> primary on left ("compact"), secondary on right ("compact") with wheel cycling
class LiveActivityService {
public:
    void init(EventLoop& loop);
    void shutdown();

    // Called by ServiceHub when Media playing/player changes to drive 15s pause grace window
    void syncMediaState(bool hasPlayer, bool playing);

    // External IPC task controls (liveStart / liveProgress / liveDone / liveClear)
    void startTask(const std::string& id, const std::string& label, const std::string& icon, double progress);
    void updateTask(const std::string& id, double progress, const std::string& label);
    void finishTask(const std::string& id, bool ok);
    void clearTask(const std::string& id);
    const std::optional<LiveIpcTask>& ipcTask() const { return ipcTask_; }

    // Priority queue query (exact order & pref gates matching services/LiveActivity.qml)
    struct ActiveInputs {
        bool callActive = false;
        bool recorderActive = false;
        bool submapActive = false;
        bool hasPlayer = false;
        bool mediaPlaying = false;
        bool timerRunning = false;
        bool micInUse = false;
        bool micMuted = false;
        bool thermalAlert = false;
        bool modesActive = false;
        bool audioMuted = false;
    };
    std::vector<std::string> activeItems(const ActiveInputs& in) const;

    bool mediaGraceActive() const { return mediaGrace_; }

    std::function<void()> onChanged;

private:
    EventLoop* loop_ = nullptr;
    bool mediaGrace_ = false;
    bool lastMediaPlaying_ = false;
    uint64_t mediaGraceTimerId_ = 0;

    std::optional<LiveIpcTask> ipcTask_;
    uint64_t ipcClearTimerId_ = 0;
};

} // namespace dn
