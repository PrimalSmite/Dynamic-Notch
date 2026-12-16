#include "FileSearchService.hpp"
#include "../core/ProcessUtil.hpp"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

namespace {

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trimStr(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool parseExtQuery(const std::string& q, std::string& outExt) {
    if (q.size() < 3 || q[0] != '*' || q[1] != '.') return false;
    for (size_t i = 2; i < q.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(q[i]);
        if (!std::isalnum(c) && c != '_' && c != '.' && c != '-') return false;
    }
    outExt = q.substr(2);
    return true;
}

} // namespace

FileSearchService::~FileSearchService() {
    shutdown();
}

void FileSearchService::init(EventLoop& loop) {
    loop_ = &loop;
    const char* h = std::getenv("HOME");
    home_ = h ? h : "";
    if (proc::commandExists("fd")) fdBin_ = "fd";
    else if (proc::commandExists("fdfind")) fdBin_ = "fdfind";
    else fdBin_.clear();
}

void FileSearchService::shutdown() {
    if (loop_ && debounceTimerId_) {
        loop_->cancelTimer(debounceTimerId_);
        debounceTimerId_ = 0;
    }
    stopProc();
    loop_ = nullptr;
}

void FileSearchService::search(const std::string& query, int maxResults) {
    std::string q = trimStr(query);
    if (q.empty()) {
        clear();
        return;
    }
    int maxR = std::clamp(maxResults, 1, 50);
    if (q == pendingQuery_ && maxR == pendingMax_ && (searching_ || activeQuery_ == q)) {
        return;
    }
    pendingQuery_ = q;
    pendingMax_ = maxR;
    searching_ = true;
    if (onChanged) onChanged();

    if (loop_) {
        if (debounceTimerId_) loop_->cancelTimer(debounceTimerId_);
        debounceTimerId_ = loop_->addTimer(120, false, [this]() {
            debounceTimerId_ = 0;
            startSearchProc();
        });
    }
}

void FileSearchService::clear() {
    if (loop_ && debounceTimerId_) {
        loop_->cancelTimer(debounceTimerId_);
        debounceTimerId_ = 0;
    }
    gen_++;
    pendingQuery_.clear();
    stopProc();
    bool wasActive = searching_ || !results_.empty() || !activeQuery_.empty();
    searching_ = false;
    activeQuery_.clear();
    results_.clear();
    if (wasActive && onChanged) onChanged();
}

void FileSearchService::open(const std::string& path) const {
    if (path.empty()) return;
    proc::spawnDetachedSh(
        "if command -v gio >/dev/null 2>&1; then exec gio open \"$1\"; else exec xdg-open \"$1\"; fi",
        {path});
}

void FileSearchService::openFolder(const FileSearchItem& item) const {
    open(item.isDir ? item.path : item.dirPath);
}

void FileSearchService::startSearchProc() {
    if (!loop_ || pendingQuery_.empty() || home_.empty()) {
        searching_ = false;
        if (onChanged) onChanged();
        return;
    }
    stopProc();

    gen_++;
    runGen_ = gen_;
    runningQuery_ = pendingQuery_;
    runningMax_ = pendingMax_;
    int fetchLimit = std::min(80, runningMax_ * 3);
    std::string limStr = std::to_string(fetchLimit);

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    std::string ext;
    bool isExt = parseExtQuery(runningQuery_, ext);

    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }

        if (!fdBin_.empty()) {
            if (isExt) {
                execlp(fdBin_.c_str(), fdBin_.c_str(),
                       "--color=never", "--ignore-case", "--max-depth", "6",
                       "--max-results", limStr.c_str(), "--type", "f",
                       "--extension", ext.c_str(), "--", "", home_.c_str(),
                       static_cast<char*>(nullptr));
            } else {
                execlp(fdBin_.c_str(), fdBin_.c_str(),
                       "--color=never", "--ignore-case", "--fixed-strings",
                       "--max-depth", "6", "--max-results", limStr.c_str(),
                       "--", runningQuery_.c_str(), home_.c_str(),
                       static_cast<char*>(nullptr));
            }
        } else if (isExt) {
            execlp("sh", "sh", "-c",
                   "find \"$2\" -maxdepth 6 "
                   "\\( -name '.*' -o -name node_modules -o -name target -o -name __pycache__ -o -name .git \\) -prune -o "
                   "-type f -iname \"*.$1\" -print 2>/dev/null | head -n \"$3\"",
                   "_", ext.c_str(), home_.c_str(), limStr.c_str(),
                   static_cast<char*>(nullptr));
        } else {
            execlp("sh", "sh", "-c",
                   "find \"$2\" -maxdepth 6 "
                   "\\( -name '.*' -o -name node_modules -o -name target -o -name __pycache__ -o -name .git \\) -prune -o "
                   "-iname \"*$1*\" \\( -type d -printf '%p/\\n' -o -print \\) 2>/dev/null | head -n \"$3\"",
                   "_", runningQuery_.c_str(), home_.c_str(), limStr.c_str(),
                   static_cast<char*>(nullptr));
        }
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    procPid_ = pid;
    procFd_ = pfd[0];
    procBuf_.clear();
    loop_->addFd(procFd_, POLLIN, [this](short revents) {
        handleReadable(revents);
    });
}

