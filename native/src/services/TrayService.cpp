#include "TrayService.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <map>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

static constexpr const char* kWatcherService = "org.kde.StatusNotifierWatcher";
static constexpr const char* kWatcherPath = "/StatusNotifierWatcher";
static constexpr const char* kWatcherIface = "org.kde.StatusNotifierWatcher";
static constexpr const char* kItemIface = "org.kde.StatusNotifierItem";
static constexpr const char* kDbusMenuIface = "com.canonical.dbusmenu";

using SniPixmap = sdbus::Struct<int32_t, int32_t, std::vector<uint8_t>>;
using SniPixmapList = std::vector<SniPixmap>;
using DbusMenuLayoutNode = sdbus::Struct<int32_t, std::map<std::string, sdbus::Variant>, std::vector<sdbus::Variant>>;

TrayService::~TrayService() {
    shutdown();
}

void TrayService::shutdown() {
    slots_.clear();
    items_.clear();
    registeredKeys_.clear();
    externalWatcherProxy_.reset();
    dbusProxy_.reset();
    watcherObj_.reset();
    if (conn_) {
        if (ownsWatcher_) {
            try {
                conn_->releaseName(sdbus::ServiceName{kWatcherService});
            } catch (...) {}
        }
        if (!hostServiceName_.empty()) {
            try {
                conn_->releaseName(sdbus::ServiceName{hostServiceName_});
            } catch (...) {}
        }
    }
    ownsWatcher_ = false;
    hostServiceName_.clear();
    conn_ = nullptr;
}

