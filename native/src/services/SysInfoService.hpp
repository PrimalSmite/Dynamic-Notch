#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include <functional>
#include <string>

namespace dn {

// Lightweight /proc & sysfs system health monitor for the Thermal/Load Live Activity wing.
// Thresholds and poll interval are dynamically read from Theme::instance().
class SysInfoService {
public:
    ~SysInfoService();

    void init(EventLoop& loop);
    void shutdown();
    void syncTimer();

    double cpu() const { return cpu_; }
    double mem() const { return mem_; }
    int cpuTemp() const { return cpuTemp_; }
    bool highLoadAlert() const { return highLoadAlert_; }

    bool thermalAlert() const {
        const auto& T = Theme::instance();
        return cpuTemp_ >= T.thermalTempThreshold || highLoadAlert_ || mem_ >= T.memAlertThreshold;
    }
    bool thermalCritical() const {
        const auto& T = Theme::instance();
        return cpuTemp_ >= T.thermalCritTemp || mem_ >= T.memCritThreshold;
    }

    std::function<void()> onChanged;

private:
    void discoverTempSensor();
    void pollOnce();

    EventLoop* loop_ = nullptr;
    uint64_t pollTimerId_ = 0;
    int activePollMs_ = 0;

    std::string tempPath_;
    double cpu_ = 0.0;
    double mem_ = 0.0;
    int cpuTemp_ = -1;
    int highCpuStreak_ = 0;
    bool highLoadAlert_ = false;
    bool lastAlertActive_ = false;

    uint64_t prevTotal_ = 0;
    uint64_t prevIdle_ = 0;
};

} // namespace dn
