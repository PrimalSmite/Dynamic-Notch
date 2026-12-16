#pragma once

#include "PrefsService.hpp"
#include <string>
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
};

// XDG .desktop application scanner, launcher, pin/hide manager, and usage-frequency ranker.
class AppsService {
public:
    void init(PrefsService& prefs);
    void rescan();

    const std::vector<DesktopApp>& allApps() const { return visibleApps_; }
    std::vector<const DesktopApp*> hiddenApps() const;
    size_t hiddenCount() const { return hiddenSet_.size(); }
    std::vector<const DesktopApp*> search(const std::string& query, size_t limit = 40) const;

    bool isHidden(const std::string& id) const;
    bool isPinned(const std::string& id) const;
    int score(const std::string& id) const;

    void launch(const DesktopApp& app);
    void togglePin(const std::string& id);
    void hideApp(const std::string& id);
    void unhideApp(const std::string& id);

    // Parses a single .desktop file (public for unit/self-testing)
    static bool parseDesktopFile(const std::string& path, const std::string& id, DesktopApp& out);
    static std::vector<std::string> buildExecArgv(const std::string& execLine);
    static bool runSelfTest();

private:
    void rebuildVisibleList();
    static std::string normId(const std::string& id);

    PrefsService* prefs_ = nullptr;
    std::vector<DesktopApp> rawApps_;
    std::vector<DesktopApp> visibleApps_;
    std::unordered_set<std::string> pinSet_;
    std::vector<std::string> pinOrder_;
    std::unordered_set<std::string> hiddenSet_;
    std::vector<std::string> hiddenOrder_;
    std::unordered_map<std::string, int> usage_;
};

} // namespace dn
