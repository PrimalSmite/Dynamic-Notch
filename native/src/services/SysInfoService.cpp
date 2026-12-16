#include "SysInfoService.hpp"
#include "../core/Theme.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace dn {

namespace fs = std::filesystem;

namespace {

uint64_t steadyNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool readSmallFile(const std::string& path, char* buf, size_t bufSize) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, bufSize - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    return true;
}

std::string formatBytesRate(double bytesPerSec) {
    char buf[32];
    if (bytesPerSec < 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.0f B/s", std::max(0.0, bytesPerSec));
    } else if (bytesPerSec < 1024.0 * 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.1f KB/s", bytesPerSec / 1024.0);
    } else if (bytesPerSec < 1024.0 * 1024.0 * 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.1f MB/s", bytesPerSec / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f GB/s", bytesPerSec / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

std::string formatProcMem(uint64_t bytes) {
    char buf[32];
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.1fG", mb / 1024.0);
    } else if (mb >= 10.0) {
        std::snprintf(buf, sizeof(buf), "%.0fM", mb);
    } else if (mb >= 1.0) {
        std::snprintf(buf, sizeof(buf), "%.1fM", mb);
    } else {
        std::snprintf(buf, sizeof(buf), "%lluK", static_cast<unsigned long long>(bytes / 1024));
    }
    return buf;
}

} // namespace

SysInfoService::~SysInfoService() {
    shutdown();
}

void SysInfoService::init(EventLoop& loop) {
    loop_ = &loop;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    numCpus_ = (n > 0) ? n : 1;
    long ps = sysconf(_SC_PAGESIZE);
    pageSize_ = (ps > 0) ? ps : 4096;
    discoverTempSensor();
    syncTimer();
}

void SysInfoService::shutdown() {
    if (loop_) {
        if (pollTimerId_) { loop_->cancelTimer(pollTimerId_); pollTimerId_ = 0; }
        if (burstTimerId_) { loop_->cancelTimer(burstTimerId_); burstTimerId_ = 0; }
    }
    panelOpen_ = false;
    loop_ = nullptr;
}

void SysInfoService::setPanelOpen(bool open) {
    if (panelOpen_ == open) return;
    panelOpen_ = open;
    if (loop_ && burstTimerId_) {
        loop_->cancelTimer(burstTimerId_);
        burstTimerId_ = 0;
    }

    if (panelOpen_) {
        uint64_t now = steadyNowMs();
        // If our last sample is stale (> 15s), reset history so we never display an old flat tail
        if (lastSampleMs_ > 0 && (now - lastSampleMs_) > 15000) {
            cpuHistory_.clear();
            historyRev_++;
            prevProcTicks_.clear();
            prevNetMs_ = 0;
        }
        // Take an immediate live snapshot right away
        pollOnce(true);
        // Schedule a quick 160ms burst sample so CPU delta, net rate, and process CPU%
        // become genuinely live almost immediately instead of waiting a full second
        if (loop_) {
            burstTimerId_ = loop_->addTimer(160, false, [this]() {
                burstTimerId_ = 0;
                if (panelOpen_) pollOnce(true);
            });
        }
    }
    syncTimer();
}

