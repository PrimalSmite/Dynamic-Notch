#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <string>
#include <vector>

namespace dn {

// Wall-clock accurate countdown timer & stopwatch with zero idle CPU when stopped/paused.
// Matches services/Timers.qml.
class TimersService {
public:
    ~TimersService();

    void init(EventLoop& loop);
    void shutdown();

    const std::string& mode() const { return mode_; } // "timer" | "stopwatch"
    bool running() const { return running_; }
    bool paused() const { return paused_; }
    int totalSec() const { return totalSec_; }
    int remainSec() const { return remainSec_; }
    int elapsedSec() const { return elapsedSec_; }

    double progress() const;
    std::string display() const;
    std::string compactDisplay() const;
    static std::string fmt(int seconds);

    void setMode(const std::string& nextMode);
    void setPreset(int seconds);
    void addSeconds(int delta);
    void toggleStart();
    void reset();
    void addLap();

    std::function<void()> onChanged;
    std::function<void()> onFinished;

private:
    void syncTickTimer();
    void tick();

    EventLoop* loop_ = nullptr;
    uint64_t tickTimerId_ = 0;

    std::string mode_ = "timer";
    bool running_ = false;
    bool paused_ = false;
    int totalSec_ = 900;
    int remainSec_ = 900;
    int elapsedSec_ = 0;
    int lapCounter_ = 0;
    std::vector<std::string> laps_;

    int64_t endEpochMs_ = 0;
    int64_t startEpochMs_ = 0;
};

} // namespace dn
