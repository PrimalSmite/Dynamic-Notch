#include "CpuProfileService.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <vector>

namespace dn {

CpuProfileService::~CpuProfileService() {
    shutdown();
}

std::string CpuProfileService::labelForKey(const std::string& key) {
    if (key == "power-saver") return "Power Saver";
    if (key == "performance") return "Performance";
    return "Balanced";
}

std::string CpuProfileService::iconForKey(const std::string& key) {
    if (key == "power-saver") return "eco";
    if (key == "performance") return "bolt";
    return "balance";
}

int CpuProfileService::tierForKey(const std::string& key) {
    if (key == "power-saver") return 0;
    if (key == "performance") return 2;
    return 1;
}

Color CpuProfileService::colorForKey(const std::string& key) {
    if (key == "power-saver") return Theme::mint;
    if (key == "performance") return Theme::orange;
    return Theme::blue;
}

bool CpuProfileService::init(EventLoop& loop) {
    loop_ = &loop;
    try {
        sysConn_ = sdbus::createSystemBusConnection();

        // Try modern org.freedesktop.UPower.PowerProfiles first, fallback to net.hadess.PowerProfiles
        struct Candidate { const char* svc; const char* path; const char* iface; };
        static const Candidate kCands[] = {
            {"org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles"},
            {"net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", "net.hadess.PowerProfiles"}
        };

        for (const auto& c : kCands) {
            try {
                auto px = sdbus::createProxy(*sysConn_, sdbus::ServiceName{c.svc}, sdbus::ObjectPath{c.path});
                auto val = px->getProperty("ActiveProfile").onInterface(c.iface);
                if (val.containsValueOfType<std::string>()) {
                    proxy_ = std::move(px);
                    serviceName_ = c.svc;
                    objectPath_ = c.path;
                    ifaceName_ = c.iface;
                    available_ = true;
                    break;
                }
            } catch (...) {}
        }

        if (!available_) {
            sysConn_.reset();
            return false;
        }

        readInitialState();

        proxy_->uponSignal("PropertiesChanged")
            .onInterface("org.freedesktop.DBus.Properties")
            .call([this](const std::string& iface,
                         const std::map<std::string, sdbus::Variant>& changed,
                         const std::vector<std::string>& /*invalidated*/) {
                if (iface != ifaceName_) return;
                auto it = changed.find("ActiveProfile");
                if (it != changed.end() && it->second.containsValueOfType<std::string>()) {
                    applyProfileUpdate(it->second.get<std::string>(), initialized_);
                }
            });

        auto pd = sysConn_->getEventLoopPollData();
        dbusFd_ = pd.fd;
        if (dbusFd_ >= 0) {
            loop_->addFd(dbusFd_, pd.events, [this](short /*revents*/) {
                if (!sysConn_) return;
                while (sysConn_->processPendingEvent()) {}
                syncDbusPoll();
            });
        }
        while (sysConn_->processPendingEvent()) {}
        syncDbusPoll();
        initialized_ = true;
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "CpuProfileService: system D-Bus init skipped: %s\n", e.what());
        shutdown();
        return false;
    }
}

void CpuProfileService::syncDbusPoll() {
    if (!sysConn_ || !loop_ || dbusFd_ < 0) return;
    auto pd = sysConn_->getEventLoopPollData();
    if (pd.fd != dbusFd_) {
        loop_->removeFd(dbusFd_);
        dbusFd_ = pd.fd;
        if (dbusFd_ >= 0) {
            loop_->addFd(dbusFd_, pd.events, [this](short /*revents*/) {
                if (!sysConn_) return;
                while (sysConn_->processPendingEvent()) {}
                syncDbusPoll();
            });
        }
    } else {
        loop_->updateFdEvents(dbusFd_, pd.events);
    }
}

void CpuProfileService::shutdown() {
    if (loop_ && dbusFd_ >= 0) {
        loop_->removeFd(dbusFd_);
        dbusFd_ = -1;
    }
    proxy_.reset();
    sysConn_.reset();
    available_ = false;
    initialized_ = false;
    loop_ = nullptr;
}

void CpuProfileService::readInitialState() {
    if (!proxy_) return;
    try {
        auto v = proxy_->getProperty("ActiveProfile").onInterface(ifaceName_);
        if (v.containsValueOfType<std::string>()) {
            profileKey_ = v.get<std::string>();
        }
    } catch (...) {}

    hasPerformance_ = false;
    try {
        auto pv = proxy_->getProperty("Profiles").onInterface(ifaceName_);
        auto list = pv.get<std::vector<std::map<std::string, sdbus::Variant>>>();
        for (const auto& m : list) {
            auto it = m.find("Profile");
            if (it != m.end() && it->second.containsValueOfType<std::string>() &&
                it->second.get<std::string>() == "performance") {
                hasPerformance_ = true;
                break;
            }
        }
    } catch (...) {}
}

void CpuProfileService::applyProfileUpdate(const std::string& nextKey, bool emitSignal) {
    if (nextKey.empty()) return;
    bool changed = (nextKey != profileKey_);
    profileKey_ = nextKey;
    if (changed) {
        if (emitSignal && onProfileSwitched) {
            onProfileSwitched(profileKey_, labelForKey(profileKey_), iconForKey(profileKey_), tierForKey(profileKey_));
        }
        if (onChanged) onChanged();
    }
}

void CpuProfileService::setProfile(const std::string& key) {
    if (!available_ || !proxy_) return;
    std::string k = key;
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string target = "balanced";
    if (k == "power-saver" || k == "saver") target = "power-saver";
    else if (k == "performance" || k == "perf") {
        if (!hasPerformance_) return;
        target = "performance";
    }
    try {
        proxy_->setProperty("ActiveProfile").onInterface(ifaceName_).toValue(target);
        applyProfileUpdate(target, initialized_);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "CpuProfileService: setProfile(%s) failed: %s\n", target.c_str(), e.what());
    }
}

void CpuProfileService::cycleProfile(int delta) {
    if (!available_) return;
    std::vector<std::string> order = hasPerformance_
        ? std::vector<std::string>{"power-saver", "balanced", "performance"}
        : std::vector<std::string>{"power-saver", "balanced"};
    int cur = 1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == profileKey_) { cur = static_cast<int>(i); break; }
    }
    int step = (delta >= 0) ? 1 : -1;
    int next = (cur + step + static_cast<int>(order.size())) % static_cast<int>(order.size());
    setProfile(order[static_cast<size_t>(next)]);
}

} // namespace dn
