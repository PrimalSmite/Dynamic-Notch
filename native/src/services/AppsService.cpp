#include "AppsService.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

static constexpr const char* kManagedAppImagePrefix = "dynamic-notch-appimage-";
static constexpr const char* kManagedBinPrefix = "dynamic-notch-bin-";

static std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

static std::string trimStr(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

static int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static std::string urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            int h1 = hexDigit(in[i + 1]);
            int h2 = hexDigit(in[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                out.push_back(static_cast<char>((h1 << 4) | h2));
                i += 2;
                continue;
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

static bool runQuietCmd(const std::vector<std::string>& argv, const std::string& cwd = "") {
    if (argv.empty()) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        if (!cwd.empty()) {
            if (chdir(cwd.c_str()) != 0) _exit(127);
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        std::vector<char*> cargs;
        cargs.reserve(argv.size() + 1);
        for (const auto& a : argv) cargs.push_back(const_cast<char*>(a.c_str()));
        cargs.push_back(nullptr);
        execvp(cargs[0], cargs.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static void spawnDetachedQuiet(const std::vector<std::string>& argv) {
    if (argv.empty()) return;
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        pid_t pid2 = fork();
        if (pid2 == 0) {
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > 2) close(devnull);
            }
            std::vector<char*> cargs;
            for (const auto& a : argv) cargs.push_back(const_cast<char*>(a.c_str()));
            cargs.push_back(nullptr);
            execvp(cargs[0], cargs.data());
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
    }
}

static std::string desktopQuoteExec(const std::string& exePath) {
    std::string escaped;
    escaped.reserve(exePath.size() + 8);
    for (char c : exePath) {
        if (c == '\\') escaped += "\\\\";
        else if (c == '"') escaped += "\\\"";
        else if (c == '%') escaped += "%%";
        else escaped.push_back(c);
    }
    return "\"" + escaped + "\" %U";
}

static std::string desktopGetRawKey(const std::string& path, const std::string& wantKey) {
    std::ifstream f(path);
    if (!f.is_open()) return {};
    bool inEntry = false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            if (line == "[Desktop Entry]") inEntry = true;
            else if (inEntry) break;
            continue;
        }
        if (!inEntry) continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (trimStr(line.substr(0, eq)) == wantKey) {
            return trimStr(line.substr(eq + 1));
        }
    }
    return {};
}

AppsService::~AppsService() {
    shutdown();
}

std::string AppsService::normId(const std::string& id) {
    if (id.size() > 8 && toLower(id.substr(id.size() - 8)) == ".desktop") {
        return id.substr(0, id.size() - 8);
    }
    return id;
}

bool AppsService::isSafeDesktopId(const std::string& id) {
    if (id.empty()) return false;
    if (id.find("..") != std::string::npos || id.find('/') != std::string::npos) return false;
    for (unsigned char c : id) {
        if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-')) return false;
    }
    return true;
}

std::string AppsService::slugify(const std::string& s) {
    std::string low = toLower(s);
    std::string out;
    bool prevDash = false;
    for (unsigned char c : low) {
        if (std::isalnum(c) || c == '.' || c == '_' || c == '-') {
            if (c == '-') {
                if (!prevDash && !out.empty()) {
                    out.push_back('-');
                    prevDash = true;
                }
            } else {
                out.push_back(static_cast<char>(c));
                prevDash = false;
            }
        } else {
            if (!prevDash && !out.empty()) {
                out.push_back('-');
                prevDash = true;
            }
        }
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

std::string AppsService::cleanFilenameTitle(const std::string& path) {
    std::string base = fs::path(path).filename().string();
    // Strip .AppImage / .sh / .run / .bin extension (case-insensitive)
    static const std::regex kExtRe(R"(\.(appimage|sh|run|bin)$)", std::regex::icase);
    base = std::regex_replace(base, kExtRe, "");
    // Strip trailing arch / version suffixes
    static const std::regex kArchRe(R"([-_](x86_64|amd64|arm64|aarch64|i386|i686)$)", std::regex::icase);
    base = std::regex_replace(base, kArchRe, "");
    static const std::regex kVerRe(R"([-_][vV]?[0-9]+(\.[0-9]+)+([-_a-zA-Z0-9.]*)?$)");
    base = std::regex_replace(base, kVerRe, "");
    for (char& c : base) {
        if (c == '_' || c == '-') c = ' ';
    }
    std::string collapsed;
    bool prevSp = true;
    for (char c : base) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!prevSp) {
                collapsed.push_back(' ');
                prevSp = true;
            }
        } else {
            collapsed.push_back(c);
            prevSp = false;
        }
    }
    if (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();
    return collapsed.empty() ? "AppImage" : collapsed;
}

void AppsService::init(EventLoop& loop, PrefsService& prefs) {
    loop_ = &loop;
    prefs_ = &prefs;

    wakeFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeFd_ >= 0) {
        loop_->addFd(wakeFd_, POLLIN, [this](short revents) {
            handleWakeFd(revents);
        });
    }

    pinOrder_ = prefs.loadPins();
    pinSet_.clear();
    for (const auto& p : pinOrder_) pinSet_.insert(normId(p));

    hiddenOrder_ = prefs.loadHiddenApps();
    hiddenSet_.clear();
    for (const auto& h : hiddenOrder_) hiddenSet_.insert(normId(h));

    usage_ = prefs.loadUsage();
    rescan();
}

void AppsService::shutdown() {
    if (installThread_.joinable()) {
        installThread_.join();
    }
    if (loop_ && wakeFd_ >= 0) {
        loop_->removeFd(wakeFd_);
    }
    if (wakeFd_ >= 0) {
        close(wakeFd_);
        wakeFd_ = -1;
    }
    loop_ = nullptr;
}

void AppsService::notifyMainThread() {
    if (wakeFd_ >= 0) {
        uint64_t one = 1;
        ssize_t r = write(wakeFd_, &one, sizeof(one));
        (void)r;
    }
}

void AppsService::handleWakeFd(short /*revents*/) {
    if (wakeFd_ >= 0) {
        uint64_t val = 0;
        while (read(wakeFd_, &val, sizeof(val)) > 0) {}
    }

    bool finished = false;
    std::string msg;
    bool err = false;
    {
        std::lock_guard<std::mutex> lk(installMutex_);
        if (installFinished_) {
            finished = true;
            installFinished_ = false;
            msg = pendingStatusMsg_;
            err = pendingStatusError_;
        }
    }
    if (finished) {
        if (installThread_.joinable()) installThread_.join();
        installing_ = false;
        lastStatusMsg_ = msg;
        lastStatusIsError_ = err;
        rescan();
        if (onChanged) onChanged();
    }
}

bool AppsService::parseDesktopFile(const std::string& path, const std::string& id, DesktopApp& out) {
    std::ifstream f(path);
    if (!f.is_open()) return false;

    bool inEntry = false;
    bool isApp = false;
    bool noDisplay = false;
    bool hidden = false;

    out = DesktopApp{};
    out.id = normId(id);

    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;

        if (line[0] == '[') {
            if (line == "[Desktop Entry]") {
                inEntry = true;
            } else if (inEntry) {
                break; // end of [Desktop Entry]
            }
            continue;
        }
        if (!inEntry) continue;

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trimStr(line.substr(0, eq));
        std::string val = trimStr(line.substr(eq + 1));

        if (key == "Type") isApp = (val == "Application");
        else if (key == "NoDisplay") noDisplay = (toLower(val) == "true");
        else if (key == "Hidden") hidden = (toLower(val) == "true");
        else if (key == "Terminal") out.terminal = (toLower(val) == "true");
        else if (key == "Name" && out.name.empty()) out.name = val;
        else if (key == "GenericName" && out.genericName.empty()) out.genericName = val;
        else if (key == "Comment" && out.comment.empty()) out.comment = val;
        else if (key == "Icon" && out.icon.empty()) out.icon = val;
        else if (key == "Exec" && out.exec.empty()) out.exec = val;
        else if (key == "Path" && out.workDir.empty()) out.workDir = val;
        else if (key == "Keywords" && out.keywords.empty()) out.keywords = val;
    }

    if (!isApp || noDisplay || hidden || out.name.empty() || out.exec.empty()) {
        return false;
    }
    return true;
}

