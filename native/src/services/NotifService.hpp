#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <vector>

namespace dn {

struct NotifItem {
    uint32_t id = 1;
    std::string appName;
    std::string appIcon;
    std::string summary;
    std::string body;
    std::string time;
    int64_t timestampSec = 0;
    std::string iconPath;            // resolved: app_icon / image-path / desktop app icon
    int pixW = 0, pixH = 0;          // optional raw RGBA from image-data hint
    std::vector<uint8_t> pixRgba;
    uint64_t iconRev = 0;
};

// org.freedesktop.Notifications daemon over sdbus-c++.
// Gracefully degrades if another notification daemon already owns the bus name.
class NotifService {
public:
    ~NotifService();

    bool init(sdbus::IConnection& conn);
    void shutdown();

    bool registered() const { return registered_; }
    bool dnd() const { return dnd_; }
    void setDnd(bool v);
    void toggleDnd() { setDnd(!dnd_); }

    int unread() const { return unread_; }
    void markRead();

    const std::vector<NotifItem>& notifs() const { return notifs_; }
    const NotifItem& activePopup() const { return activePopup_; }

    void dismissNotif(uint32_t id);
    void clearAll();
    void triggerTestNotification();

    // Resolves a desktop-entry id / app name to an icon (name or path); wired to AppsService by ServiceHub
    std::function<std::string(const std::string& desktopEntry, const std::string& appName)> resolveAppIcon;

    std::function<void()> onChanged;
    std::function<void()> onPopupNotif;
    std::function<void()> onDndChanged;

private:
    static std::string currentTimeHHMM();
    bool tryRequestName();
    void writeLockSnapshot() const;

    std::unique_ptr<sdbus::IProxy> ownerWatch_;

    uint64_t iconRevCounter_ = 0;
    sdbus::IConnection* conn_ = nullptr;
    std::unique_ptr<sdbus::IObject> object_;
    bool registered_ = false;
    bool dnd_ = false;
    int unread_ = 0;
    uint32_t nextId_ = 1;

    std::vector<NotifItem> notifs_;
    NotifItem activePopup_;
};

} // namespace dn
