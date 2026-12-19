#include "WallpapersService.hpp"
#include "../core/ProcessUtil.hpp"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <random>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

namespace {

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool isImageExt(const fs::path& p) {
    std::string ext = toLowerAscii(p.extension().string());
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".webp";
}

std::string trimNewlines(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

std::string readWholeTrimmed(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) return "";
    std::string line;
    std::getline(f, line);
    return trimNewlines(line);
}

std::string resolveXdgPicturesDir() {
    const char* envPic = std::getenv("XDG_PICTURES_DIR");
    if (envPic && *envPic) return envPic;

    std::string out;
    if (FILE* fp = popen("xdg-user-dir PICTURES 2>/dev/null", "r")) {
        char buf[512];
        if (fgets(buf, sizeof(buf), fp)) out = trimNewlines(buf);
        pclose(fp);
    }
    const char* home = std::getenv("HOME");
    if (!out.empty() && home && out == std::string(home)) return "";
    return out;
}

bool fileNonEmpty(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

} // namespace

WallpapersService::~WallpapersService() {
    shutdown();
}

void WallpapersService::init(EventLoop& loop) {
    loop_ = &loop;

    const char* homeEnv = std::getenv("HOME");
    std::string home = homeEnv ? homeEnv : "";
    const char* xdgCache = std::getenv("XDG_CACHE_HOME");
    std::string cacheBase = (xdgCache && *xdgCache) ? std::string(xdgCache) : (home + "/.cache");

    cacheDir_ = cacheBase + "/dynamic-notch";
    thumbDir_ = cacheDir_ + "/wall-thumbs";
    stateFile_ = cacheDir_ + "/wallpaper";
    dirFile_ = cacheDir_ + "/wallpaper-dir";
    legacyStateFile_ = home + "/.cache/dynamic-notch-wallpaper";
    legacyDirFile_ = home + "/.cache/dynamic-notch-walldir";

    pickerAvailable_ = proc::commandExists("zenity") || proc::commandExists("kdialog");

    wakeFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeFd_ >= 0) {
        loop_->addFd(wakeFd_, POLLIN, [this](short revents) {
            handleWakeFd(revents);
        });
    }

    loadSavedState();
    if (!currentWall_.empty()) {
        apply(currentWall_);
    }

    // Start sleeping thumbnail worker thread (0% CPU until thumbnails are requested)
    thumbStop_ = false;
    thumbThread_ = std::thread([this]() { thumbWorkerLoop(); });
}

void WallpapersService::shutdown() {
    if (loop_ && hintTimerId_) {
        loop_->cancelTimer(hintTimerId_);
        hintTimerId_ = 0;
    }
    stopPickerProc();

    {
        std::lock_guard<std::mutex> lk(thumbMutex_);
        thumbStop_ = true;
    }
    thumbCv_.notify_all();
    if (thumbThread_.joinable()) thumbThread_.join();
    if (scanThread_.joinable()) scanThread_.join();

    if (wakeFd_ >= 0) {
        if (loop_) loop_->removeFd(wakeFd_);
        close(wakeFd_);
        wakeFd_ = -1;
    }
    loop_ = nullptr;
}

void WallpapersService::loadSavedState() {
    std::string w = readWholeTrimmed(stateFile_);
    if (w.empty()) w = readWholeTrimmed(legacyStateFile_);
    if (!w.empty() && fileNonEmpty(w)) {
        currentWall_ = w;
    }

    std::string d = readWholeTrimmed(dirFile_);
    if (d.empty()) d = readWholeTrimmed(legacyDirFile_);
    std::error_code ec;
    if (!d.empty() && fs::is_directory(d, ec)) {
        customDir_ = d;
    }
}

void WallpapersService::writeFileAtomic(const std::string& path, const std::string& content) {
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::string tmp = path + ".tmp." + std::to_string(getpid());
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return;
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    fs::rename(tmp, path, ec);
}

void WallpapersService::refresh() {
    if (scanning_.load()) return;
    if (scanThread_.joinable()) scanThread_.join();
    startScanAsync();
}

