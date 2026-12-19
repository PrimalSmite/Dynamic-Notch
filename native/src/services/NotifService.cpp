#include "NotifService.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <unistd.h>

namespace dn {

static std::string escapeJsonStr(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

void NotifService::writeLockSnapshot() const {
    const char* run = std::getenv("XDG_RUNTIME_DIR");
    std::string dir = (run && *run) ? std::string(run) : ("/run/user/" + std::to_string(getuid()));
    std::string path = dir + "/dynamic-notch-notifs.json";
    std::string tmp = path + ".tmp";

    std::ofstream f(tmp, std::ios::trunc);
    if (!f) return;
    f << "[";
    const size_t count = std::min<size_t>(5, notifs_.size());
    for (size_t i = 0; i < count; ++i) {
        const auto& n = notifs_[i];
        if (i > 0) f << ",";
        f << "{\"appName\":\"" << escapeJsonStr(n.appName)
          << "\",\"icon\":\"" << escapeJsonStr(n.iconPath)
          << "\",\"time\":" << n.timestampSec << "}";
    }
    f << "]\n";
    f.close();
    std::rename(tmp.c_str(), path.c_str());
}

NotifService::~NotifService() {
    shutdown();
}

void NotifService::shutdown() {
    ownerWatch_.reset();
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
                       const std::map<std::string, sdbus::Variant>& hints,
                       int32_t /*expireTimeout*/) -> uint32_t {
                    uint32_t id = (replacesId > 0) ? replacesId : nextId_++;
                    NotifItem item;
                    item.id = id;
                    item.appName = appName.empty() ? "Notification" : appName;
                    item.appIcon = appIcon;
                    item.summary = summary;
                    item.body = body;
                    item.time = currentTimeHHMM();
                    item.timestampSec = static_cast<int64_t>(std::time(nullptr));

                    auto hintStr = [&](const char* k) -> std::string {
                        auto it = hints.find(k);
                        if (it == hints.end()) return {};
                        try { return it->second.get<std::string>(); } catch (...) { return {}; }
                    };
                    std::string iconPath = appIcon;
                    if (iconPath.empty()) iconPath = hintStr("image-path");
                    if (iconPath.empty()) iconPath = hintStr("image_path");
                    if (iconPath.rfind("file://", 0) == 0) iconPath = iconPath.substr(7);
                    for (const char* key : {"image-data", "image_data", "icon_data"}) {
                        auto it = hints.find(key);
                        if (it == hints.end()) continue;
                        try {
                            using ImgT = sdbus::Struct<int32_t, int32_t, int32_t, bool, int32_t, int32_t, std::vector<uint8_t>>;
                            auto img = it->second.get<ImgT>();
                            int w = img.get<0>(), h = img.get<1>(), rs = img.get<2>();
                            bool alpha = img.get<3>();
                            int ch = img.get<5>();
                            const auto& d = img.get<6>();
                            if (w > 0 && h > 0 && w <= 512 && h <= 512 && ch >= 3 &&
                                d.size() >= static_cast<size_t>(rs) * static_cast<size_t>(h - 1) + static_cast<size_t>(w) * static_cast<size_t>(ch)) {
                                item.pixW = w;
                                item.pixH = h;
                                item.pixRgba.resize(static_cast<size_t>(w) * h * 4);
                                for (int y = 0; y < h; ++y) {
                                    for (int x = 0; x < w; ++x) {
                                        const uint8_t* s = d.data() + static_cast<size_t>(y) * rs + static_cast<size_t>(x) * ch;
                                        uint8_t* o = item.pixRgba.data() + (static_cast<size_t>(y) * w + x) * 4;
                                        o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
                                        o[3] = (alpha && ch >= 4) ? s[3] : 255;
                                    }
                                }
                                item.iconRev = ++iconRevCounter_;
                            }
                        } catch (...) {}
                        break;
                    }
                    if (iconPath.empty() && item.pixRgba.empty() && resolveAppIcon) {
                        iconPath = resolveAppIcon(hintStr("desktop-entry"), item.appName);
                    }
                    item.iconPath = iconPath;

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
                    writeLockSnapshot();
                    if (onChanged) onChanged();
                    return id;
                }),
            sdbus::registerMethod("CloseNotification").implementedAs([this](uint32_t id) {
                dismissNotif(id);
            }),
            sdbus::registerSignal("NotificationClosed").withParameters<uint32_t, uint32_t>(),
            sdbus::registerSignal("ActionInvoked").withParameters<uint32_t, std::string>()
        ).forInterface(iface);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "NotifService: vtable setup failed: %s\n", e.what());
        object_.reset();
        return false;
    }

    // If the name is still held by a dying/other daemon, keep watching and take it over once vacated.
    try {
        ownerWatch_ = sdbus::createProxy(*conn_, sdbus::ServiceName{"org.freedesktop.DBus"},
                                         sdbus::ObjectPath{"/org/freedesktop/DBus"});
        ownerWatch_->uponSignal("NameOwnerChanged")
            .onInterface("org.freedesktop.DBus")
            .call([this](const std::string& name, const std::string& /*oldOwner*/, const std::string& newOwner) {
                if (name == "org.freedesktop.Notifications" && newOwner.empty() && !registered_) {
                    tryRequestName();
                }
            });
    } catch (...) {}

    if (!tryRequestName()) {
        std::fprintf(stderr, "NotifService: org.freedesktop.Notifications is held by another daemon; "
                             "will take over when it exits\n");
    }
    writeLockSnapshot();
    return registered_;
}

bool NotifService::tryRequestName() {
    if (!conn_ || registered_) return registered_;
    try {
        conn_->requestName(sdbus::ServiceName{"org.freedesktop.Notifications"});
        registered_ = true;
    } catch (...) {
        registered_ = false;
    }
    return registered_;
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
        writeLockSnapshot();
        if (onChanged) onChanged();
    }
}

void NotifService::clearAll() {
    if (notifs_.empty() && unread_ == 0) return;
    notifs_.clear();
    unread_ = 0;
    writeLockSnapshot();
    if (onChanged) onChanged();
}

void NotifService::triggerTestNotification() {
    NotifItem item;
    item.id = nextId_++;
    item.appName = "Dynamic Notch";
    item.summary = "Native C++20 Notification";
    item.body = "Real D-Bus notification pipeline active.";
    item.time = currentTimeHHMM();
    item.timestampSec = static_cast<int64_t>(std::time(nullptr));
    notifs_.insert(notifs_.begin(), item);
    if (notifs_.size() > 50) notifs_.resize(50);
    unread_++;
    activePopup_ = item;
    if (!dnd_ && onPopupNotif) onPopupNotif();
    writeLockSnapshot();
    if (onChanged) onChanged();
}

} // namespace dn