void AppsService::rescan() {
    rawApps_.clear();
    userDeletableSet_.clear();

    std::vector<std::string> dirs;
    std::string userAppsDir;
    if (prefs_) {
        userAppsDir = prefs_->xdgDataHome() + "/applications";
        dirs.push_back(userAppsDir);
        dirs.push_back(prefs_->xdgDataHome() + "/flatpak/exports/share/applications");
    }

    const char* xdgDataDirs = std::getenv("XDG_DATA_DIRS");
    std::string dataDirsStr = (xdgDataDirs && xdgDataDirs[0])
                                  ? xdgDataDirs
                                  : "/usr/local/share:/usr/share";
    std::stringstream ss(dataDirsStr);
    std::string seg;
    while (std::getline(ss, seg, ':')) {
        if (!seg.empty()) dirs.push_back(seg + "/applications");
    }
    dirs.push_back("/var/lib/flatpak/exports/share/applications");

    // Higher-precedence directories override lower-precedence ones by desktop ID
    std::unordered_set<std::string> seenIds;
    std::error_code ec;

    for (size_t dirIdx = 0; dirIdx < dirs.size(); ++dirIdx) {
        const auto& dir = dirs[dirIdx];
        bool isUserDir = (!userAppsDir.empty() && dirIdx == 0);
        if (!fs::is_directory(dir, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (it.depth() > 3) {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec) && !it->is_symlink(ec)) continue;
            auto p = it->path();
            if (p.extension() != ".desktop") continue;

            std::string rel = fs::relative(p, dir, ec).generic_string();
            if (ec || rel.empty()) continue;
            if (rel.size() > 8) rel = rel.substr(0, rel.size() - 8);

            // Top-level files in ~/.local/share/applications/<id>.desktop with safe IDs are user-deletable
            bool deletable = isUserDir && isSafeDesktopId(rel);

            std::string id = rel;
            std::replace(id.begin(), id.end(), '/', '-');

            if (deletable) {
                userDeletableSet_.insert(id);
            }

            if (seenIds.count(id)) continue;
            seenIds.insert(id);

            DesktopApp app;
            if (parseDesktopFile(p.string(), id, app)) {
                app.pinned = isPinned(app.id);
                app.userDeletable = deletable;
                rawApps_.push_back(std::move(app));
            }
        }
    }

    rebuildVisibleList();
}

