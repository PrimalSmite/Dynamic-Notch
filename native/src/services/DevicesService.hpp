#pragma once

#include "../core/EventLoop.hpp"
#include <functional>
#include <string>
#include <sys/types.h>
#include <unordered_map>

namespace dn {

struct DeviceEvent {
    std::string kind;      // "gamepad" | "usb"
    std::string id;        // "/dev/input/js0" | "/dev/sdb"
    std::string name;      // Clean human-readable name
    std::string icon;      // "sports_esports" | "usb"
    std::string openIcon;  // "" or "folder_open" (when USB connected)
    bool connected = false;
};

// Event-driven udev hotplug device tracker (0% idle CPU) via `udevadm monitor`.
// Matches services/Devices.qml + services/DeviceTypes.qml for gamepad & USB drives.
class DevicesService {
public:
    ~DevicesService();

    void init(EventLoop& loop);
    void shutdown();

    void openDevice(const std::string& kind, const std::string& id) const;

    std::function<void(const DeviceEvent& ev)> onDeviceChanged;

private:
    struct KnownDevice {
        std::string kind;
        std::string name;
        std::string icon;
    };
    struct PendingUsb {
        std::string dev;
        std::string model;
        std::string label;
        uint64_t timerId = 0;
    };

    void initialScan();
    void handleReadable(short revents);
    void flushUdevBlock();
    void handleUdevEvent(const std::unordered_map<std::string, std::string>& ev);
    void commitDevice(const std::string& id, const std::string& kind,
                      const std::string& rawName, const std::string& icon, bool emit);
    void removeDevice(const std::string& id, const std::string& kind,
                      const std::string& fallbackName, const std::string& icon);

    static std::string decodeUdevEnc(const std::string& raw);
    static std::string cleanText(const std::string& raw);
    static std::string formatGamepadName(const std::string& raw);
    static std::string parentBlockDev(const std::string& dev);

    EventLoop* loop_ = nullptr;
    pid_t childPid_ = -1;
    int pipeFd_ = -1;
    std::string buf_;
    std::unordered_map<std::string, std::string> curBlock_;

    std::unordered_map<std::string, KnownDevice> devMap_;
    std::unordered_map<std::string, PendingUsb> pendingUsb_;
};

} // namespace dn
