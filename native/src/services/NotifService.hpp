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

    std::function<void()> onChanged;
    std::function<void()> onPopupNotif;
    std::function<void()> onDndChanged;

private:
    static std::string currentTimeHHMM();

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