void WallpapersService::startScanAsync() {
    scanning_.store(true);
    std::string custom = customDir_;
    const char* homeEnv = std::getenv("HOME");
    std::string home = homeEnv ? homeEnv : "";
    const char* xdgData = std::getenv("XDG_DATA_HOME");
    std::string dataHome = (xdgData && *xdgData) ? std::string(xdgData) : (home + "/.local/share");

    scanThread_ = std::thread([this, custom, dataHome]() {
        std::vector<std::string> roots;
        if (!custom.empty()) roots.push_back(custom);
        std::string picDir = resolveXdgPicturesDir();
        if (!picDir.empty()) {
            roots.push_back(picDir + "/Wallpapers");
            roots.push_back(picDir + "/wallpapers");
            roots.push_back(picDir);
        }
        roots.push_back(dataHome + "/wallpapers");
        roots.push_back("/usr/share/wallpapers");
        roots.push_back("/usr/share/backgrounds");

        std::vector<std::string> found;
        std::unordered_set<std::string> seen;
        std::error_code ec;

        for (const auto& root : roots) {
            if (root.empty() || !fs::is_directory(root, ec)) continue;
            auto opts = fs::directory_options::follow_directory_symlink |
                        fs::directory_options::skip_permission_denied;
            for (auto it = fs::recursive_directory_iterator(root, opts, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (it.depth() > 2) {
                    it.disable_recursion_pending();
                    continue;
                }
                if (!it->is_regular_file(ec)) continue;
                const auto& p = it->path();
                if (!isImageExt(p)) continue;
                std::string sp = p.string();
                if (seen.insert(sp).second) {
                    found.push_back(std::move(sp));
                    if (found.size() >= 160) break;
                }
            }
            if (found.size() >= 160) break;
        }

        {
            std::lock_guard<std::mutex> lk(scanMutex_);
            scanResult_ = std::move(found);
            scanResultReady_ = true;
        }
        scanning_.store(false);
        notifyMainThread();
    });
}

void WallpapersService::rebuildFolders() {
    std::unordered_map<std::string, int> counts;
    std::vector<std::string> order;
    for (const auto& p : allWalls_) {
        auto slash = p.rfind('/');
        if (slash == std::string::npos || slash == 0) continue;
        std::string dir = p.substr(0, slash);
        if (counts.find(dir) == counts.end()) {
            order.push_back(dir);
        }
        counts[dir]++;
    }

    folders_.clear();
    folders_.push_back(WallpaperFolder{"All", "", static_cast<int>(allWalls_.size())});
    for (const auto& dir : order) {
        auto slash = dir.rfind('/');
        std::string base = (slash != std::string::npos && slash + 1 < dir.size()) ? dir.substr(slash + 1) : dir;
        folders_.push_back(WallpaperFolder{base, dir, counts[dir]});
    }

    if (!selectedFolder_.empty() && counts.find(selectedFolder_) == counts.end()) {
        selectedFolder_.clear();
    }
}

void WallpapersService::setSelectedFolder(const std::string& folder) {
    if (selectedFolder_ == folder) return;
    selectedFolder_ = folder;
    if (onChanged) onChanged();
}

void WallpapersService::cycleFolder() {
    if (folders_.size() <= 1) {
        pickFolderDialog();
        return;
    }
    size_t cur = 0;
    for (size_t i = 0; i < folders_.size(); ++i) {
        if (folders_[i].path == selectedFolder_) {
            cur = i;
            break;
        }
    }
    size_t next = (cur + 1) % folders_.size();
    selectedFolder_ = folders_[next].path;
    if (onChanged) onChanged();
}

std::vector<std::string> WallpapersService::filteredWalls(const std::string& query) const {
    std::string q = toLowerAscii(query);
    size_t a = 0;
    while (a < q.size() && std::isspace(static_cast<unsigned char>(q[a]))) ++a;
    size_t b = q.size();
    while (b > a && std::isspace(static_cast<unsigned char>(q[b - 1]))) --b;
    q = q.substr(a, b - a);

    std::string prefix = selectedFolder_;
    if (!prefix.empty() && prefix.back() != '/') prefix.push_back('/');

    std::vector<std::string> out;
    out.reserve(allWalls_.size());
    for (const auto& w : allWalls_) {
        if (!prefix.empty() && w.compare(0, prefix.size(), prefix) != 0) continue;
        if (!q.empty() && toLowerAscii(w).find(q) == std::string::npos) continue;
        out.push_back(w);
    }
    return out;
}

void WallpapersService::apply(const std::string& path) {
    if (path.empty()) return;
    currentWall_ = path;
    writeFileAtomic(stateFile_, path);

    // Symlink current-wallpaper and dispatch to awww / swww / hyprpaper (matches Wallpapers.qml)
    static const char* kApplyScript =
        "W=\"$1\"; CACHE=\"$2\"; "
        "mkdir -p \"$CACHE\"; "
        "ln -sf -- \"$W\" \"$CACHE/current-wallpaper\"; "
        "if command -v awww >/dev/null 2>&1; then "
        "  pgrep -x awww-daemon >/dev/null 2>&1 || (awww-daemon >/dev/null 2>&1 & sleep 0.25); "
        "  awww img \"$W\" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 & "
        "elif [ -x \"$HOME/.local/bin/awww\" ]; then "
        "  pgrep -x awww-daemon >/dev/null 2>&1 || (\"$HOME/.local/bin/awww-daemon\" >/dev/null 2>&1 & sleep 0.25); "
        "  \"$HOME/.local/bin/awww\" img \"$W\" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 & "
        "elif [ -x \"$HOME/.cargo/bin/awww\" ]; then "
        "  pgrep -x awww-daemon >/dev/null 2>&1 || (\"$HOME/.cargo/bin/awww-daemon\" >/dev/null 2>&1 & sleep 0.25); "
        "  \"$HOME/.cargo/bin/awww\" img \"$W\" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 & "
        "elif command -v swww >/dev/null 2>&1; then "
        "  pgrep -x swww-daemon >/dev/null 2>&1 || (swww-daemon >/dev/null 2>&1 & sleep 0.25); "
        "  swww img \"$W\" --transition-type grow --transition-fps 60 --transition-duration 1.0 >/dev/null 2>&1 & "
        "elif command -v hyprpaper >/dev/null 2>&1 && command -v hyprctl >/dev/null 2>&1; then "
        "  HP_CONF=\"$CACHE/hyprpaper.conf\"; "
        "  printf 'splash = false\\nipc = true\\n' > \"$HP_CONF\"; "
        "  if pgrep -x hyprpaper >/dev/null 2>&1; then "
        "    if [ ! -f \"${XDG_CONFIG_HOME:-$HOME/.config}/hypr/hyprpaper.conf\" ] && ! ps -C hyprpaper -o args= 2>/dev/null | grep -Fq -- \"$HP_CONF\"; then "
        "      pkill -x hyprpaper >/dev/null 2>&1 || true; "
        "      sleep 0.15; "
        "    fi; "
        "  fi; "
        "  if ! pgrep -x hyprpaper >/dev/null 2>&1; then "
        "    hyprpaper -c \"$HP_CONF\" >/dev/null 2>&1 & "
        "    i=0; "
        "    while [ \"$i\" -lt 30 ]; do "
        "      hyprctl hyprpaper listactive >/dev/null 2>&1 && break; "
        "      sleep 0.1; "
        "      i=$((i + 1)); "
        "    done; "
        "  fi; "
        "  hyprctl hyprpaper preload \"$W\" >/dev/null 2>&1 || true; "
        "  hyprctl hyprpaper wallpaper \",$W,cover\" >/dev/null 2>&1 || hyprctl hyprpaper wallpaper \",$W\" >/dev/null 2>&1; "
        "fi";
    proc::spawnDetachedSh(kApplyScript, {path, cacheDir_});
    if (onChanged) onChanged();
}

std::string WallpapersService::pickRandom() {
    auto list = filteredWalls("");
    if (list.empty()) return "";
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<size_t> dist(0, list.size() - 1);
    size_t idx = dist(rng);
    if (list.size() > 1 && list[idx] == currentWall_) {
        idx = (idx + 1) % list.size();
    }
    apply(list[idx]);
    return list[idx];
}

// ───────────────────────── Async thumbnail cache ─────────────────────────

std::string WallpapersService::thumbCacheKey(const std::string& path) {
    struct stat st{};
    uint64_t mtime = (stat(path.c_str(), &st) == 0) ? static_cast<uint64_t>(st.st_mtime) : 0;
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : path) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    h ^= mtime;
    h *= 1099511628211ULL;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llx.jpg", static_cast<unsigned long long>(h));
    return buf;
}

