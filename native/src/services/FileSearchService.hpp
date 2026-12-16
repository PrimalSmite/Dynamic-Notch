#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <sys/types.h>
#include <vector>

namespace dn {

struct FileSearchItem {
    std::string path;
    std::string name;
    std::string relDir;
    std::string dirPath;
    std::string ext;
    bool isDir = false;
    std::string icon;
    Color iconColor = Theme::text2;
};

// Asynchronous $HOME file search backed by `fd` / `fdfind` / `find` with 120ms debounce,
// stale-run cancellation, and 0% idle CPU when inactive (matches services/FileSearch.qml).
class FileSearchService {
public:
    ~FileSearchService();

    void init(EventLoop& loop);
    void shutdown();

    void search(const std::string& query, int maxResults = 15);
    void clear();

    bool searching() const { return searching_; }
    const std::string& activeQuery() const { return activeQuery_; }
    const std::vector<FileSearchItem>& results() const { return results_; }

    void open(const std::string& path) const;
    void openFolder(const FileSearchItem& item) const;

    std::function<void()> onChanged;

private:
    void startSearchProc();
    void handleReadable(short revents);
    void finishProc();
    void stopProc();

    static void iconForFile(const std::string& name, bool isDir, std::string& outIcon, Color& outColor);

    EventLoop* loop_ = nullptr;
    std::string home_;
    std::string fdBin_; // "fd", "fdfind", or "" (use find)

    uint64_t debounceTimerId_ = 0;
    pid_t procPid_ = -1;
    int procFd_ = -1;
    std::string procBuf_;

    uint64_t gen_ = 0;
    uint64_t runGen_ = 0;
    std::string pendingQuery_;
    int pendingMax_ = 15;
    std::string runningQuery_;
    int runningMax_ = 15;

    bool searching_ = false;
    std::string activeQuery_;
    std::vector<FileSearchItem> results_;
};

} // namespace dn