void FileSearchService::handleReadable(short revents) {
    char tmp[4096];
    bool eof = false;
    for (;;) {
        ssize_t n = read(procFd_, tmp, sizeof(tmp));
        if (n > 0) procBuf_.append(tmp, static_cast<size_t>(n));
        else if (n == 0) { eof = true; break; }
        else { if (errno != EAGAIN && errno != EWOULDBLOCK) eof = true; break; }
    }
    if (eof || (revents & (POLLHUP | POLLERR))) {
        finishProc();
    }
}

void FileSearchService::iconForFile(const std::string& name, bool isDir,
                                    std::string& outIcon, Color& outColor) {
    if (isDir) {
        outIcon = "folder";
        outColor = Theme::blue;
        return;
    }
    auto dot = name.rfind('.');
    std::string ext = (dot != std::string::npos && dot > 0) ? toLowerAscii(name.substr(dot + 1)) : "";

    auto inSet = [&](std::initializer_list<const char*> list) {
        for (const char* x : list) {
            if (ext == x) return true;
        }
        return false;
    };
    if (inSet({"png", "jpg", "jpeg", "webp", "gif", "svg", "bmp", "ico", "avif"})) {
        outIcon = "image"; outColor = Theme::purple; return;
    }
    if (inSet({"mp4", "mkv", "webm", "avi", "mov", "flv"})) {
        outIcon = "movie"; outColor = Theme::pink; return;
    }
    if (inSet({"mp3", "flac", "wav", "ogg", "m4a", "opus", "aac"})) {
        outIcon = "audio_file"; outColor = Theme::teal; return;
    }
    if (inSet({"pdf", "doc", "docx", "odt", "rtf", "txt", "md", "rst"})) {
        outIcon = "description"; outColor = Theme::blue; return;
    }
    if (inSet({"xls", "xlsx", "ods", "csv", "tsv"})) {
        outIcon = "table_chart"; outColor = Theme::green; return;
    }
    if (inSet({"zip", "tar", "gz", "xz", "bz2", "zst", "7z", "rar"})) {
        outIcon = "folder_zip"; outColor = Theme::orange; return;
    }
    if (inSet({"qml", "js", "ts", "py", "rs", "c", "cpp", "h", "hpp", "go", "sh", "bash", "zsh",
               "lua", "json", "toml", "yaml", "yml", "xml", "html", "css"})) {
        outIcon = "code"; outColor = Theme::mint; return;
    }
    outIcon = "draft";
    outColor = Theme::text2;
}

void FileSearchService::finishProc() {
    uint64_t rGen = runGen_;
    std::string raw = std::move(procBuf_);
    procBuf_.clear();
    stopProc();

    if (rGen != gen_) return;

    struct Ranked {
        FileSearchItem item;
        int rank = 3;
        int depth = 0;
    };
    std::vector<Ranked> ranked;

    std::string homePrefix = (!home_.empty() && home_.back() == '/') ? home_ : (home_ + "/");
    std::string qLow = toLowerAscii(runningQuery_);

    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        std::string p = trimStr((nl == std::string::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos));
        pos = (nl == std::string::npos) ? raw.size() : nl + 1;
        if (p.empty()) continue;

        bool isDir = (!p.empty() && p.back() == '/');
        if (isDir && p.size() > 1) p.pop_back();

        auto slash = p.rfind('/');
        std::string name = (slash != std::string::npos) ? p.substr(slash + 1) : p;
        std::string dirPath = (slash != std::string::npos && slash > 0) ? p.substr(0, slash) : "/";

        std::string relDir = dirPath;
        if (dirPath == home_) {
            relDir = "~";
        } else if (dirPath.compare(0, homePrefix.size(), homePrefix) == 0) {
            relDir = "~/" + dirPath.substr(homePrefix.size());
        }

        std::string nLow = toLowerAscii(name);
        int rank = 3;
        if (nLow == qLow) rank = 0;
        else if (nLow.compare(0, qLow.size(), qLow) == 0) rank = 1;
        else if (nLow.find(qLow) != std::string::npos) rank = 2;

        int depth = static_cast<int>(std::count(relDir.begin(), relDir.end(), '/'));

        Ranked r;
        r.item.path = std::move(p);
        r.item.name = name;
        r.item.relDir = std::move(relDir);
        r.item.dirPath = std::move(dirPath);
        r.item.isDir = isDir;
        auto dot = name.rfind('.');
        if (!isDir && dot != std::string::npos && dot > 0) {
            r.item.ext = toLowerAscii(name.substr(dot + 1));
        }
        iconForFile(name, isDir, r.item.icon, r.item.iconColor);
        r.rank = rank;
        r.depth = depth;
        ranked.push_back(std::move(r));
    }

    std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        if (a.depth != b.depth) return a.depth < b.depth;
        if (a.item.isDir != b.item.isDir) return a.item.isDir;
        return a.item.name < b.item.name;
    });

    results_.clear();
    size_t limit = std::min<size_t>(static_cast<size_t>(runningMax_), ranked.size());
    results_.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        results_.push_back(std::move(ranked[i].item));
    }

    searching_ = false;
    activeQuery_ = runningQuery_;
    if (onChanged) onChanged();
}

void FileSearchService::stopProc() {
    if (procFd_ >= 0) {
        if (loop_) loop_->removeFd(procFd_);
        close(procFd_);
        procFd_ = -1;
    }
    if (procPid_ > 0) {
        kill(procPid_, SIGTERM);
        int st = 0;
        waitpid(procPid_, &st, WNOHANG);
        procPid_ = -1;
    }
}

} // namespace dn