void AppsService::rebuildVisibleList() {
    visibleApps_.clear();
    for (auto& app : rawApps_) {
        app.pinned = isPinned(app.id);
        app.userDeletable = isUserDeletable(app.id);
        if (!isHidden(app.id)) {
            visibleApps_.push_back(app);
        }
    }

    auto pinRank = [this](const std::string& id) -> size_t {
        std::string norm = normId(id);
        for (size_t i = 0; i < pinOrder_.size(); ++i) {
            if (normId(pinOrder_[i]) == norm) return i;
        }
        return pinOrder_.size();
    };

    std::sort(visibleApps_.begin(), visibleApps_.end(), [this, &pinRank](const DesktopApp& a, const DesktopApp& b) {
        if (a.pinned != b.pinned) return a.pinned;
        if (a.pinned) {
            size_t ra = pinRank(a.id);
            size_t rb = pinRank(b.id);
            if (ra != rb) return ra < rb;
        }
        int sa = score(a.id);
        int sb = score(b.id);
        if (sb != sa) return sb < sa; // higher score first
        return toLower(a.name) < toLower(b.name);
    });
}

bool AppsService::isHidden(const std::string& id) const {
    return hiddenSet_.count(normId(id)) > 0;
}

std::vector<const DesktopApp*> AppsService::hiddenApps() const {
    std::vector<const DesktopApp*> out;
    for (const auto& app : rawApps_) {
        if (isHidden(app.id)) out.push_back(&app);
    }
    std::sort(out.begin(), out.end(), [](const DesktopApp* a, const DesktopApp* b) {
        return toLower(a->name) < toLower(b->name);
    });
    return out;
}

bool AppsService::isPinned(const std::string& id) const {
    return pinSet_.count(normId(id)) > 0;
}

bool AppsService::isUserDeletable(const std::string& id) const {
    return userDeletableSet_.count(normId(id)) > 0;
}

int AppsService::score(const std::string& id) const {
    auto it = usage_.find(id);
    if (it != usage_.end()) return it->second;
    it = usage_.find(normId(id));
    if (it != usage_.end()) return it->second;
    return 0;
}

std::vector<const DesktopApp*> AppsService::search(const std::string& query, size_t limit) const {
    std::string q = toLower(trimStr(query));
    std::vector<const DesktopApp*> res;

    if (q.empty()) {
        size_t n = std::min(limit, visibleApps_.size());
        res.reserve(n);
        for (size_t i = 0; i < n; ++i) res.push_back(&visibleApps_[i]);
        return res;
    }

    struct Match {
        const DesktopApp* app;
        int tier; // 2 = starts with name, 1 = contains in name, 0 = contains in generic/comment/id/keywords
        int score;
    };
    std::vector<Match> matches;
    for (const auto& app : visibleApps_) {
        std::string nl = toLower(app.name);
        if (nl.rfind(q, 0) == 0) {
            matches.push_back({&app, 2, score(app.id)});
        } else if (nl.find(q) != std::string::npos) {
            matches.push_back({&app, 1, score(app.id)});
        } else if (toLower(app.genericName).find(q) != std::string::npos ||
                   toLower(app.id).find(q) != std::string::npos ||
                   toLower(app.keywords).find(q) != std::string::npos ||
                   toLower(app.comment).find(q) != std::string::npos) {
            matches.push_back({&app, 0, score(app.id)});
        }
    }

    std::sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
        if (a.tier != b.tier) return a.tier > b.tier;
        if (a.app->pinned != b.app->pinned) return a.app->pinned;
        if (a.score != b.score) return a.score > b.score;
        return toLower(a.app->name) < toLower(b.app->name);
    });

    size_t n = std::min(limit, matches.size());
    res.reserve(n);
    for (size_t i = 0; i < n; ++i) res.push_back(matches[i].app);
    return res;
}

