#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

struct TopProcInfo {
    int pid = 0;
    std::string comm;
    std::string memText;   // e.g. "420M" or "1.4G"
    std::string cpuText;   // e.g. "12.4%"
    double cpuPct = 0.0;   // 0..100+
    uint64_t rssBytes = 0;
};

// Direct /proc + /sys + statvfs system monitor (zero shell/ps/df forks).
// Keeps 0% idle CPU when liveThermalAlert is off and SysmonPanel is closed.
// Stores ONLY genuinely measured CPU samples (never fabricates a flat zero baseline).
class SysInfoService {
public:
    ~SysInfoService();

    void init(EventLoop& loop);
    void shutdown();
    void syncTimer();

    // Panel visibility ref-count: switches to 1s full polling (with instant 150ms first delta)
    void setPanelOpen(bool open);
    bool panelOpen() const { return panelOpen_; }

    double cpu() const { return cpu_; }
    double mem() const { return mem_; }
    double memUsedGb() const { return memUsedGb_; }
    double memTotalGb() const { return memTotalGb_; }
    double disk() const { return disk_; }
    const std::string& diskText() const { return diskText_; }
    int cpuTemp() const { return cpuTemp_; }
    const std::string& uptime() const { return uptime_; }
    const std::string& netDown() const { return netDown_; }
    const std::string& netUp() const { return netUp_; }

    // Genuine measured CPU samples (oldest -> newest, up to 28 entries)
    const std::vector<float>& cpuHistory() const { return cpuHistory_; }
    uint64_t historyRevision() const { return historyRev_; }
    const std::vector<TopProcInfo>& topProcs() const { return topProcs_; }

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
    void pollOnce(bool detailed);
    void pollDiskAndUptime();
    void pollNetwork(double dtSec);
    void pollTopProcs(uint64_t cpuTotalDelta);

    EventLoop* loop_ = nullptr;
    uint64_t pollTimerId_ = 0;
    uint64_t burstTimerId_ = 0;
    int activePollMs_ = 0;
    bool panelOpen_ = false;

    std::string tempPath_;
    double cpu_ = 0.0;
    double mem_ = 0.0;
    double memUsedGb_ = 0.0;
    double memTotalGb_ = 0.0;
    double disk_ = 0.0;
    std::string diskText_ = "--";
    int cpuTemp_ = -1;
    std::string uptime_;
    std::string netDown_ = "0 B/s";
    std::string netUp_ = "0 B/s";

    int highCpuStreak_ = 0;
    bool highLoadAlert_ = false;
    bool lastAlertActive_ = false;

    uint64_t prevTotal_ = 0;
    uint64_t prevIdle_ = 0;
    uint64_t lastSampleMs_ = 0;

    uint64_t prevNetRx_ = 0;
    uint64_t prevNetTx_ = 0;
    uint64_t prevNetMs_ = 0;

    long numCpus_ = 1;
    long pageSize_ = 4096;
    std::unordered_map<int, uint64_t> prevProcTicks_;

    std::vector<float> cpuHistory_;
    uint64_t historyRev_ = 0;
    std::vector<TopProcInfo> topProcs_;
};

} // namespace dn
