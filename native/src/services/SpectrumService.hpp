#pragma once

#include "../core/EventLoop.hpp"
#include <array>
#include <functional>
#include <string>
#include <sys/types.h>
#include <unordered_set>

namespace dn {

// Real-time 4-band PipeWire audio spectrum powered by `cava` (1-to-1 with services/Spectrum.qml).
// Lazily spawns `cava` ONLY while `wanted_ && playing_` (zero idle CPU when paused or hidden).
class SpectrumService {
public:
    ~SpectrumService();

    void init(EventLoop& loop);
    void shutdown();

    bool available() const { return available_; }
    bool running() const { return childPid_ > 0; }

    // Multi-monitor safe lazy activation: call per window/consumer
    void setConsumerWanted(const void* consumer, bool wanted, bool mediaPlaying);
    void onConfigReloaded();

    // Smooth per-frame interpolation toward latest cava bands (returns true while animating)
    bool updateSmoothing(double dtMs);

    // Shaped 0..1 bar height factor (pow(lvl, 1.4) matching AudioWave.qml)
    float level(int band) const;
    const std::array<float, 4>& levels() const { return displayLevels_; }

    std::function<void()> onLevelsUpdated;

private:
    void startCava();
    void stopCava();
    void handleReadable(short revents);
    void parseLine(const std::string& line);

    EventLoop* loop_ = nullptr;
    bool available_ = false;
    bool wanted_ = false;
    bool playing_ = false;

    pid_t childPid_ = -1;
    int pipeFd_ = -1;
    int activeFps_ = 20;
    int activeNoiseRed_ = 32;
    std::string buf_;

    std::unordered_set<const void*> activeConsumers_;
    std::array<float, 4> targetLevels_ = {0.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 4> displayLevels_ = {0.0f, 0.0f, 0.0f, 0.0f};
};

} // namespace dn