std::vector<std::string> AppsService::buildExecArgv(const std::string& execLine) {
    std::vector<std::string> rawArgs;
    std::string cur;
    bool inDouble = false;
    bool inSingle = false;

    for (size_t i = 0; i < execLine.size(); ++i) {
        char c = execLine[i];
        if (c == '\\' && !inSingle && i + 1 < execLine.size()) {
            cur.push_back(execLine[++i]);
        } else if (c == '"' && !inSingle) {
            inDouble = !inDouble;
        } else if (c == '\'' && !inDouble) {
            inSingle = !inSingle;
        } else if (std::isspace(static_cast<unsigned char>(c)) && !inDouble && !inSingle) {
            if (!cur.empty()) {
                rawArgs.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) rawArgs.push_back(cur);

    // Filter out Freedesktop Exec field codes (%f, %F, %u, %U, %i, %c, %k, etc.)
    std::vector<std::string> out;
    for (const auto& a : rawArgs) {
        if (a.size() == 2 && a[0] == '%' && a[1] != '%') continue;
        std::string cleaned;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i] == '%' && i + 1 < a.size()) {
                if (a[i + 1] == '%') {
                    cleaned.push_back('%');
                    ++i;
                } else {
                    ++i; // drop inline field code
                }
            } else {
                cleaned.push_back(a[i]);
            }
        }
        if (!cleaned.empty()) out.push_back(std::move(cleaned));
    }
    return out;
}

void AppsService::launch(const DesktopApp& appRef) {
    // Copy by value up front: caller usually passes a reference into visibleApps_,
    // which rebuildVisibleList() clears and re-sorts before we read exec/workDir/terminal!
    DesktopApp app = appRef;

    usage_[app.id] = score(app.id) + 1;
    if (prefs_) prefs_->saveUsage(usage_);
    rebuildVisibleList();

    auto argv = buildExecArgv(app.exec);
    if (argv.empty()) return;

    // Double-fork so launched apps never become zombies
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        pid_t pid2 = fork();
        if (pid2 == 0) {
            if (!app.workDir.empty()) {
                if (chdir(app.workDir.c_str()) != 0) {}
            }
            if (app.terminal) {
                const char* termEnv = std::getenv("TERMINAL");
                std::string term = (termEnv && termEnv[0]) ? termEnv : "kitty";
                std::vector<char*> cargs;
                cargs.push_back(const_cast<char*>(term.c_str()));
                cargs.push_back(const_cast<char*>("-e"));
                for (auto& a : argv) cargs.push_back(const_cast<char*>(a.c_str()));
                cargs.push_back(nullptr);
                execvp(cargs[0], cargs.data());
            } else {
                std::vector<char*> cargs;
                for (auto& a : argv) cargs.push_back(const_cast<char*>(a.c_str()));
                cargs.push_back(nullptr);
                execvp(cargs[0], cargs.data());
            }
            _exit(127);
        }
        _exit(0);
    } else if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
    }
}

void AppsService::togglePin(const std::string& id) {
    std::string norm = normId(id);
    if (pinSet_.count(norm)) {
        pinSet_.erase(norm);
        pinOrder_.erase(std::remove_if(pinOrder_.begin(), pinOrder_.end(),
                                       [&norm](const std::string& p) { return normId(p) == norm; }),
                        pinOrder_.end());
    } else {
        pinSet_.insert(norm);
        pinOrder_.push_back(norm);
    }
    if (prefs_) prefs_->savePins(pinOrder_);
    rebuildVisibleList();
}

void AppsService::hideApp(const std::string& id) {
    std::string norm = normId(id);
    if (hiddenSet_.count(norm)) return;
    hiddenSet_.insert(norm);
    hiddenOrder_.push_back(norm);
    if (prefs_) prefs_->saveHiddenApps(hiddenOrder_);
    rebuildVisibleList();
}

void AppsService::unhideApp(const std::string& id) {
    std::string norm = normId(id);
    if (!hiddenSet_.count(norm)) return;
    hiddenSet_.erase(norm);
    hiddenOrder_.erase(std::remove(hiddenOrder_.begin(), hiddenOrder_.end(), norm), hiddenOrder_.end());
    if (prefs_) prefs_->saveHiddenApps(hiddenOrder_);
    rebuildVisibleList();
}

