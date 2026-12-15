#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <string>
#include <sys/types.h>

namespace dn {

// Screen recording service backed by gpu-screen-recorder (+ optional countdown).
// Zero idle CPU when not recording; matches services/Recorder.qml.
class RecorderService {
public:
    ~RecorderService();

    void init(EventLoop& loop);
    void shutdown();

    bool available() const { return available_; }
    bool recording() const { return recording_; }
    bool counting() const { return counting_; }
    int elapsed() const { return elapsed_; }
    std::string elapsedText() const;
    int countdownLeft() const { return countdownLeft_; }
    int countdownTotal() const { return countdownTotal_; }
    const std::string& outDir() const { return outDir_; }
    const std::string& lastFile() const { return lastFile_; }
    const std::string& lastSavedDuration() const { return lastSavedDuration_; }

    void start(const std::string& monitorName = "screen");
    void stop();
    void toggle(const std::string& monitorName = "screen");
    void openLastFile() const;
    void openOutDir() const;

    std::function<void()> onChanged;
    std::function<void(int total)> onCountdownStarted;
    std::function<void(int left)> onCountdownTick;
    std::function<void()> onCountdownCancelled;
    std::function<void()> onRecordingStarted;
    std::function<void(const std::string& filePath, const std::string& durText)> onRecordingSaved;

private:
    void beginCountdown(const std::string& target);
    void cancelCountdown();
    void launchRecorder(const std::string& target);
    void pollRecorderChild();
    static void openPathDetached(const std::string& path);

    EventLoop* loop_ = nullptr;
    uint64_t countdownTimerId_ = 0;
    uint64_t elapsedTimerId_ = 0;
    uint64_t waitTimerId_ = 0;
    uint64_t watchdogTimerId_ = 0;

    bool available_ = false;
    bool recording_ = false;
    bool counting_ = false;
    int elapsed_ = 0;
    int countdownLeft_ = 0;
    int countdownTotal_ = 0;
    std::string countdownTarget_;

    pid_t recPid_ = -1;
    std::string outDir_;
    std::string lastFile_;
    std::string lastSavedDuration_ = "0:00";
};

} // namespace dn