std::string WallpapersService::getOrRequestThumb(const std::string& wallPath) {
    if (wallPath.empty()) return "";
    {
        std::lock_guard<std::mutex> lk(thumbMutex_);
        auto it = thumbReadyMap_.find(wallPath);
        if (it != thumbReadyMap_.end()) return it->second;
    }

    std::string outPath = thumbDir_ + "/" + thumbCacheKey(wallPath);
    if (fileNonEmpty(outPath)) {
        std::lock_guard<std::mutex> lk(thumbMutex_);
        thumbReadyMap_[wallPath] = outPath;
        return outPath;
    }

    {
        std::lock_guard<std::mutex> lk(thumbMutex_);
        if (thumbPending_.insert(wallPath).second) {
            // Prioritize recently viewed cards at front of queue
            thumbQueue_.push_front(wallPath);
            if (thumbQueue_.size() > 40) {
                thumbPending_.erase(thumbQueue_.back());
                thumbQueue_.pop_back();
            }
            thumbCv_.notify_one();
        }
    }
    return "";
}

void WallpapersService::thumbWorkerLoop() {
    std::error_code ec;
    fs::create_directories(thumbDir_, ec);

    for (;;) {
        std::string wallPath;
        {
            std::unique_lock<std::mutex> lk(thumbMutex_);
            thumbCv_.wait(lk, [&]() { return thumbStop_ || !thumbQueue_.empty(); });
            if (thumbStop_) return;
            wallPath = std::move(thumbQueue_.front());
            thumbQueue_.pop_front();
        }

        std::string outPath = thumbDir_ + "/" + thumbCacheKey(wallPath);
        if (!fileNonEmpty(outPath)) {
            GError* err = nullptr;
            GdkPixbuf* pb = gdk_pixbuf_new_from_file_at_scale(wallPath.c_str(), 320, 200, TRUE, &err);
            if (pb) {
                std::string tmpPath = outPath + ".tmp";
                GError* saveErr = nullptr;
                gboolean ok = gdk_pixbuf_save(pb, tmpPath.c_str(), "jpeg", &saveErr, "quality", "86", nullptr);
                if (saveErr) g_error_free(saveErr);
                g_object_unref(pb);
                if (ok) {
                    fs::rename(tmpPath, outPath, ec);
                } else {
                    fs::remove(tmpPath, ec);
                }
            } else {
                if (err) g_error_free(err);
            }
        }

        {
            std::lock_guard<std::mutex> lk(thumbMutex_);
            thumbPending_.erase(wallPath);
            if (fileNonEmpty(outPath)) {
                thumbReadyMap_[wallPath] = outPath;
                thumbAnyFinished_ = true;
            }
        }
        notifyMainThread();
    }
}

