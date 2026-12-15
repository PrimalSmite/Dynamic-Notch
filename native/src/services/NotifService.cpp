#include "NotifService.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>

namespace dn {

NotifService::~NotifService() {
    shutdown();
}

void NotifService::shutdown() {
    object_.reset();
    if (conn_ && registered_) {
        try {
            conn_->releaseName(sdbus::ServiceName{"org.freedesktop.Notifications"});
        } catch (...) {}
    }
    registered_ = false;
    conn_ = nullptr;
}

std::string NotifService::currentTimeHHMM() {
    std::time_t now = std::time(nullptr);
    std::tm lt {};
    localtime_r(&now, &lt);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    return buf;
}

bool NotifService::init(sdbus::IConnection& conn) {
    conn_ = &conn;

    try {
        object_ = sdbus::createObject(*conn_, sdbus::ObjectPath{"/org/freedesktop/Notifications"});

        const sdbus::InterfaceName iface{"org.freedesktop.Notifications"};
        object_->addVTable(
            sdbus::registerMethod("GetCapabilities").implementedAs([]() -> std::vector<std::string> {
                return {"body", "body-markup", "persistence", "icon-static"};
            }),
            sdbus::registerMethod("GetServerInformation").implementedAs(
                []() -> std::tuple<std::string, std::string, std::string, std::string> {
                    return {"Dynamic Notch Native", "DynamicNotch", "1.1.0", "1.2"};
                }),
            sdbus::registerMethod("Notify").implementedAs(
                [this](const std::string& appName,
                       uint32_t replacesId,
                       const std::string& appIcon,
                       const std::string& summary,
                       const std::string& body,
                       const std::vector<std::string>& /*actions*/,
                       const std::map<std::string, sdbus::Variant>& /*hints*/,
                       int32_t /*expireTimeout*/) -> uint32_t {
                    uint32_t id = (replacesId > 0) ? replacesId : nextId_++;
                    NotifItem item;
                    item.id = id;
                    item.appName = appName.empty() ? "Notification" : appName;
                    item.appIcon = appIcon;
                    item.summary = summary;
                    item.body = body;
                    item.time = currentTimeHHMM();

                    // Replace existing entry if replacesId matched
                    bool replaced = false;
                    for (auto& existing : notifs_) {
                        if (existing.id == id) {
                            existing = item;
                            replaced = true;
                            break;
                        }
                    }
                    if (!replaced) {
                        notifs_.insert(notifs_.begin(), item);
                        if (notifs_.size() > 50) notifs_.resize(50);
                        unread_++;
                    }
                    activePopup_ = item;

                    if (!dnd_ && onPopupNotif) {
                        onPopupNotif();
                    }
                    if (onChanged) onChanged();
                    return id;
                }),
            sdbus::registerMethod("CloseNotification").implementedAs([this](uint32_t id) {
                dismissNotif(id);
            }),
            sdbus::registerSignal("NotificationClosed").withParameters<uint32_t, uint32_t>(),
            sdbus::registerSignal("ActionInvoked").withParameters<uint32_t, std::string>()
        ).forInterface(iface);

        conn_->requestName(sdbus::ServiceName{"org.freedesktop.Notifications"});
        registered_ = true;
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "NotifService: could not register org.freedesktop.Notifications (another daemon active?): %s\n",
                     e.what());
        object_.reset();
        registered_ = false;
        return false;
    }
}

void NotifService::setDnd(bool v) {
    if (dnd_ == v) return;
    dnd_ = v;
    if (onDndChanged) onDndChanged();
    if (onChanged) onChanged();
}

void NotifService::markRead() {
    if (unread_ == 0) return;
    unread_ = 0;
    if (onChanged) onChanged();
}

void NotifService::dismissNotif(uint32_t id) {
    auto it = std::remove_if(notifs_.begin(), notifs_.end(),
                             [id](const NotifItem& n) { return n.id == id; });
    if (it != notifs_.end()) {
        notifs_.erase(it, notifs_.end());
        if (object_ && registered_) {
            try {
                object_->emitSignal("NotificationClosed")
                    .onInterface("org.freedesktop.Notifications")
                    .withArguments(id, static_cast<uint32_t>(2)); // 2 = dismissed by user
            } catch (...) {}
        }
        if (onChanged) onChanged();
    }
}

void NotifService::clearAll() {
    if (notifs_.empty() && unread_ == 0) return;
    notifs_.clear();
    unread_ = 0;
    if (onChanged) onChanged();
}

void NotifService::triggerTestNotification() {
    NotifItem item;
    item.id = nextId_++;
    item.appName = "Dynamic Notch";
    item.summary = "Native C++20 Notification";
    item.body = "Real D-Bus notification pipeline active.";
    item.time = currentTimeHHMM();
    notifs_.insert(notifs_.begin(), item);
    if (notifs_.size() > 50) notifs_.resize(50);
    unread_++;
    activePopup_ = item;
    if (!dnd_ && onPopupNotif) onPopupNotif();
    if (onChanged) onChanged();
}

} // namespace dn