std::string TrayService::stripMnemonic(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '_') {
            if (i + 1 < raw.size() && raw[i + 1] == '_') {
                out.push_back('_');
                ++i;
            }
            continue;
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string TrayService::resolveThemeIconFile(const std::string& themePath, const std::string& iconName) {
    if (themePath.empty() || iconName.empty()) return {};
    std::error_code ec;
    if (!fs::is_directory(themePath, ec)) return {};

    static const char* kExts[] = {".svg", ".png", ".xpm"};
    // 1. Direct file inside themePath (e.g. ~/.local/share/Steam/public/steam_tray_mono.png)
    for (const char* ext : kExts) {
        fs::path direct = fs::path(themePath) / (iconName + ext);
        if (fs::is_regular_file(direct, ec)) return direct.string();
    }
    fs::path exact = fs::path(themePath) / iconName;
    if (fs::is_regular_file(exact, ec)) return exact.string();

    // 2. Shallow search inside themePath (e.g. hicolor/24x24/apps/<iconName>.png)
    for (auto it = fs::recursive_directory_iterator(themePath, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it.depth() > 4) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        std::string stem = it->path().stem().string();
        if (stem == iconName) {
            std::string ext = it->path().extension().string();
            if (ext == ".svg" || ext == ".png" || ext == ".xpm") {
                return it->path().string();
            }
        }
    }
    return {};
}

static bool decodeBestSniPixmap(const SniPixmapList& pixmaps, int& outW, int& outH, std::vector<uint8_t>& outRgba) {
    if (pixmaps.empty()) return false;
    const SniPixmap* best = nullptr;
    int bestScore = 1000000;
    for (const auto& pm : pixmaps) {
        int w = pm.get<0>();
        int h = pm.get<1>();
        const auto& bytes = pm.get<2>();
        if (w <= 0 || h <= 0) continue;
        if (bytes.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) continue;
        // Prefer size closest to 32px, with slight preference for >= 24px over tiny 16px
        int score = std::abs(w - 32) + (w < 24 ? 20 : 0);
        if (score < bestScore) {
            bestScore = score;
            best = &pm;
        }
    }
    if (!best) return false;

    int w = best->get<0>();
    int h = best->get<1>();
    const auto& src = best->get<2>();
    size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    outRgba.resize(count * 4);
    // SNI IconPixmap is ARGB32 in network byte order (big-endian: A, R, G, B)
    for (size_t i = 0; i < count; ++i) {
        uint8_t a = src[i * 4 + 0];
        uint8_t r = src[i * 4 + 1];
        uint8_t g = src[i * 4 + 2];
        uint8_t b = src[i * 4 + 3];
        outRgba[i * 4 + 0] = r;
        outRgba[i * 4 + 1] = g;
        outRgba[i * 4 + 2] = b;
        outRgba[i * 4 + 3] = a;
    }
    outW = w;
    outH = h;
    return true;
}

bool TrayService::init(sdbus::IConnection& conn) {
    conn_ = &conn;

    // Register a unique StatusNotifierHost bus name so apps know a host is present
    hostServiceName_ = "org.kde.StatusNotifierHost-" + std::to_string(getpid());
    try {
        conn_->requestName(sdbus::ServiceName{hostServiceName_});
    } catch (...) {
        hostServiceName_.clear();
    }

    // Subscribe to NameOwnerChanged to clean up vanished tray apps (and promote to Watcher if external exits)
    try {
        dbusProxy_ = sdbus::createProxy(*conn_,
                                        sdbus::ServiceName{"org.freedesktop.DBus"},
                                        sdbus::ObjectPath{"/org/freedesktop/DBus"});
        dbusProxy_->uponSignal("NameOwnerChanged")
            .onInterface("org.freedesktop.DBus")
            .call([this](const std::string& name, const std::string& oldOwner, const std::string& newOwner) {
                if (newOwner.empty() && !oldOwner.empty()) {
                    removeItemsForOwner(name);
                    if (name != oldOwner) removeItemsForOwner(oldOwner);
                    if (!ownsWatcher_ && name == kWatcherService) {
                        externalWatcherProxy_.reset();
                        tryBecomeWatcher();
                    }
                }
            });
    } catch (const std::exception& e) {
        std::fprintf(stderr, "TrayService: DBus NameOwnerChanged setup failed: %s\n", e.what());
    }

    if (!tryBecomeWatcher()) {
        connectToExternalWatcher();
    }
    return true;
}

bool TrayService::tryBecomeWatcher() {
    if (!conn_ || ownsWatcher_) return ownsWatcher_;
    try {
        watcherObj_ = sdbus::createObject(*conn_, sdbus::ObjectPath{kWatcherPath});
        const sdbus::InterfaceName iface{kWatcherIface};
        watcherObj_->addVTable(
            sdbus::registerMethod("RegisterStatusNotifierItem").implementedAs([this](const std::string& service) {
                std::string sender;
                if (auto msg = watcherObj_->getCurrentlyProcessedMessage(); msg.isValid()) {
                    sender = msg.getSender();
                }
                addItemByKey(service, sender);
            }),
            sdbus::registerMethod("RegisterStatusNotifierHost").implementedAs([this](const std::string& /*service*/) {
                if (watcherObj_) {
                    try {
                        watcherObj_->emitSignal("StatusNotifierHostRegistered").onInterface(kWatcherIface);
                    } catch (...) {}
                }
            }),
            sdbus::registerProperty("RegisteredStatusNotifierItems").withGetter([this]() {
                return registeredKeys_;
            }),
            sdbus::registerProperty("IsStatusNotifierHostRegistered").withGetter([]() {
                return true;
            }),
            sdbus::registerProperty("ProtocolVersion").withGetter([]() {
                return int32_t{0};
            }),
            sdbus::registerSignal("StatusNotifierItemRegistered").withParameters<std::string>("service"),
            sdbus::registerSignal("StatusNotifierItemUnregistered").withParameters<std::string>("service"),
            sdbus::registerSignal("StatusNotifierHostRegistered")
        ).forInterface(iface);

        conn_->requestName(sdbus::ServiceName{kWatcherService});
        ownsWatcher_ = true;
        return true;
    } catch (...) {
        watcherObj_.reset();
        ownsWatcher_ = false;
        return false;
    }
}

void TrayService::connectToExternalWatcher() {
    if (!conn_) return;
    try {
        externalWatcherProxy_ = sdbus::createProxy(*conn_,
                                                   sdbus::ServiceName{kWatcherService},
                                                   sdbus::ObjectPath{kWatcherPath});
        externalWatcherProxy_->uponSignal("StatusNotifierItemRegistered")
            .onInterface(kWatcherIface)
            .call([this](const std::string& item) {
                addItemByKey(item);
            });
        externalWatcherProxy_->uponSignal("StatusNotifierItemUnregistered")
            .onInterface(kWatcherIface)
            .call([this](const std::string& item) {
                removeItemByKey(item);
            });

        if (!hostServiceName_.empty()) {
            try {
                externalWatcherProxy_->callMethod("RegisterStatusNotifierHost")
                    .onInterface(kWatcherIface)
                    .withArguments(hostServiceName_);
            } catch (...) {}
        }

        auto existing = externalWatcherProxy_->getProperty("RegisteredStatusNotifierItems")
                            .onInterface(kWatcherIface)
                            .get<std::vector<std::string>>();
        for (const auto& key : existing) {
            addItemByKey(key);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "TrayService: external StatusNotifierWatcher connect failed: %s\n", e.what());
        externalWatcherProxy_.reset();
    }
}

void TrayService::addItemByKey(const std::string& rawItem, const std::string& senderFallback) {
    if (!conn_ || rawItem.empty()) return;

    std::string service;
    std::string objPath;
    if (rawItem[0] == '/') {
        service = senderFallback;
        objPath = rawItem;
    } else {
        auto slash = rawItem.find('/');
        if (slash != std::string::npos) {
            service = rawItem.substr(0, slash);
            objPath = rawItem.substr(slash);
        } else {
            service = rawItem;
            objPath = "/StatusNotifierItem";
        }
    }
    if (service.empty() || objPath.empty()) return;

    std::string key = service + objPath;
    if (std::find(registeredKeys_.begin(), registeredKeys_.end(), key) != registeredKeys_.end()) {
        refreshItemProperties(key);
        return;
    }

    ItemSlot slot;
    slot.key = key;
    slot.service = service;
    slot.objectPath = objPath;

    try {
        slot.proxy = sdbus::createProxy(*conn_,
                                        sdbus::ServiceName{service},
                                        sdbus::ObjectPath{objPath});
        auto setupRefresh = [this, key]() {
            refreshItemProperties(key);
        };
        slot.proxy->uponSignal("NewIcon").onInterface(kItemIface).call(setupRefresh);
        slot.proxy->uponSignal("NewAttentionIcon").onInterface(kItemIface).call(setupRefresh);
        slot.proxy->uponSignal("NewTitle").onInterface(kItemIface).call(setupRefresh);
        slot.proxy->uponSignal("NewToolTip").onInterface(kItemIface).call(setupRefresh);
        slot.proxy->uponSignal("NewStatus").onInterface(kItemIface).call([this, key](const std::string& /*st*/) {
            refreshItemProperties(key);
        });
        slot.proxy->uponSignal("PropertiesChanged")
            .onInterface("org.freedesktop.DBus.Properties")
            .call([this, key](const std::string& iface,
                              const std::map<std::string, sdbus::Variant>&,
                              const std::vector<std::string>&) {
                if (iface == kItemIface) refreshItemProperties(key);
            });
    } catch (...) {
        return;
    }

    registeredKeys_.push_back(key);
    slots_.push_back(std::move(slot));

    TrayItem item;
    item.serviceKey = key;
    item.service = service;
    item.objectPath = objPath;
    items_.push_back(std::move(item));

    refreshItemProperties(key);

    if (ownsWatcher_ && watcherObj_) {
        try {
            watcherObj_->emitSignal("StatusNotifierItemRegistered").onInterface(kWatcherIface).withArguments(key);
        } catch (...) {}
    }
}

void TrayService::removeItemByKey(const std::string& key) {
    bool removed = false;
    registeredKeys_.erase(std::remove(registeredKeys_.begin(), registeredKeys_.end(), key), registeredKeys_.end());
    for (size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].key == key) {
            slots_.erase(slots_.begin() + static_cast<ptrdiff_t>(i));
            removed = true;
            break;
        }
    }
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].serviceKey == key) {
            items_.erase(items_.begin() + static_cast<ptrdiff_t>(i));
            removed = true;
            break;
        }
    }
    if (removed) {
        if (ownsWatcher_ && watcherObj_) {
            try {
                watcherObj_->emitSignal("StatusNotifierItemUnregistered").onInterface(kWatcherIface).withArguments(key);
            } catch (...) {}
        }
        if (onChanged) onChanged();
    }
}