bool AppsService::removeUserApp(const std::string& id) {
    if (!prefs_) return false;
    std::string norm = normId(id);
    if (!isSafeDesktopId(norm)) return false;

    std::string dataHome = prefs_->xdgDataHome();
    std::string desktopDir = dataHome + "/applications";
    std::string appimageDir = dataHome + "/appimages";
    std::string iconDir = appimageDir + "/icons";
    fs::path desktopFile = fs::path(desktopDir) / (norm + ".desktop");

    std::error_code ec;
    if (!fs::exists(desktopFile, ec) && !fs::is_symlink(desktopFile, ec)) {
        return false;
    }

    fs::remove(desktopFile, ec);
    if (ec) return false;

    bool isManagedAppImage = (norm.rfind(kManagedAppImagePrefix, 0) == 0);
    bool isManagedBin = (norm.rfind(kManagedBinPrefix, 0) == 0);

    if (isManagedAppImage) {
        fs::remove(fs::path(appimageDir) / (norm + ".AppImage"), ec);
    }
    if (isManagedAppImage || isManagedBin) {
        if (fs::is_directory(iconDir, ec)) {
            std::string prefix = norm + ".";
            for (const auto& entry : fs::directory_iterator(iconDir, ec)) {
                std::string fn = entry.path().filename().string();
                if (fn.rfind(prefix, 0) == 0) {
                    fs::remove(entry.path(), ec);
                }
            }
        }
    }

    // Clean up pins/hidden lists for removed entry
    if (pinSet_.count(norm)) {
        pinSet_.erase(norm);
        pinOrder_.erase(std::remove(pinOrder_.begin(), pinOrder_.end(), norm), pinOrder_.end());
        prefs_->savePins(pinOrder_);
    }
    if (hiddenSet_.count(norm)) {
        hiddenSet_.erase(norm);
        hiddenOrder_.erase(std::remove(hiddenOrder_.begin(), hiddenOrder_.end(), norm), hiddenOrder_.end());
        prefs_->saveHiddenApps(hiddenOrder_);
    }

    spawnDetachedQuiet({"update-desktop-database", desktopDir});
    rescan();
    if (onChanged) onChanged();
    return true;
}

std::vector<std::string> AppsService::parseUriList(const std::string& uriList) {
    std::vector<std::string> paths;
    std::stringstream ss(uriList);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        line = trimStr(line);
        if (line.empty() || line[0] == '#') continue;

        std::string decoded;
        if (line.rfind("file://localhost/", 0) == 0) {
            decoded = urlDecode(line.substr(16)); // keep leading '/'
        } else if (line.rfind("file://", 0) == 0) {
            decoded = urlDecode(line.substr(7));
        } else if (line[0] == '/') {
            decoded = line;
        }
        if (!decoded.empty()) {
            paths.push_back(std::move(decoded));
        }
    }
    return paths;
}

bool AppsService::isInstallableFile(const std::string& path) {
    if (path.empty()) return false;
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;

    std::string low = toLower(path);
    auto endsWith = [&](const char* suf) {
        size_t sl = std::strlen(suf);
        return low.size() >= sl && low.compare(low.size() - sl, sl, suf) == 0;
    };
    if (endsWith(".appimage") || endsWith(".sh") || endsWith(".run") || endsWith(".bin")) {
        return true;
    }

    if (access(path.c_str(), X_OK) == 0) {
        return true;
    }

    // Check ELF magic or script shebang (#!)
    std::ifstream f(path, std::ios::binary);
    if (f.is_open()) {
        char magic[4] = {};
        f.read(magic, sizeof(magic));
        std::streamsize n = f.gcount();
        if (n >= 4 && magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F') {
            return true;
        }
        if (n >= 2 && magic[0] == '#' && magic[1] == '!') {
            return true;
        }
    }
    return false;
}

