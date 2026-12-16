#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <vector>

namespace dn {

struct TrayMenuEntry {
    int32_t id = 0;
    std::string label;
    bool enabled = true;
    bool visible = true;
    bool isSeparator = false;
    std::string toggleType; // "" | "checkmark" | "radio"
    int32_t toggleState = -1; // -1=indeterminate, 0=off, 1=on
    std::vector<TrayMenuEntry> children;
};

struct TrayItem {
    std::string serviceKey;      // "<busName><objectPath>"
    std::string service;         // D-Bus unique or well-known name
    std::string objectPath;      // e.g. "/StatusNotifierItem"
    std::string id;
    std::string title;
    std::string status = "Active";
    std::string iconName;        // resolved absolute file path OR Freedesktop icon name
    std::string iconThemePath;
    std::string menuPath;        // e.g. "/MenuBar" or "/org/ayatana/NotificationItem/steam/Menu"
    bool itemIsMenu = false;
    bool hasMenu = false;

    // Fallback raw RGBA8888 pixmap decoded from SNI IconPixmap (a(iiay))
    int pixmapW = 0;
    int pixmapH = 0;
    std::vector<uint8_t> pixmapRgba;
    uint64_t iconRev = 1;
};

// System Tray service implementing org.kde.StatusNotifierWatcher (when standalone)
// + StatusNotifierHost client (when another watcher is active) + com.canonical.dbusmenu.
// Pure event-driven D-Bus (0% idle CPU).
class TrayService {
public:
    ~TrayService();

    bool init(sdbus::IConnection& conn);
    void shutdown();

    const std::vector<TrayItem>& items() const { return items_; }
    size_t count() const { return items_.size(); }

    void activate(size_t index, int x, int y);
    void secondaryActivate(size_t index, int x, int y);
    void contextMenu(size_t index, int x, int y);
    void scroll(size_t index, int delta, bool horizontal = false);

    // Fetches top-level (+ 1-level submenu) com.canonical.dbusmenu entries for item at `index`
    std::vector<TrayMenuEntry> fetchMenu(size_t index);
    void triggerMenuItem(size_t index, int32_t menuItemId);

    std::function<void()> onChanged;

private:
    struct ItemSlot {
        std::string key;
        std::string service;
        std::string objectPath;
        std::unique_ptr<sdbus::IProxy> proxy;
    };

    bool tryBecomeWatcher();
    void connectToExternalWatcher();
    void addItemByKey(const std::string& rawItem, const std::string& senderFallback = "");
    void removeItemByKey(const std::string& key);
    void removeItemsForOwner(const std::string& busName);
    void refreshItemProperties(const std::string& key);
    static std::string resolveThemeIconFile(const std::string& themePath, const std::string& iconName);
    static std::string stripMnemonic(const std::string& raw);

    sdbus::IConnection* conn_ = nullptr;
    bool ownsWatcher_ = false;
    std::string hostServiceName_;

    std::unique_ptr<sdbus::IObject> watcherObj_;
    std::unique_ptr<sdbus::IProxy> externalWatcherProxy_;
    std::unique_ptr<sdbus::IProxy> dbusProxy_;

    std::vector<std::string> registeredKeys_;
    std::vector<ItemSlot> slots_;
    std::vector<TrayItem> items_;
};

} // namespace dn