void TrayService::removeItemsForOwner(const std::string& busName) {
    if (busName.empty()) return;
    std::vector<std::string> toRemove;
    for (const auto& s : slots_) {
        if (s.service == busName) toRemove.push_back(s.key);
    }
    for (const auto& k : toRemove) {
        removeItemByKey(k);
    }
}

void TrayService::refreshItemProperties(const std::string& key) {
    ItemSlot* slot = nullptr;
    TrayItem* item = nullptr;
    for (size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].key == key) {
            slot = &slots_[i];
            break;
        }
    }
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].serviceKey == key) {
            item = &items_[i];
            break;
        }
    }
    if (!slot || !slot->proxy || !item) return;

    std::map<std::string, sdbus::Variant> props;
    try {
        slot->proxy->callMethod("GetAll")
            .onInterface("org.freedesktop.DBus.Properties")
            .withArguments(std::string(kItemIface))
            .storeResultsTo(props);
    } catch (...) {
        return;
    }

    auto getStr = [&](const char* name) -> std::string {
        auto it = props.find(name);
        if (it == props.end()) return {};
        try { return it->second.get<std::string>(); } catch (...) { return {}; }
    };

    std::string id = getStr("Id");
    std::string title = getStr("Title");
    std::string status = getStr("Status");
    std::string iconName = getStr("IconName");
    std::string attIconName = getStr("AttentionIconName");
    std::string themePath = getStr("IconThemePath");

    if (!id.empty()) item->id = id;
    if (!title.empty()) item->title = title;
    if (!status.empty()) item->status = status;
    item->iconThemePath = themePath;

    if (auto it = props.find("ItemIsMenu"); it != props.end()) {
        try { item->itemIsMenu = it->second.get<bool>(); } catch (...) {}
    }
    if (auto it = props.find("Menu"); it != props.end()) {
        try {
            item->menuPath = static_cast<std::string>(it->second.get<sdbus::ObjectPath>());
            item->hasMenu = !item->menuPath.empty() && item->menuPath != "/";
        } catch (...) {}
    }

    bool useAttention = (item->status == "NeedsAttention");
    std::string effectiveIcon = (useAttention && !attIconName.empty()) ? attIconName : iconName;
    if (!themePath.empty() && !effectiveIcon.empty() && effectiveIcon[0] != '/') {
        std::string resolved = resolveThemeIconFile(themePath, effectiveIcon);
        if (!resolved.empty()) effectiveIcon = resolved;
    }
    item->iconName = effectiveIcon;

    // Decode IconPixmap (or AttentionIconPixmap) as fallback/primary RGBA texture
    bool decodedPixmap = false;
    if (useAttention) {
        if (auto it = props.find("AttentionIconPixmap"); it != props.end()) {
            try {
                auto list = it->second.get<SniPixmapList>();
                decodedPixmap = decodeBestSniPixmap(list, item->pixmapW, item->pixmapH, item->pixmapRgba);
            } catch (...) {}
        }
    }
    if (!decodedPixmap) {
        if (auto it = props.find("IconPixmap"); it != props.end()) {
            try {
                auto list = it->second.get<SniPixmapList>();
                decodedPixmap = decodeBestSniPixmap(list, item->pixmapW, item->pixmapH, item->pixmapRgba);
            } catch (...) {}
        }
    }
    if (decodedPixmap) {
        item->iconRev++;
    }

    if (onChanged) onChanged();
}

