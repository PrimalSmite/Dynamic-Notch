#pragma once

#include "../core/EventLoop.hpp"
#include "PrefsService.hpp"
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dn {

struct DesktopApp {
    std::string id;          // desktop id without .desktop
    std::string name;
    std::string genericName;
    std::string comment;
    std::string icon;        // icon name or absolute path
    std::string exec;        // raw Exec line
    std::string workDir;     // optional Path=
    std::string keywords;
    bool terminal = false;
    bool pinned = false;
    bool userDeletable = false;
};

// XDG .desktop application scanner, launcher, pin/hide/delete manager, AppImage/executable installer, and usage ranker.
class AppsService {
public:
    ~AppsService();

    void init(EventLoop& loop, PrefsService& prefs);
    void shutdown();
    void rescan();

    const std::vector<DesktopApp>& allApps() const { return visibleApps_; }
    std::vector<const DesktopApp*> hiddenApps() const;
    size_t hiddenCount() const { return hiddenSet_.size(); }
    std::vector<const DesktopApp*> search(const std::string& query, size_t limit = 40) const;

    bool isHidden(const std::string& id) const;
    bool isPinned(const std::string& id) const;
    bool isUserDeletable(const std::string& id) const;
    int score(const std::string& id) const;

    void launch(const DesktopApp& app);
    void togglePin(const std::string& id);
    void hideApp(const std::string& id);
    void unhideApp(const std::string& id);
    bool removeUserApp(const std::string& id);

    // Drag & drop AppImage / executable installation (async worker, wakes EventLoop via eventfd)
    void installDroppedFiles(const std::vector<std::string>& paths);
    bool isInstalling() const { return installing_; }
    const std::string& lastStatusMsg() const { return lastStatusMsg_; }
    bool lastStatusIsError() const { return lastStatusIsError_; }
    void clearStatus() { lastStatusMsg_.clear(); lastStatusIsError_ = false; }

    std::function<void()> onChanged;

    // Helpers (public for unit/self-testing)
    static bool parseDesktopFile(const std::string& path, const std::string& id, DesktopApp& out);
    static std::vector<std::string> buildExecArgv(const std::string& execLine);
    static std::vector<std::string> parseUriList(const std::string& uriList);
    static bool isInstallableFile(const std::string& path);
    static bool runSelfTest();

private:
    void rebuildVisibleList();
    void handleWakeFd(short revents);
    void notifyMainThread();
    bool installSingleFile(const std::string& srcPath, std::string& outName, std::string& outAction, std::string& outErr);
    static std::string normId(const std::string& id);
    static bool isSafeDesktopId(const std::string& id);
    static std::string slugify(const std::string& s);
    static std::string cleanFilenameTitle(const std::string& path);

    EventLoop* loop_ = nullptr;
    PrefsService* prefs_ = nullptr;
    int wakeFd_ = -1;

    std::vector<DesktopApp> rawApps_;
    std::vector<DesktopApp> visibleApps_;
    std::unordered_set<std::string> pinSet_;
    std::vector<std::string> pinOrder_;
    std::unordered_set<std::string> hiddenSet_;
    std::vector<std::string> hiddenOrder_;
    std::unordered_set<std::string> userDeletableSet_;
    std::unordered_map<std::string, int> usage_;

    bool installing_ = false;
    std::string lastStatusMsg_;
    bool lastStatusIsError_ = false;

    std::mutex installMutex_;
    bool installFinished_ = false;
    std::string pendingStatusMsg_;
    bool pendingStatusError_ = false;
    std::thread installThread_;
};

} // namespace dn
