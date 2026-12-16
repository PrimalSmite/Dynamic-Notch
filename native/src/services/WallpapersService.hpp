#pragma once

#include "../core/EventLoop.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dn {

struct WallpaperFolder {
    std::string name;
    std::string path; // "" means All
    int count = 0;
};

// XDG-aware wallpaper scanner, selector, async thumbnail cache, and awww/swww/hyprpaper applier.
// Matches services/Wallpapers.qml with zero UI-thread blocking and 0% idle CPU.
class WallpapersService {
public:
    ~WallpapersService();

    void init(EventLoop& loop);
    void shutdown();

    void refresh();
    void apply(const std::string& path);
    std::string pickRandom();
    void pickFolderDialog();
    void pickFileDialog();
    void cycleFolder();

    const std::vector<std::string>& allWalls() const { return allWalls_; }
    const std::vector<WallpaperFolder>& folders() const { return folders_; }
    const std::string& selectedFolder() const { return selectedFolder_; }
    void setSelectedFolder(const std::string& folder);
    const std::string& currentWall() const { return currentWall_; }
    bool scanning() const { return scanning_.load(); }
    bool pickerAvailable() const { return pickerAvailable_; }
    const std::string& pickerHint() const { return pickerHint_; }

    // Filtered list by selectedFolder and optional search query
    std::vector<std::string> filteredWalls(const std::string& query) const;

    // Returns cached 280x175 thumbnail path if ready on disk, otherwise queues background generation
    // and returns "" (onChanged fires when ready).
    std::string getOrRequestThumb(const std::string& wallPath);

    std::function<void()> onChanged;

private:
    void loadSavedState();
    void rebuildFolders();
    void startScanAsync();
    void thumbWorkerLoop();
    void handleWakeFd(short revents);
    void notifyMainThread();

    void startPickerProc(bool isFolder);
    void handlePickerReadable(short revents);
    void stopPickerProc();
    void showPickerHint(const std::string& msg);

    static std::string thumbCacheKey(const std::string& path);
    static void writeFileAtomic(const std::string& path, const std::string& content);

    EventLoop* loop_ = nullptr;
    int wakeFd_ = -1;
    uint64_t hintTimerId_ = 0;

    std::string cacheDir_;
    std::string thumbDir_;
    std::string stateFile_;
    std::string dirFile_;
    std::string legacyStateFile_;
    std::string legacyDirFile_;

    std::string currentWall_;
    std::string customDir_;
    std::string selectedFolder_;
    bool pickerAvailable_ = false;
    std::string pickerHint_;

    std::vector<std::string> allWalls_;
    std::vector<WallpaperFolder> folders_;

    // Async scan state
    std::atomic<bool> scanning_{false};
    std::mutex scanMutex_;
    bool scanResultReady_ = false;
    std::vector<std::string> scanResult_;
    std::thread scanThread_;

    // Async thumbnail worker (gdk-pixbuf resize to 280x175 JPEG)
    std::mutex thumbMutex_;
    std::condition_variable thumbCv_;
    bool thumbStop_ = false;
    std::deque<std::string> thumbQueue_;
    std::unordered_set<std::string> thumbPending_;
    std::unordered_map<std::string, std::string> thumbReadyMap_;
    bool thumbAnyFinished_ = false;
    std::thread thumbThread_;

    // Async zenity/kdialog picker
    pid_t pickerPid_ = -1;
    int pickerFd_ = -1;
    bool pickerIsFolder_ = true;
    std::string pickerBuf_;
};

} // namespace dn
