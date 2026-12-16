#include "AppsService.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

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

std::string AppsService::normId(const std::string& id) {
    if (id.size() > 8 && toLower(id.substr(id.size() - 8)) == ".desktop") {
        return id.substr(0, id.size() - 8);
    }
    return id;
}

void AppsService::init(PrefsService& prefs) {
    prefs_ = &prefs;

    pinOrder_ = prefs.loadPins();
    pinSet_.clear();
    for (const auto& p : pinOrder_) pinSet_.insert(normId(p));

    hiddenOrder_ = prefs.loadHiddenApps();
    hiddenSet_.clear();
    for (const auto& h : hiddenOrder_) hiddenSet_.insert(normId(h));

    usage_ = prefs.loadUsage();
    rescan();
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

    std::vector<std::string> dirs;
    if (prefs_) {
        dirs.push_back(prefs_->xdgDataHome() + "/applications");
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

    for (const auto& dir : dirs) {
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
            std::replace(rel.begin(), rel.end(), '/', '-');

            if (seenIds.count(rel)) continue;
            seenIds.insert(rel);

            DesktopApp app;
            if (parseDesktopFile(p.string(), rel, app)) {
                app.pinned = isPinned(app.id);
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
        if (!isHidden(app.id)) {
            visibleApps_.push_back(app);
        }
    }

    std::sort(visibleApps_.begin(), visibleApps_.end(), [this](const DesktopApp& a, const DesktopApp& b) {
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

void AppsService::launch(const DesktopApp& app) {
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
    }
}

void AppsService::togglePin(const std::string& id) {
    std::string norm = normId(id);
    if (pinSet_.count(norm)) {
        pinSet_.erase(norm);
        pinOrder_.erase(std::remove(pinOrder_.begin(), pinOrder_.end(), norm), pinOrder_.end());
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

bool AppsService::runSelfTest() {
    auto argv = buildExecArgv("\"/opt/My App/app\" --flag %U %%literal");
    if (argv.size() != 3 || argv[0] != "/opt/My App/app" || argv[1] != "--flag" || argv[2] != "%literal") {
        std::fprintf(stderr, "AppsService self-test FAILED: buildExecArgv returned %zu args\n", argv.size());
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
