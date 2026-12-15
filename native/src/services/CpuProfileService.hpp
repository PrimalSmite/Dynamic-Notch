#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>

namespace dn {

// Event-driven CPU power profile controller backed by power-profiles-daemon on the system D-Bus.
// Zero idle CPU; matches services/CpuProfile.qml.
class CpuProfileService {
public:
    ~CpuProfileService();

    bool init(EventLoop& loop);
    void shutdown();
    void syncDbusPoll();

    bool available() const { return available_; }
    bool hasPerformance() const { return hasPerformance_; }
    const std::string& profileKey() const { return profileKey_; }
    std::string profileLabel() const { return labelForKey(profileKey_); }
    std::string profileIcon() const { return iconForKey(profileKey_); }
    int profileTier() const { return tierForKey(profileKey_); }
    Color profileColor() const { return colorForKey(profileKey_); }

    void setProfile(const std::string& key);
    void cycleProfile(int delta = 1);

    static std::string labelForKey(const std::string& key);
    static std::string iconForKey(const std::string& key);
    static int tierForKey(const std::string& key);
    static Color colorForKey(const std::string& key);

    std::function<void()> onChanged;
    std::function<void(const std::string& key, const std::string& label,
                       const std::string& icon, int tier)> onProfileSwitched;

private:
    void readInitialState();
    void applyProfileUpdate(const std::string& nextKey, bool emitSignal);

    EventLoop* loop_ = nullptr;
    std::unique_ptr<sdbus::IConnection> sysConn_;
    std::unique_ptr<sdbus::IProxy> proxy_;
    int dbusFd_ = -1;
    std::string serviceName_;
    std::string objectPath_;
    std::string ifaceName_;

    bool available_ = false;
    bool initialized_ = false;
    bool hasPerformance_ = false;
    std::string profileKey_ = "balanced";
};

} // namespace dn