void TrayService::activate(size_t index, int x, int y) {
    if (index >= slots_.size() || !slots_[index].proxy) return;
    try {
        slots_[index].proxy->callMethod("Activate")
            .onInterface(kItemIface)
            .withArguments(int32_t{x}, int32_t{y})
            .dontExpectReply();
    } catch (...) {}
}

void TrayService::secondaryActivate(size_t index, int x, int y) {
    if (index >= slots_.size() || !slots_[index].proxy) return;
    try {
        slots_[index].proxy->callMethod("SecondaryActivate")
            .onInterface(kItemIface)
            .withArguments(int32_t{x}, int32_t{y})
            .dontExpectReply();
    } catch (...) {}
}

void TrayService::contextMenu(size_t index, int x, int y) {
    if (index >= slots_.size() || !slots_[index].proxy) return;
    try {
        slots_[index].proxy->callMethod("ContextMenu")
            .onInterface(kItemIface)
            .withArguments(int32_t{x}, int32_t{y})
            .dontExpectReply();
    } catch (...) {}
}

void TrayService::scroll(size_t index, int delta, bool horizontal) {
    if (index >= slots_.size() || !slots_[index].proxy) return;
    try {
        slots_[index].proxy->callMethod("Scroll")
            .onInterface(kItemIface)
            .withArguments(int32_t{delta}, std::string(horizontal ? "horizontal" : "vertical"))
            .dontExpectReply();
    } catch (...) {}
}

