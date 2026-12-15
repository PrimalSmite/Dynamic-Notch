#include "SysInfoService.hpp"
#include "../core/Theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <vector>

namespace dn {

namespace fs = std::filesystem;

static bool readSmallFile(const std::string& path, char* buf, size_t bufSize) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, bufSize - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    return true;
}

SysInfoService::~SysInfoService() {
    shutdown();
}

void SysInfoService::init(EventLoop& loop) {
    loop_ = &loop;
    discoverTempSensor();
    syncTimer();
}

void SysInfoService::shutdown() {
    if (loop_ && pollTimerId_) {
        loop_->cancelTimer(pollTimerId_);
        pollTimerId_ = 0;
    }
    loop_ = nullptr;
}

void SysInfoService::syncTimer() {
    if (!loop_) return;
    const auto& T = Theme::instance();
    bool need = T.liveThermalAlert;
    int pollMs = std::clamp(T.sysInfoPollMs, 500, 30000);
    if (need && (pollTimerId_ == 0 || activePollMs_ != pollMs)) {
        if (pollTimerId_ != 0) {
            loop_->cancelTimer(pollTimerId_);
            pollTimerId_ = 0;
        }
        activePollMs_ = pollMs;
        pollOnce();
        pollTimerId_ = loop_->addTimer(pollMs, true, [this]() {
            pollOnce();
        });
    } else if (!need && pollTimerId_ != 0) {
        loop_->cancelTimer(pollTimerId_);
        pollTimerId_ = 0;
        activePollMs_ = 0;
        if (lastAlertActive_) {
            lastAlertActive_ = false;
            highLoadAlert_ = false;
            cpuTemp_ = -1;
            if (onChanged) onChanged();
        }
    }
}

void SysInfoService::discoverTempSensor() {
    tempPath_.clear();
    static const std::vector<std::vector<std::string>> kGroups = {
        {"coretemp", "k10temp", "zenpower", "zenergy", "cpu_thermal"},
        {"acpitz", "thinkpad", "dell_smm", "nct6775", "it87"}
    };

    std::error_code ec;
    for (const auto& grp : kGroups) {
        if (!fs::is_directory("/sys/class/hwmon", ec)) break;
        for (const auto& entry : fs::directory_iterator("/sys/class/hwmon", ec)) {
            std::string namePath = entry.path().string() + "/name";
            char nbuf[64];
            if (!readSmallFile(namePath, nbuf, sizeof(nbuf))) continue;
            std::string name(nbuf);
            while (!name.empty() && (name.back() == '\n' || name.back() == '\r' || name.back() == ' ')) {
                name.pop_back();
            }
            if (std::find(grp.begin(), grp.end(), name) != grp.end()) {
                std::string tPath = entry.path().string() + "/temp1_input";
                if (access(tPath.c_str(), R_OK) == 0) {
                    tempPath_ = tPath;
                    return;
                }
            }
        }
    }

    if (fs::is_directory("/sys/class/thermal", ec)) {
        for (const auto& entry : fs::directory_iterator("/sys/class/thermal", ec)) {
            std::string bn = entry.path().filename().string();
            if (bn.rfind("thermal_zone", 0) != 0) continue;
            std::string tPath = entry.path().string() + "/temp";
            if (access(tPath.c_str(), R_OK) == 0) {
                tempPath_ = tPath;
                return;
            }
        }
    }
}

void SysInfoService::pollOnce() {
    int prevTemp = cpuTemp_;
    int prevMemPct = static_cast<int>(std::lround(mem_ * 100.0));
    int prevCpuPct = static_cast<int>(std::lround(cpu_ * 100.0));

    // 1. /proc/stat CPU delta
    char sbuf[512];
    if (readSmallFile("/proc/stat", sbuf, sizeof(sbuf))) {
        unsigned long long user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
        int parsed = std::sscanf(sbuf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                                 &user, &nice, &sys, &idle, &iowait, &irq, &softirq, &steal);
        if (parsed >= 4) {
            uint64_t idleAll = idle + (parsed >= 5 ? iowait : 0);
            uint64_t total = user + nice + sys + idleAll +
                             (parsed >= 6 ? irq : 0) +
                             (parsed >= 7 ? softirq : 0) +
                             (parsed >= 8 ? steal : 0);
            if (prevTotal_ > 0 && total > prevTotal_) {
                uint64_t dt = total - prevTotal_;
                uint64_t di = idleAll >= prevIdle_ ? (idleAll - prevIdle_) : 0;
                cpu_ = std::clamp(1.0 - static_cast<double>(di) / static_cast<double>(dt), 0.0, 1.0);
                if (cpu_ >= 0.85) {
                    highCpuStreak_++;
                    if (highCpuStreak_ >= 2) highLoadAlert_ = true;
                } else if (cpu_ < 0.78) {
                    highCpuStreak_ = 0;
                    highLoadAlert_ = false;
                }
            }
            prevTotal_ = total;
            prevIdle_ = idleAll;
        }
    }

    // 2. /proc/meminfo
    char mbuf[2048];
    if (readSmallFile("/proc/meminfo", mbuf, sizeof(mbuf))) {
        unsigned long long memTotal = 0, memAvail = 0;
        const char* p = mbuf;
        while (*p) {
            if (std::strncmp(p, "MemTotal:", 9) == 0) {
                std::sscanf(p + 9, "%llu", &memTotal);
            } else if (std::strncmp(p, "MemAvailable:", 13) == 0) {
                std::sscanf(p + 13, "%llu", &memAvail);
            }
            const char* nl = std::strchr(p, '\n');
            if (!nl) break;
            p = nl + 1;
            if (memTotal > 0 && memAvail > 0) break;
        }
        if (memTotal > 0) {
            double used = static_cast<double>(memTotal > memAvail ? (memTotal - memAvail) : 0);
            mem_ = std::clamp(used / static_cast<double>(memTotal), 0.0, 1.0);
        }
    }

    // 3. CPU temperature
    if (!tempPath_.empty()) {
        char tbuf[64];
        if (readSmallFile(tempPath_, tbuf, sizeof(tbuf))) {
            long milli = std::strtol(tbuf, nullptr, 10);
            if (milli > 0) {
                cpuTemp_ = static_cast<int>(std::lround(static_cast<double>(milli) / 1000.0));
            }
        }
    }

    bool alertNow = thermalAlert();
    bool valueChangedWhileAlert = alertNow && (
        cpuTemp_ != prevTemp ||
        static_cast<int>(std::lround(mem_ * 100.0)) != prevMemPct ||
        static_cast<int>(std::lround(cpu_ * 100.0)) != prevCpuPct
    );
    if (alertNow != lastAlertActive_ || valueChangedWhileAlert) {
        lastAlertActive_ = alertNow;
        if (onChanged) onChanged();
    }
}

} // namespace dn