bool AppsService::installSingleFile(const std::string& srcPath, std::string& outName,
                                    std::string& outAction, std::string& outErr) {
    if (!prefs_) {
        outErr = "Service not initialized";
        return false;
    }
    std::error_code ec;
    if (!fs::is_regular_file(srcPath, ec) || access(srcPath.c_str(), R_OK) != 0) {
        outErr = "File not found or not readable";
        return false;
    }

    std::string dataHome = prefs_->xdgDataHome();
    fs::path appimageDir = fs::path(dataHome) / "appimages";
    fs::path iconDir = appimageDir / "icons";
    fs::path desktopDir = fs::path(dataHome) / "applications";
    fs::create_directories(appimageDir, ec);
    fs::create_directories(iconDir, ec);
    fs::create_directories(desktopDir, ec);
    if (ec) {
        outErr = "Failed to create XDG directories";
        return false;
    }

    std::string low = toLower(srcPath);
    bool isAppImage = (low.size() >= 9 && low.compare(low.size() - 9, 9, ".appimage") == 0);

    // Isolated temp dir for AppImage extraction
    char tmpl[] = "/tmp/dn-appimg-XXXXXX";
    char* workDirC = mkdtemp(tmpl);
    if (!workDirC) {
        outErr = "Failed to create temp directory";
        return false;
    }
    fs::path workDir(workDirC);
    fs::path staged = appimageDir / (".staging." + std::to_string(getpid()));
    auto cleanupTmp = [&]() {
        std::error_code cec;
        fs::remove_all(workDir, cec);
        fs::remove(staged, cec);
    };

    if (isAppImage) {
        fs::copy_file(srcPath, staged, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            cleanupTmp();
            outErr = "Failed to copy AppImage";
            return false;
        }
        chmod(staged.c_str(), 0755);
    } else {
        if (access(srcPath.c_str(), X_OK) != 0) {
            struct stat st {};
            if (stat(srcPath.c_str(), &st) == 0) {
                chmod(srcPath.c_str(), st.st_mode | 0111);
            }
        }
    }

    fs::path extractRoot = workDir / "squashfs-root";
    fs::path desktopSrc;

    auto findFirstMatch = [](const fs::path& root, int maxDepth,
                             const std::function<bool(const fs::path&)>& pred) -> fs::path {
        std::error_code fec;
        if (!fs::is_directory(root, fec)) return {};
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, fec);
             !fec && it != fs::recursive_directory_iterator(); it.increment(fec)) {
            if (it.depth() > maxDepth) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file(fec) && pred(it->path())) {
                return it->path();
            }
        }
        return {};
    };

    if (isAppImage) {
        runQuietCmd({"timeout", "10", staged.string(), "--appimage-extract", "*.desktop"}, workDir.string());
        runQuietCmd({"timeout", "10", staged.string(), "--appimage-extract", ".DirIcon"}, workDir.string());

        desktopSrc = findFirstMatch(extractRoot, 3, [](const fs::path& p) {
            return p.extension() == ".desktop";
        });
        if (desktopSrc.empty()) {
            fs::create_directories(extractRoot, ec);
            if (!runQuietCmd({"bsdtar", "-xf", staged.string(), "-C", extractRoot.string(), "*.desktop", ".DirIcon"})) {
                runQuietCmd({"7z", "x", "-y", "-o" + extractRoot.string(), staged.string(), "*.desktop", ".DirIcon"});
            }
            desktopSrc = findFirstMatch(extractRoot, 3, [](const fs::path& p) {
                return p.extension() == ".desktop";
            });
        }
    }

    std::string appName, appComment, appGeneric, appCategories, appWmClass, appIconName;
    bool appTerminal = false;
    if (!desktopSrc.empty() && fs::is_regular_file(desktopSrc, ec)) {
        appName = desktopGetRawKey(desktopSrc.string(), "Name");
        appComment = desktopGetRawKey(desktopSrc.string(), "Comment");
        appGeneric = desktopGetRawKey(desktopSrc.string(), "GenericName");
        appCategories = desktopGetRawKey(desktopSrc.string(), "Categories");
        appWmClass = desktopGetRawKey(desktopSrc.string(), "StartupWMClass");
        appTerminal = (toLower(desktopGetRawKey(desktopSrc.string(), "Terminal")) == "true");
        appIconName = desktopGetRawKey(desktopSrc.string(), "Icon");
    }

    if (appName.empty()) appName = cleanFilenameTitle(srcPath);
    if (appCategories.empty()) appCategories = "Utility;";

    std::string slug = slugify(appName);
    if (slug.empty()) slug = slugify(fs::path(srcPath).filename().string());
    if (slug.empty()) slug = "appimage";

    std::string desktopId;
    fs::path targetExec;
    if (isAppImage) {
        desktopId = std::string(kManagedAppImagePrefix) + slug;
        targetExec = appimageDir / (desktopId + ".AppImage");
        // Extract icons BEFORE moving staged (or extract from targetExec)
        fs::rename(staged, targetExec, ec);
        if (ec) {
            fs::copy_file(staged, targetExec, fs::copy_options::overwrite_existing, ec);
            fs::remove(staged, ec);
            if (ec) {
                cleanupTmp();
                outErr = "Failed to install AppImage";
                return false;
            }
        }
        chmod(targetExec.c_str(), 0755);
    } else {
        desktopId = std::string(kManagedBinPrefix) + slug;
        targetExec = fs::weakly_canonical(srcPath, ec);
        if (ec || targetExec.empty()) targetExec = fs::absolute(srcPath, ec);
    }

    fs::path targetDesktop = desktopDir / (desktopId + ".desktop");
    outAction = fs::exists(targetDesktop, ec) ? "updated" : "added";

    // Resolve icon
    fs::path iconSrc;
    if (isAppImage) {
        fs::path dirIcon = extractRoot / ".DirIcon";
        if (fs::is_symlink(dirIcon, ec)) {
            fs::path linkTarget = fs::read_symlink(dirIcon, ec);
            std::string rel = linkTarget.generic_string();
            while (rel.rfind("./", 0) == 0) rel = rel.substr(2);
            while (!rel.empty() && rel[0] == '/') rel = rel.substr(1);
            if (!rel.empty()) {
                runQuietCmd({"timeout", "10", targetExec.string(), "--appimage-extract", rel}, workDir.string());
                fs::path cand = extractRoot / rel;
                if (fs::is_regular_file(cand, ec)) iconSrc = cand;
            }
        } else if (fs::is_regular_file(dirIcon, ec)) {
            iconSrc = dirIcon;
        }

        if (iconSrc.empty() && !appIconName.empty()) {
            runQuietCmd({"timeout", "10", targetExec.string(), "--appimage-extract", appIconName + ".png"}, workDir.string());
            runQuietCmd({"timeout", "10", targetExec.string(), "--appimage-extract", appIconName + ".svg"}, workDir.string());
            runQuietCmd({"timeout", "10", targetExec.string(), "--appimage-extract", "usr/share/icons/*/" + appIconName + ".*"}, workDir.string());
            iconSrc = findFirstMatch(extractRoot, 6, [&](const fs::path& p) {
                std::string fn = p.filename().string();
                return fn == appIconName + ".png" || fn == appIconName + ".svg" || fn == appIconName + ".xpm";
            });
        }

        if (iconSrc.empty()) {
            iconSrc = findFirstMatch(extractRoot, 2, [](const fs::path& p) {
                std::string ext = toLower(p.extension().string());
                return ext == ".png" || ext == ".svg";
            });
        }
    } else {
        // Plain executable: search nearby directory up to depth 5, preferring *icon*.png/.svg
        fs::path srcDir = targetExec.parent_path();
        fs::path bestIcon;
        int bestRank = 99;
        if (fs::is_directory(srcDir, ec)) {
            for (auto it = fs::recursive_directory_iterator(srcDir, fs::directory_options::skip_permission_denied, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (it.depth() > 5) {
                    it.disable_recursion_pending();
                    continue;
                }
                if (!it->is_regular_file(ec)) continue;
                std::string ext = toLower(it->path().extension().string());
                if (ext != ".png" && ext != ".svg" && ext != ".ico") continue;
                std::string fn = toLower(it->path().filename().string());
                bool hasIconWord = (fn.find("icon") != std::string::npos || fn.find("logo") != std::string::npos);
                int rank = 10;
                if (hasIconWord && (ext == ".png" || ext == ".svg")) rank = 0;
                else if (ext == ".svg" || ext == ".png") rank = 1;
                else if (hasIconWord && ext == ".ico") rank = 2;
                else rank = 3;
                if (rank < bestRank) {
                    bestRank = rank;
                    bestIcon = it->path();
                    if (bestRank == 0) break;
                }
            }
        }
        iconSrc = bestIcon;
    }

    // Remove stale icons for this slug
    if (fs::is_directory(iconDir, ec)) {
        std::string pref = desktopId + ".";
        for (const auto& entry : fs::directory_iterator(iconDir, ec)) {
            if (entry.path().filename().string().rfind(pref, 0) == 0) {
                fs::remove(entry.path(), ec);
            }
        }
    }

    std::string iconValue = "application-x-executable";
    if (!iconSrc.empty() && fs::is_regular_file(iconSrc, ec) && fs::file_size(iconSrc, ec) > 0) {
        std::string ext = toLower(iconSrc.extension().string());
        if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
        if (ext != "svg" && ext != "png" && ext != "xpm" && ext != "ico") ext = "png";
        fs::path targetIcon = iconDir / (desktopId + "." + ext);
        fs::copy_file(iconSrc, targetIcon, fs::copy_options::overwrite_existing, ec);
        if (!ec) {
            iconValue = targetIcon.string();
        }
    }

    // Write .desktop atomically
    fs::path tmpDesktop = desktopDir / (desktopId + ".desktop.tmp." + std::to_string(getpid()));
    {
        std::ofstream f(tmpDesktop);
        if (!f.is_open()) {
            cleanupTmp();
            outErr = "Failed to write desktop entry";
            return false;
        }
        f << "[Desktop Entry]\n"
          << "Type=Application\n"
          << "Name=" << appName << "\n";
        if (!appGeneric.empty()) f << "GenericName=" << appGeneric << "\n";
        if (!appComment.empty()) f << "Comment=" << appComment << "\n";
        f << "Exec=" << desktopQuoteExec(targetExec.string()) << "\n";
        if (!isAppImage) f << "Path=" << targetExec.parent_path().string() << "\n";
        f << "Icon=" << iconValue << "\n"
          << "Terminal=" << (appTerminal ? "true" : "false") << "\n"
          << "Categories=" << appCategories << "\n";
        if (!appWmClass.empty()) f << "StartupWMClass=" << appWmClass << "\n";
        f << "X-DynamicNotch-AppImage=true\n";
    }
    fs::rename(tmpDesktop, targetDesktop, ec);
    if (ec) {
        fs::remove(tmpDesktop, ec);
        cleanupTmp();
        outErr = "Failed to finalize desktop entry";
        return false;
    }

    cleanupTmp();
    runQuietCmd({"update-desktop-database", desktopDir.string()});
    outName = appName;
    return true;
}