static void parseDbusMenuNode(const DbusMenuLayoutNode& node, std::vector<TrayMenuEntry>& out, int depth) {
    const auto& children = node.get<2>();
    for (const auto& childVar : children) {
        DbusMenuLayoutNode child;
        try {
            child = childVar.get<DbusMenuLayoutNode>();
        } catch (...) {
            continue;
        }
        TrayMenuEntry entry;
        entry.id = child.get<0>();
        const auto& props = child.get<1>();

        if (auto it = props.find("visible"); it != props.end()) {
            try { entry.visible = it->second.get<bool>(); } catch (...) {}
        }
        if (!entry.visible) continue;

        if (auto it = props.find("enabled"); it != props.end()) {
            try { entry.enabled = it->second.get<bool>(); } catch (...) {}
        }
        if (auto it = props.find("type"); it != props.end()) {
            try { entry.isSeparator = (it->second.get<std::string>() == "separator"); } catch (...) {}
        }
        if (auto it = props.find("label"); it != props.end()) {
            try { entry.label = it->second.get<std::string>(); } catch (...) {}
        }
        if (auto it = props.find("toggle-type"); it != props.end()) {
            try { entry.toggleType = it->second.get<std::string>(); } catch (...) {}
        }
        if (auto it = props.find("toggle-state"); it != props.end()) {
            try { entry.toggleState = it->second.get<int32_t>(); } catch (...) {}
        }

        if (!entry.isSeparator && entry.label.empty()) continue;
        if (depth < 1) {
            parseDbusMenuNode(child, entry.children, depth + 1);
        }
        out.push_back(std::move(entry));
    }
}

std::vector<TrayMenuEntry> TrayService::fetchMenu(size_t index) {
    std::vector<TrayMenuEntry> result;
    if (!conn_ || index >= items_.size() || !items_[index].hasMenu) return result;
    const auto& item = items_[index];

    try {
        auto menuProxy = sdbus::createProxy(*conn_,
                                            sdbus::ServiceName{item.service},
                                            sdbus::ObjectPath{item.menuPath});
        try {
            bool needUpdate = false;
            menuProxy->callMethod("AboutToShow")
                .onInterface(kDbusMenuIface)
                .withArguments(int32_t{0})
                .storeResultsTo(needUpdate);
        } catch (...) {}

        uint32_t revision = 0;
        DbusMenuLayoutNode root;
        std::vector<std::string> propNames = {
            "label", "enabled", "visible", "type", "toggle-type", "toggle-state", "children-display"
        };
        menuProxy->callMethod("GetLayout")
            .onInterface(kDbusMenuIface)
            .withArguments(int32_t{0}, int32_t{2}, propNames)
            .storeResultsTo(revision, root);

        parseDbusMenuNode(root, result, 0);
        for (auto& e : result) {
            e.label = stripMnemonic(e.label);
            for (auto& c : e.children) {
                c.label = stripMnemonic(c.label);
            }
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "TrayService: fetchMenu failed for %s: %s\n", item.serviceKey.c_str(), e.what());
    }
    return result;
}

void TrayService::triggerMenuItem(size_t index, int32_t menuItemId) {
    if (!conn_ || index >= items_.size() || !items_[index].hasMenu) return;
    const auto& item = items_[index];
    try {
        auto menuProxy = sdbus::createProxy(*conn_,
                                            sdbus::ServiceName{item.service},
                                            sdbus::ObjectPath{item.menuPath});
        uint32_t ts = static_cast<uint32_t>(std::time(nullptr));
        menuProxy->callMethod("Event")
            .onInterface(kDbusMenuIface)
            .withArguments(menuItemId, std::string("clicked"), sdbus::Variant{std::string("")}, ts)
            .dontExpectReply();
    } catch (...) {}
}

} // namespace dn