void SysInfoService::syncTimer() {
    if (!loop_) return;
    const auto& T = Theme::instance();
    bool need = panelOpen_ || T.liveThermalAlert;
    int pollMs = panelOpen_ ? 1000 : std::clamp(T.sysInfoPollMs, 500, 30000);

    if (need && (pollTimerId_ == 0 || activePollMs_ != pollMs)) {
        if (pollTimerId_ != 0) {
            loop_->cancelTimer(pollTimerId_);
            pollTimerId_ = 0;
        }
        activePollMs_ = pollMs;
        if (!panelOpen_) pollOnce(false);
        pollTimerId_ = loop_->addTimer(pollMs, true, [this]() {
            pollOnce(panelOpen_);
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

void SysInfoService::pollOnce(bool detailed) {
    uint64_t now = steadyNowMs();
    int prevTemp = cpuTemp_;
    int prevMemPct = static_cast<int>(std::lround(mem_ * 100.0));
    int prevCpuPct = static_cast<int>(std::lround(cpu_ * 100.0));

    uint64_t cpuTotalDelta = 0;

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
                cpuTotalDelta = dt;
                cpu_ = std::clamp(1.0 - static_cast<double>(di) / static_cast<double>(dt), 0.0, 1.0);

                // Push ONLY genuine measured samples (never synthetic flat placeholders)
                cpuHistory_.push_back(static_cast<float>(cpu_));
                if (cpuHistory_.size() > 28) {
                    cpuHistory_.erase(cpuHistory_.begin());
                }
                historyRev_++;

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
            lastSampleMs_ = now;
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
            double usedKb = static_cast<double>(memTotal > memAvail ? (memTotal - memAvail) : 0);
            double totalKb = static_cast<double>(memTotal);
            mem_ = std::clamp(usedKb / totalKb, 0.0, 1.0);
            memUsedGb_ = usedKb / (1024.0 * 1024.0);
            memTotalGb_ = totalKb / (1024.0 * 1024.0);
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

    // 4. Detailed SysmonPanel metrics (only read while panel is actually open)
    if (detailed) {
        pollDiskAndUptime();
        double dtSec = (prevNetMs_ > 0 && now > prevNetMs_)
                           ? static_cast<double>(now - prevNetMs_) / 1000.0
                           : 0.0;
        pollNetwork(dtSec);
        prevNetMs_ = now;
        pollTopProcs(cpuTotalDelta);
        if (onChanged) onChanged();
        return;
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

void SysInfoService::pollDiskAndUptime() {
    struct statvfs st{};
    if (statvfs("/", &st) == 0 && st.f_blocks > 0) {
        double totalB = static_cast<double>(st.f_blocks) * static_cast<double>(st.f_frsize);
        double availB = static_cast<double>(st.f_bavail) * static_cast<double>(st.f_frsize);
        double usedB = std::max(0.0, totalB - availB);
        disk_ = std::clamp(usedB / totalB, 0.0, 1.0);
        double usedGb = usedB / (1024.0 * 1024.0 * 1024.0);
        double totalGb = totalB / (1024.0 * 1024.0 * 1024.0);
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.0f/%.0f GB", usedGb, totalGb);
        diskText_ = buf;
    }

    char ubuf[128];
    if (readSmallFile("/proc/uptime", ubuf, sizeof(ubuf))) {
        double upSec = std::strtod(ubuf, nullptr);
        int mins = static_cast<int>(upSec / 60.0);
        int days = mins / (60 * 24);
        int hours = (mins / 60) % 24;
        int remMin = mins % 60;
        char buf[32];
        if (days > 0) std::snprintf(buf, sizeof(buf), "%dd %dh", days, hours);
        else if (hours > 0) std::snprintf(buf, sizeof(buf), "%dh %dm", hours, remMin);
        else std::snprintf(buf, sizeof(buf), "%dm", remMin);
        uptime_ = buf;
    }
}

void SysInfoService::pollNetwork(double dtSec) {
    char buf[8192];
    if (!readSmallFile("/proc/net/dev", buf, sizeof(buf))) return;

    uint64_t rxSum = 0;
    uint64_t txSum = 0;
    const char* p = buf;
    int lineNo = 0;
    while (*p) {
        const char* nl = std::strchr(p, '\n');
        std::string line = nl ? std::string(p, static_cast<size_t>(nl - p)) : std::string(p);
        p = nl ? (nl + 1) : (p + line.size());
        lineNo++;
        if (lineNo <= 2) continue;

        auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string iface = line.substr(0, colon);
        size_t s = 0;
        while (s < iface.size() && (iface[s] == ' ' || iface[s] == '\t')) ++s;
        iface = iface.substr(s);
        if (iface == "lo" || iface.rfind("veth", 0) == 0 || iface.rfind("docker", 0) == 0) continue;

        unsigned long long rx = 0, rxPkt = 0, rxErr = 0, rxDrop = 0, rxFifo = 0, rxFrame = 0, rxComp = 0, rxMulti = 0;
        unsigned long long tx = 0;
        int parsed = std::sscanf(line.c_str() + colon + 1,
                                 "%llu %llu %llu %llu %llu %llu %llu %llu %llu",
                                 &rx, &rxPkt, &rxErr, &rxDrop, &rxFifo, &rxFrame, &rxComp, &rxMulti, &tx);
        if (parsed >= 9) {
            rxSum += rx;
            txSum += tx;
        }
    }

    if (dtSec > 0.05 && prevNetMs_ > 0) {
        double drx = (rxSum >= prevNetRx_) ? static_cast<double>(rxSum - prevNetRx_) / dtSec : 0.0;
        double dtx = (txSum >= prevNetTx_) ? static_cast<double>(txSum - prevNetTx_) / dtSec : 0.0;
        netDown_ = formatBytesRate(drx);
        netUp_ = formatBytesRate(dtx);
    }
    prevNetRx_ = rxSum;
    prevNetTx_ = txSum;
}

void SysInfoService::pollTopProcs(uint64_t cpuTotalDelta) {
    DIR* dir = opendir("/proc");
    if (!dir) return;

    std::unordered_map<int, uint64_t> nextTicks;
    nextTicks.reserve(prevProcTicks_.size() + 64);

    struct Cand {
        int pid;
        std::string comm;
        double cpuPct;
        uint64_t rssBytes;
    };
    std::vector<Cand> cands;
    cands.reserve(256);

    char statBuf[1024];
    char statmBuf[128];

    while (struct dirent* de = readdir(dir)) {
        const char* name = de->d_name;
        if (name[0] < '0' || name[0] > '9') continue;
        int pid = std::atoi(name);
        if (pid <= 0) continue;

        std::string statPath = std::string("/proc/") + name + "/stat";
        if (!readSmallFile(statPath, statBuf, sizeof(statBuf))) continue;

        const char* lparen = std::strchr(statBuf, '(');
        const char* rparen = std::strrchr(statBuf, ')');
        if (!lparen || !rparen || rparen <= lparen) continue;
        std::string comm(lparen + 1, static_cast<size_t>(rparen - lparen - 1));

        // After ") ", fields are:
        // 3:state 4:ppid 5:pgrp 6:session 7:tty_nr 8:tpgid 9:flags 10:minflt 11:cminflt
        // 12:majflt 13:cmajflt 14:utime 15:stime ... 24:rss
        const char* rest = rparen + 2;
        char state = '?';
        unsigned long long utime = 0, stime = 0;
        long rssPages = 0;
        unsigned long long dummy = 0;
        int parsed = std::sscanf(
            rest,
            "%c %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %ld",
            &state, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy,
            &utime, &stime, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &dummy, &rssPages);
        if (parsed < 13) continue;

        uint64_t ticks = utime + stime;
        nextTicks[pid] = ticks;

        uint64_t rssBytes = 0;
        if (parsed >= 22 && rssPages > 0) {
            rssBytes = static_cast<uint64_t>(rssPages) * static_cast<uint64_t>(pageSize_);
        } else {
            std::string statmPath = std::string("/proc/") + name + "/statm";
            if (readSmallFile(statmPath, statmBuf, sizeof(statmBuf))) {
                unsigned long long sz = 0, rss = 0;
                if (std::sscanf(statmBuf, "%llu %llu", &sz, &rss) == 2) {
                    rssBytes = rss * static_cast<uint64_t>(pageSize_);
                }
            }
        }

        double cpuPct = 0.0;
        auto it = prevProcTicks_.find(pid);
        if (it != prevProcTicks_.end() && cpuTotalDelta > 0 && ticks >= it->second) {
            uint64_t dp = ticks - it->second;
            cpuPct = (static_cast<double>(dp) / static_cast<double>(cpuTotalDelta)) *
                     100.0 * static_cast<double>(numCpus_);
        }
        cands.push_back(Cand{pid, std::move(comm), cpuPct, rssBytes});
    }
    closedir(dir);

    prevProcTicks_ = std::move(nextTicks);

    // Aggregate by comm name (btop/htop style so browser/chromium helpers combine cleanly, or keep top processes)
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        if (std::abs(a.cpuPct - b.cpuPct) > 0.15) return a.cpuPct > b.cpuPct;
        return a.rssBytes > b.rssBytes;
    });

    topProcs_.clear();
    size_t limit = std::min<size_t>(5, cands.size());
    topProcs_.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        TopProcInfo info;
        info.pid = cands[i].pid;
        info.comm = cands[i].comm;
        info.cpuPct = cands[i].cpuPct;
        info.rssBytes = cands[i].rssBytes;
        info.memText = formatProcMem(cands[i].rssBytes);
        char cbuf[16];
        std::snprintf(cbuf, sizeof(cbuf), "%.1f%%", std::min(999.9, cands[i].cpuPct));
        info.cpuText = cbuf;
        topProcs_.push_back(std::move(info));
    }
}

} // namespace dn