void AppsService::installDroppedFiles(const std::vector<std::string>& paths) {
    std::vector<std::string> valid;
    for (const auto& p : paths) {
        if (isInstallableFile(p)) valid.push_back(p);
    }
    if (valid.empty()) {
        lastStatusMsg_ = "Drop an .AppImage or executable file";
        lastStatusIsError_ = true;
        if (onChanged) onChanged();
        return;
    }
    if (installing_) return;
    if (installThread_.joinable()) installThread_.join();

    installing_ = true;
    lastStatusMsg_ = (valid.size() == 1)
        ? ("Installing " + fs::path(valid[0]).filename().string() + "...")
        : ("Installing " + std::to_string(valid.size()) + " apps...");
    lastStatusIsError_ = false;
    if (onChanged) onChanged();

    installThread_ = std::thread([this, valid = std::move(valid)]() {
        int okCount = 0;
        std::string lastName;
        std::string lastAction;
        std::string lastErr;
        for (const auto& p : valid) {
            std::string nm, act, err;
            if (installSingleFile(p, nm, act, err)) {
                ++okCount;
                lastName = nm;
                lastAction = act;
            } else {
                lastErr = err;
            }
        }

        std::string msg;
        bool isErr = false;
        if (okCount == 0) {
            msg = lastErr.empty() ? "Install failed" : lastErr;
            isErr = true;
        } else if (okCount == 1 && valid.size() == 1) {
            msg = (lastAction == "updated" ? "Updated " : "Added ") + lastName;
        } else {
            msg = "Installed " + std::to_string(okCount) + " of " + std::to_string(valid.size()) + " apps";
            isErr = (okCount < static_cast<int>(valid.size()));
        }

        {
            std::lock_guard<std::mutex> lk(installMutex_);
            pendingStatusMsg_ = std::move(msg);
            pendingStatusError_ = isErr;
            installFinished_ = true;
        }
        notifyMainThread();
    });
}

