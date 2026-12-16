#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <sys/types.h>
#include <vector>

namespace dn {

struct ClipboardEntry {
    std::string id;
    std::string preview;    // raw cliphist preview after tab
    std::string text;       // display text (for images: "label sizeLabel")
    std::string lower;      // lowercased text for search
    bool isImage = false;
    std::string label;      // e.g. "png 1920×1080"
    std::string sizeLabel;  // e.g. "124 KiB"
    std::string thumbPath;  // absolute PNG path if materialized on disk, else ""
};

// Event-driven Wayland clipboard watcher (`wl-paste --watch`, 0% idle CPU)
// + async `cliphist` history & thumbnail cache manager matching services/Clipboard.qml.
class ClipboardService {
public:
    ~ClipboardService();

    void init(EventLoop& loop);
    void shutdown();

    bool available() const { return available_; }
    bool cliphistAvailable() const { return cliphistAvailable_; }
    const std::string& lastKind() const { return lastKind_; }       // "text" | "image" | "url" | "color"
    const std::string& lastPreview() const { return lastPreview_; }
    const std::string& lastUrl() const { return lastUrl_; }
    const std::string& lastColorHex() const { return lastColorHex_; }
    Color lastColor() const { return lastColor_; }

    // Panel history API (zero work when panel is closed)
    void setSurfaceOpen(bool open);
    bool surfaceOpen() const { return surfaceOpen_; }
    void refresh();
    const std::vector<ClipboardEntry>& entries() const { return entries_; }
    size_t count() const { return entries_.size(); }
    std::vector<const ClipboardEntry*> search(const std::string& query) const;

    void copyEntry(const std::string& id);
    void removeEntry(const std::string& id);
    void wipe();

    void suppressForMs(int ms);
    void openLastUrl() const;

    std::function<void()> onCopied;
    std::function<void()> onEntriesChanged;

private:
    void handleWatchReadable(short revents);
    void processEventLine(const std::string& line);

    // Async cliphist workers
    void startListProc();
    void handleListReadable(short revents);
    void finishListProc();
    void stopListProc();

    void startThumbProc();
    void handleThumbReadable(short revents);
    void stopThumbProc();
    void refreshThumbPaths();

    void pumpDeletes();
    void handleDelReadable(short revents);
    void stopDelProc();

    void promoteLocal(const std::string& id);
    void flushPromotion();
    static bool isDigits(const std::string& s);

    EventLoop* loop_ = nullptr;

    // wl-paste --watch child
    pid_t watchPid_ = -1;
    int watchFd_ = -1;
    std::string watchBuf_;

    // async `cliphist list` child
    pid_t listPid_ = -1;
    int listFd_ = -1;
    std::string listBuf_;
    uint64_t gen_ = 0;
    uint64_t listRunGen_ = 0;

    // async thumbnail cache warmer
    pid_t thumbPid_ = -1;
    int thumbFd_ = -1;

    // sequential delete / wipe child
    pid_t delPid_ = -1;
    int delFd_ = -1;
    std::vector<std::string> delQueue_;
    bool wipeQueued_ = false;

    uint64_t debounceTimerId_ = 0;
    uint64_t promoteTimerId_ = 0;

    bool available_ = false;
    bool cliphistAvailable_ = false;
    bool primed_ = false;
    bool surfaceOpen_ = false;
    bool dirty_ = true;
    bool pendingRefresh_ = false;
    uint64_t suppressUntilMs_ = 0;

    std::string thumbDir_;
    std::vector<ClipboardEntry> entries_;

    std::string promoteId_;
    std::string promotePreview_;

    std::string lastKind_ = "text";
    std::string lastPreview_;
    std::string lastUrl_;
    std::string lastColorHex_;
    Color lastColor_ = Color::rgba(0, 0, 0, 0);
};

} // namespace dn