void WallpapersService::notifyMainThread() {
    if (wakeFd_ >= 0) {
        uint64_t one = 1;
        ssize_t r = write(wakeFd_, &one, sizeof(one));
        (void)r;
    }
}

void WallpapersService::handleWakeFd(short /*revents*/) {
    uint64_t val = 0;
    while (read(wakeFd_, &val, sizeof(val)) > 0) {}

    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(scanMutex_);
        if (scanResultReady_) {
            scanResultReady_ = false;
            allWalls_ = std::move(scanResult_);
            rebuildFolders();
            changed = true;
        }
    }
    {
        std::lock_guard<std::mutex> lk(thumbMutex_);
        if (thumbAnyFinished_) {
            thumbAnyFinished_ = false;
            changed = true;
        }
    }
    if (changed && onChanged) onChanged();
}

// ───────────────────────── Folder & File Pickers ─────────────────────────

void WallpapersService::showPickerHint(const std::string& msg) {
    pickerHint_ = msg;
    if (onChanged) onChanged();
    if (loop_) {
        if (hintTimerId_) loop_->cancelTimer(hintTimerId_);
        hintTimerId_ = loop_->addTimer(4000, false, [this]() {
            hintTimerId_ = 0;
            pickerHint_.clear();
            if (onChanged) onChanged();
        });
    }
}