bool AppsService::runSelfTest() {
    auto argv = buildExecArgv("\"/opt/My App/app\" --flag %U %%literal");
    if (argv.size() != 3 || argv[0] != "/opt/My App/app" || argv[1] != "--flag" || argv[2] != "%literal") {
        std::fprintf(stderr, "AppsService self-test FAILED: buildExecArgv returned %zu args\n", argv.size());
        return false;
    }

    auto uris = parseUriList("# comment\r\nfile:///home/user/My%20App.AppImage\r\nfile://localhost/opt/bin/foo\n");
    if (uris.size() != 2 || uris[0] != "/home/user/My App.AppImage" || uris[1] != "/opt/bin/foo") {
        std::fprintf(stderr, "AppsService self-test FAILED: parseUriList\n");
        return false;
    }

    std::string tmpPath = "/tmp/dn-selftest-" + std::to_string(getpid()) + ".desktop";
    {
        std::ofstream f(tmpPath);
        f << "[Desktop Entry]\n"
          << "Type=Application\n"
          << "Name=Test App\n"
          << "GenericName=Browser\n"
          << "Exec=/usr/bin/test-app %U\n"
          << "Icon=test-icon\n";
    }
    DesktopApp parsed;
    bool ok = parseDesktopFile(tmpPath, "test-app.desktop", parsed);
    std::error_code ec;
    fs::remove(tmpPath, ec);
    if (!ok || parsed.id != "test-app" || parsed.name != "Test App" || parsed.icon != "test-icon") {
        std::fprintf(stderr, "AppsService self-test FAILED: parseDesktopFile\n");
        return false;
    }
    return true;
}

} // namespace dn