void WallpapersService::pickFolderDialog() {
    if (!pickerAvailable_) {
        showPickerHint("Install zenity or kdialog to pick a folder or file");
        return;
    }
    startPickerProc(true);
}

void WallpapersService::pickFileDialog() {
    if (!pickerAvailable_) {
        showPickerHint("Install zenity or kdialog to pick a folder or file");
        return;
    }
    startPickerProc(false);
}

void WallpapersService::startPickerProc(bool isFolder) {
    if (!loop_ || pickerPid_ > 0) return;
    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    const char* script = isFolder
        ? "if command -v zenity >/dev/null 2>&1; then "
          "  zenity --file-selection --directory --title='Select Wallpaper Folder' 2>/dev/null; "
          "elif command -v kdialog >/dev/null 2>&1; then "
          "  kdialog --getexistingdirectory \"$HOME\" --title 'Select Wallpaper Folder' 2>/dev/null; "
          "fi"
        : "if command -v zenity >/dev/null 2>&1; then "
          "  zenity --file-selection --title='Select Wallpaper Image' --file-filter='Images | *.png *.jpg *.jpeg *.webp' 2>/dev/null; "
          "elif command -v kdialog >/dev/null 2>&1; then "
          "  kdialog --getopenfilename \"$HOME\" 'Image Files (*.png *.jpg *.jpeg *.webp)' 2>/dev/null; "
          "fi";

    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execlp("sh", "sh", "-c", script, static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    pickerPid_ = pid;
    pickerFd_ = pfd[0];
    pickerIsFolder_ = isFolder;
    pickerBuf_.clear();
    loop_->addFd(pickerFd_, POLLIN, [this](short revents) {
        handlePickerReadable(revents);
    });
}

void WallpapersService::handlePickerReadable(short revents) {
    char tmp[1024];
    bool eof = false;
    for (;;) {
        ssize_t n = read(pickerFd_, tmp, sizeof(tmp));
        if (n > 0) pickerBuf_.append(tmp, static_cast<size_t>(n));
        else if (n == 0) { eof = true; break; }
        else { if (errno != EAGAIN && errno != EWOULDBLOCK) eof = true; break; }
    }
    if (eof || (revents & (POLLHUP | POLLERR))) {
        std::string picked = trimNewlines(pickerBuf_);
        bool isFolder = pickerIsFolder_;
        pickerBuf_.clear();
        stopPickerProc();

        if (!picked.empty()) {
            if (isFolder) {
                customDir_ = picked;
                selectedFolder_ = picked;
                writeFileAtomic(dirFile_, picked);
                refresh();
            } else {
                if (std::find(allWalls_.begin(), allWalls_.end(), picked) == allWalls_.end()) {
                    allWalls_.insert(allWalls_.begin(), picked);
                    rebuildFolders();
                }
                apply(picked);
            }
        }
    }
}

void WallpapersService::stopPickerProc() {
    if (pickerFd_ >= 0) {
        if (loop_) loop_->removeFd(pickerFd_);
        close(pickerFd_);
        pickerFd_ = -1;
    }
    if (pickerPid_ > 0) {
        kill(pickerPid_, SIGTERM);
        int st = 0;
        waitpid(pickerPid_, &st, WNOHANG);
        pickerPid_ = -1;
    }
}

} // namespace dn
