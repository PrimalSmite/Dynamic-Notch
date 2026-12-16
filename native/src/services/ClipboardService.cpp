#include "ClipboardService.hpp"
#include "../core/ProcessUtil.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

static uint64_t steadyNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

static bool parseHexColorStr(const std::string& s, std::string& normHex, Color& out) {
    if (s.empty() || s[0] != '#') return false;
    std::string h = s.substr(1);
    for (char c : h) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    }
    if (h.size() == 3) {
        std::string exp;
        exp.reserve(6);
        for (char c : h) { exp.push_back(c); exp.push_back(c); }
        h = exp;
    }
    if (h.size() != 6) return false;
    uint32_t rgb = static_cast<uint32_t>(std::stoul(h, nullptr, 16));
    out = Color::hex(rgb, 1.0f);
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    normHex = "#" + h;
    return true;
}

static std::string utf8Truncate(const std::string& s, size_t maxChars) {
    size_t chars = 0;
    size_t i = 0;
    while (i < s.size() && chars < maxChars) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t step = 1;
        if ((c & 0xE0) == 0xC0) step = 2;
        else if ((c & 0xF0) == 0xE0) step = 3;
        else if ((c & 0xF8) == 0xF0) step = 4;
        if (i + step > s.size()) break;
        i += step;
        chars++;
    }
    if (i < s.size()) {
        std::string out = s.substr(0, i);
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out + "…";
    }
    return s;
}

// ASCII + Cyrillic UTF-8 lowercasing for case-insensitive clipboard search
static std::string utf8Lower(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(std::tolower(c)));
            ++i;
        } else if (c == 0xD0 && i + 1 < s.size()) {
            unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if (c2 == 0x81) {
                // Ё (D0 81) -> ё (D1 91)
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(0x91));
            } else if (c2 >= 0x90 && c2 <= 0x9F) {
                // А..П (D0 90..9F) -> а..п (D0 B0..BF)
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(c2 + 0x20));
            } else if (c2 >= 0xA0 && c2 <= 0xAF) {
                // Р..Я (D0 A0..AF) -> р..я (D1 80..8F)
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(c2 - 0x20));
            } else {
                out.push_back(static_cast<char>(c));
                out.push_back(static_cast<char>(c2));
            }
            i += 2;
        } else {
            out.push_back(static_cast<char>(c));
            ++i;
        }
    }
    return out;
}

static bool fileReadableNonEmpty(const std::string& path) {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

bool ClipboardService::isDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

ClipboardService::~ClipboardService() {
    shutdown();
}

void ClipboardService::init(EventLoop& loop) {
    loop_ = &loop;

    const char* xdgCache = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    std::string cacheBase = (xdgCache && *xdgCache)
                                ? std::string(xdgCache)
                                : (std::string(home ? home : "") + "/.cache");
    thumbDir_ = cacheBase + "/dynamic-notch/cliphist-thumbs/";

    cliphistAvailable_ = proc::commandExists("cliphist") && proc::commandExists("wl-copy");

    if (!proc::commandExists("wl-paste")) {
        available_ = false;
        return;
    }

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    // Emit one line per clipboard change:
    //   SECRET
    //   IMG
    //   TXT<tab><sanitized single-line text up to 240 bytes>
    static const char* kWatchScript =
        "exec wl-paste --watch sh -c '"
        "types=$(wl-paste -l 2>/dev/null); "
        "if printf \"%s\\n\" \"$types\" | grep -qiE \"^(x-kde-passwordManagerHint|application/x-nspasteboard-concealed-type)$\"; then "
        "  printf \"SECRET\\n\"; "
        "elif printf \"%s\\n\" \"$types\" | grep -qi \"^image/\"; then "
        "  printf \"IMG\\n\"; "
        "else "
        "  txt=$(wl-paste -n 2>/dev/null | head -c 240 | tr \"\\r\\n\\t\" \"   \"); "
        "  printf \"TXT\\t%s\\n\" \"$txt\"; "
        "fi'";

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
        execlp("sh", "sh", "-c", kWatchScript, static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    watchPid_ = pid;
    watchFd_ = pfd[0];
    available_ = true;

    loop_->addFd(watchFd_, POLLIN, [this](short revents) {
        handleWatchReadable(revents);
    });
}

void ClipboardService::shutdown() {
    if (loop_) {
        if (debounceTimerId_) { loop_->cancelTimer(debounceTimerId_); debounceTimerId_ = 0; }
        if (promoteTimerId_) { loop_->cancelTimer(promoteTimerId_); promoteTimerId_ = 0; }
    }
    stopListProc();
    stopThumbProc();
    stopDelProc();

    if (watchFd_ >= 0) {
        if (loop_) loop_->removeFd(watchFd_);
        close(watchFd_);
        watchFd_ = -1;
    }
    if (watchPid_ > 0) {
        kill(watchPid_, SIGTERM);
        int st = 0;
        waitpid(watchPid_, &st, WNOHANG);
        watchPid_ = -1;
    }
    loop_ = nullptr;
}

void ClipboardService::setSurfaceOpen(bool open) {
    if (surfaceOpen_ == open) return;
    surfaceOpen_ = open;
    if (surfaceOpen_ && cliphistAvailable_) {
        if (dirty_ || entries_.empty()) {
            refresh();
        }
    }
}

void ClipboardService::refresh() {
    if (!cliphistAvailable_ || !loop_) return;
    dirty_ = false;
    if (listPid_ > 0 || delPid_ > 0 || !delQueue_.empty() || wipeQueued_) {
        pendingRefresh_ = true;
        return;
    }
    startListProc();
}

std::vector<const ClipboardEntry*> ClipboardService::search(const std::string& query) const {
    // Trim & lowercase query
    size_t s = 0;
    while (s < query.size() && std::isspace(static_cast<unsigned char>(query[s]))) ++s;
    size_t e = query.size();
    while (e > s && std::isspace(static_cast<unsigned char>(query[e - 1]))) --e;
    std::string q = utf8Lower(query.substr(s, e - s));

    std::vector<const ClipboardEntry*> out;
    out.reserve(entries_.size());
    for (const auto& entry : entries_) {
        if (q.empty() || entry.lower.find(q) != std::string::npos) {
            out.push_back(&entry);
        }
    }
    return out;
}

void ClipboardService::copyEntry(const std::string& idRef) {
    // Copy by value up front: callers may pass a reference into entries_ (e.g. search() result),
    // which promoteLocal() moves/erases before we spawn cliphist decode.
    std::string id = idRef;
    if (!cliphistAvailable_ || !isDigits(id)) return;

    const ClipboardEntry* found = nullptr;
    for (const auto& e : entries_) {
        if (e.id == id) { found = &e; break; }
    }

    suppressForMs(1500);
    promoteId_ = id;
    promotePreview_ = found ? found->preview : "";

    // Optimistic local promotion & ILA metadata
    lastUrl_.clear();
    lastColorHex_.clear();
    lastColor_ = Color::rgba(0, 0, 0, 0);
    if (found) {
        if (found->isImage) {
            lastKind_ = "image";
            lastPreview_ = "Image Copied";
        } else {
            lastKind_ = "text";
            lastPreview_ = utf8Truncate(found->text, 18);
        }
    }
    promoteLocal(id);
    if (onCopied) onCopied();

    proc::spawnDetachedSh("cliphist decode \"$1\" | wl-copy", {id});

    if (loop_) {
        if (promoteTimerId_) loop_->cancelTimer(promoteTimerId_);
        promoteTimerId_ = loop_->addTimer(900, false, [this]() {
            promoteTimerId_ = 0;
            if (surfaceOpen_) {
                pendingRefresh_ = false;
                refresh();
            } else {
                dirty_ = true;
            }
        });
    }
}

void ClipboardService::promoteLocal(const std::string& id) {
    if (entries_.size() < 2 || entries_[0].id == id) return;
    for (size_t i = 1; i < entries_.size(); ++i) {
        if (entries_[i].id == id) {
            ClipboardEntry item = std::move(entries_[i]);
            entries_.erase(entries_.begin() + static_cast<ptrdiff_t>(i));
            entries_.insert(entries_.begin(), std::move(item));
            if (onEntriesChanged) onEntriesChanged();
            return;
        }
    }
}

void ClipboardService::flushPromotion() {
    std::string stale = std::move(promoteId_);
    std::string prev = std::move(promotePreview_);
    promoteId_.clear();
    promotePreview_.clear();
    if (stale.empty() || entries_.empty()) return;
    if (entries_[0].id == stale) return;
    if (entries_[0].preview != prev) return;
    for (size_t i = 1; i < entries_.size(); ++i) {
        if (entries_[i].id == stale) {
            removeEntry(stale);
            return;
        }
    }
}

void ClipboardService::removeEntry(const std::string& idRef) {
    // Copy by value: caller may pass a reference into entries_ which erase() invalidates.
    std::string id = idRef;
    if (!cliphistAvailable_ || !isDigits(id)) return;
    auto it = std::remove_if(entries_.begin(), entries_.end(),
                             [&](const ClipboardEntry& e) { return e.id == id; });
    if (it != entries_.end()) {
        entries_.erase(it, entries_.end());
        if (onEntriesChanged) onEntriesChanged();
    }
    delQueue_.push_back(id);
    pumpDeletes();
}

void ClipboardService::wipe() {
    if (!cliphistAvailable_) return;
    gen_++;
    pendingRefresh_ = false;
    delQueue_.clear();
    stopListProc();
    stopThumbProc();
    stopDelProc();
    entries_.clear();
    if (onEntriesChanged) onEntriesChanged();
    wipeQueued_ = true;
    pumpDeletes();
}

void ClipboardService::suppressForMs(int ms) {
    uint64_t until = steadyNowMs() + static_cast<uint64_t>(std::max(0, ms));
    if (until > suppressUntilMs_) suppressUntilMs_ = until;
}

void ClipboardService::openLastUrl() const {
    if (lastUrl_.rfind("http://", 0) != 0 && lastUrl_.rfind("https://", 0) != 0) return;
    proc::openDetached(lastUrl_);
}

// ───────────────────────── Async `cliphist list` ─────────────────────────

void ClipboardService::startListProc() {
    if (!loop_ || listPid_ > 0) return;
    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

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
        execlp("cliphist", "cliphist", "list", static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    listPid_ = pid;
    listFd_ = pfd[0];
    listBuf_.clear();
    listRunGen_ = gen_;

    loop_->addFd(listFd_, POLLIN, [this](short revents) {
        handleListReadable(revents);
    });
}

void ClipboardService::handleListReadable(short revents) {
    char tmp[8192];
    bool eof = false;
    for (;;) {
        ssize_t n = read(listFd_, tmp, sizeof(tmp));
        if (n > 0) {
            listBuf_.append(tmp, static_cast<size_t>(n));
        } else if (n == 0) {
            eof = true;
            break;
        } else {
            if (errno != EAGAIN && errno != EWOULDBLOCK) eof = true;
            break;
        }
    }
    if (eof || (revents & (POLLHUP | POLLERR))) {
        finishListProc();
    }
}

void ClipboardService::finishListProc() {
    uint64_t runGen = listRunGen_;
    std::string raw = std::move(listBuf_);
    listBuf_.clear();
    stopListProc();

    if (runGen != gen_) return;

    std::vector<ClipboardEntry> out;
    bool hasMissingThumb = false;

    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        std::string line = (nl == std::string::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? raw.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) continue;
        std::string id = line.substr(0, tab);
        if (!isDigits(id)) continue;

        std::string preview = line.substr(tab + 1);
        ClipboardEntry entry;
        entry.id = id;
        entry.preview = preview;

        // Parse "[[ binary data <size> <unit> <fmt> <W>x<H> ]]"
        static const std::string kPrefix = "[[ binary data ";
        static const std::string kSuffix = " ]]";
        if (preview.size() > kPrefix.size() + kSuffix.size() &&
            preview.compare(0, kPrefix.size(), kPrefix) == 0 &&
            preview.compare(preview.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) {
            std::string inner = preview.substr(kPrefix.size(), preview.size() - kPrefix.size() - kSuffix.size());
            std::string lowerInner = utf8Lower(inner);

            auto hasWord = [&](const char* w) {
                size_t p = lowerInner.find(w);
                while (p != std::string::npos) {
                    bool okL = (p == 0 || !std::isalnum(static_cast<unsigned char>(lowerInner[p - 1])));
                    size_t end = p + std::char_traits<char>::length(w);
                    bool okR = (end >= lowerInner.size() || !std::isalnum(static_cast<unsigned char>(lowerInner[end])));
                    if (okL && okR) return true;
                    p = lowerInner.find(w, p + 1);
                }
                return false;
            };

            if (hasWord("png") || hasWord("jpg") || hasWord("jpeg") ||
                hasWord("gif") || hasWord("bmp") || hasWord("webp")) {
                entry.isImage = true;
                // Tokenize inner: "<num> <unit> <fmt> <W>x<H>"
                std::istringstream iss(inner);
                std::string t1, t2, t3, t4;
                if (iss >> t1 >> t2 >> t3 >> t4) {
                    size_t xpos = t4.find('x');
                    if (xpos != std::string::npos && xpos > 0 && xpos + 1 < t4.size()) {
                        entry.sizeLabel = t1 + " " + t2;
                        entry.label = t3 + " " + t4.substr(0, xpos) + "×" + t4.substr(xpos + 1);
                    } else {
                        entry.label = inner;
                    }
                } else {
                    entry.label = inner;
                }

                std::string candidate = thumbDir_ + id + ".png";
                if (fileReadableNonEmpty(candidate)) {
                    entry.thumbPath = candidate;
                } else {
                    hasMissingThumb = true;
                }
            }
        }

        entry.text = entry.isImage
                         ? (entry.sizeLabel.empty() ? entry.label : (entry.label + " " + entry.sizeLabel))
                         : preview;
        entry.lower = utf8Lower(entry.text);
        out.push_back(std::move(entry));
    }

    entries_ = std::move(out);
    flushPromotion();
    if (onEntriesChanged) onEntriesChanged();

    if (hasMissingThumb) {
        startThumbProc();
    }

    if (pendingRefresh_) {
        pendingRefresh_ = false;
        if (surfaceOpen_) {
            refresh();
        } else {
            dirty_ = true;
        }
    }
}

void ClipboardService::stopListProc() {
    if (listFd_ >= 0) {
        if (loop_) loop_->removeFd(listFd_);
        close(listFd_);
        listFd_ = -1;
    }
    if (listPid_ > 0) {
        kill(listPid_, SIGTERM);
        int st = 0;
        waitpid(listPid_, &st, WNOHANG);
        listPid_ = -1;
    }
}

// ───────────────────────── Async thumbnail warmer ─────────────────────────

void ClipboardService::startThumbProc() {
    if (!loop_ || thumbPid_ > 0) return;
    if (!proc::commandExists("magick") && !proc::commandExists("convert")) return;

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    // Self-contained cache warmer + pruner matching scripts/cliphist-thumbs.sh
    static const char* kThumbScript =
        "IM=''; command -v magick >/dev/null 2>&1 && IM=magick || IM=convert; "
        "cache=\"${XDG_CACHE_HOME:-$HOME/.cache}/dynamic-notch/cliphist-thumbs\"; "
        "mkdir -p \"$cache\"; "
        "list=\"$(cliphist list 2>/dev/null)\" || exit 0; "
        "if [ -z \"$list\" ]; then "
        "  find \"$cache\" -maxdepth 1 -type f \\( -name '*.png' -o -name '*.tmp*' \\) -delete; "
        "  exit 0; "
        "fi; "
        "ids=\"$(mktemp)\"; have=\"$(mktemp)\"; trap 'rm -f \"$ids\" \"$have\"' EXIT INT TERM; "
        "printf '%s\\n' \"$list\" | cut -f1 | LC_ALL=C sort -u > \"$ids\"; "
        "find \"$cache\" -maxdepth 1 -type f -name '*.png' -printf '%f\\n' | sed 's/\\.png$//' | LC_ALL=C sort -u > \"$have\"; "
        "comm -23 \"$have\" \"$ids\" | while IFS= read -r id; do "
        "  case \"$id\" in ''|*[!0-9]*) continue ;; esac; "
        "  rm -f -- \"$cache/$id.png\"; "
        "done; "
        "printf '%s\\n' \"$list\" | awk -F '\\t' '/\\[\\[ binary data / && /(png|jpg|jpeg|gif|bmp|webp)/ {print $1}' | while IFS= read -r id; do "
        "  case \"$id\" in ''|*[!0-9]*) continue ;; esac; "
        "  thumb=\"$cache/$id.png\"; [ -s \"$thumb\" ] && continue; "
        "  tmp=\"$thumb.tmp.$$\"; "
        "  if cliphist decode \"$id\" 2>/dev/null | \"$IM\" -limit memory 64MiB -limit map 128MiB -limit time 3 '-[0]' -strip -resize 128x128 \"png:$tmp\" 2>/dev/null; then "
        "    if [ -s \"$tmp\" ]; then mv -f -- \"$tmp\" \"$thumb\" && printf '%s\\n' \"$id\"; else rm -f -- \"$tmp\"*; fi; "
        "  else rm -f -- \"$tmp\"*; fi; "
        "done";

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
        execlp("sh", "sh", "-c", kThumbScript, static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    thumbPid_ = pid;
    thumbFd_ = pfd[0];
    loop_->addFd(thumbFd_, POLLIN, [this](short revents) {
        handleThumbReadable(revents);
    });
}

void ClipboardService::handleThumbReadable(short revents) {
    char tmp[256];
    bool eof = false;
    bool gotData = false;
    for (;;) {
        ssize_t n = read(thumbFd_, tmp, sizeof(tmp));
        if (n > 0) {
            gotData = true;
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) eof = true;
        break;
    }
    if (eof || (revents & (POLLHUP | POLLERR))) {
        stopThumbProc();
        refreshThumbPaths();
    } else if (gotData) {
        refreshThumbPaths();
    }
}

void ClipboardService::stopThumbProc() {
    if (thumbFd_ >= 0) {
        if (loop_) loop_->removeFd(thumbFd_);
        close(thumbFd_);
        thumbFd_ = -1;
    }
    if (thumbPid_ > 0) {
        kill(thumbPid_, SIGTERM);
        int st = 0;
        waitpid(thumbPid_, &st, WNOHANG);
        thumbPid_ = -1;
    }
}

void ClipboardService::refreshThumbPaths() {
    bool changed = false;
    for (auto& e : entries_) {
        if (!e.isImage) continue;
        std::string candidate = thumbDir_ + e.id + ".png";
        if (e.thumbPath.empty() && fileReadableNonEmpty(candidate)) {
            e.thumbPath = candidate;
            changed = true;
        }
    }
    if (changed && onEntriesChanged) onEntriesChanged();
}

// ───────────────────────── Sequential delete / wipe ─────────────────────────

void ClipboardService::pumpDeletes() {
    if (!loop_ || delPid_ > 0) return;
    if (!wipeQueued_ && delQueue_.empty()) return;

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    bool doWipe = wipeQueued_;
    std::string delId;
    if (doWipe) {
        wipeQueued_ = false;
    } else {
        delId = std::move(delQueue_.front());
        delQueue_.erase(delQueue_.begin());
    }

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
        if (doWipe) {
            execlp("sh", "sh", "-c",
                   "cliphist wipe 2>/dev/null; "
                   "cache=\"${XDG_CACHE_HOME:-$HOME/.cache}/dynamic-notch/cliphist-thumbs\"; "
                   "find \"$cache\" -maxdepth 1 -type f \\( -name '*.png' -o -name '*.tmp*' \\) -delete 2>/dev/null || true",
                   static_cast<char*>(nullptr));
        } else {
            execlp("sh", "sh", "-c", "printf '%s' \"$1\" | cliphist delete", "_", delId.c_str(),
                   static_cast<char*>(nullptr));
        }
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    delPid_ = pid;
    delFd_ = pfd[0];
    loop_->addFd(delFd_, POLLIN, [this](short revents) {
        handleDelReadable(revents);
    });
}

void ClipboardService::handleDelReadable(short revents) {
    char tmp[256];
    bool eof = false;
    for (;;) {
        ssize_t n = read(delFd_, tmp, sizeof(tmp));
        if (n > 0) continue;
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) eof = true;
        break;
    }
    if (eof || (revents & (POLLHUP | POLLERR))) {
        stopDelProc();
        if (wipeQueued_ || !delQueue_.empty()) {
            pumpDeletes();
        } else if (surfaceOpen_) {
            pendingRefresh_ = false;
            refresh();
        } else {
            dirty_ = true;
        }
    }
}

void ClipboardService::stopDelProc() {
    if (delFd_ >= 0) {
        if (loop_) loop_->removeFd(delFd_);
        close(delFd_);
        delFd_ = -1;
    }
    if (delPid_ > 0) {
        kill(delPid_, SIGTERM);
        int st = 0;
        waitpid(delPid_, &st, WNOHANG);
        delPid_ = -1;
    }
}

// ───────────────────────── wl-paste watcher ─────────────────────────

void ClipboardService::handleWatchReadable(short revents) {
    if (revents & (POLLERR | POLLHUP)) {
        if (watchFd_ >= 0) {
            if (loop_) loop_->removeFd(watchFd_);
            close(watchFd_);
            watchFd_ = -1;
        }
        if (watchPid_ > 0) {
            kill(watchPid_, SIGTERM);
            int st = 0;
            waitpid(watchPid_, &st, WNOHANG);
            watchPid_ = -1;
        }
        return;
    }
    char tmp[1024];
    for (;;) {
        ssize_t n = read(watchFd_, tmp, sizeof(tmp));
        if (n > 0) {
            watchBuf_.append(tmp, static_cast<size_t>(n));
        } else {
            break;
        }
    }

    size_t pos = 0;
    while ((pos = watchBuf_.find('\n')) != std::string::npos) {
        std::string line = watchBuf_.substr(0, pos);
        watchBuf_.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) processEventLine(line);
    }
}

void ClipboardService::processEventLine(const std::string& line) {
    // Schedule history sync when surface is open; otherwise mark dirty (0% idle CPU)
    if (surfaceOpen_) {
        if (loop_) {
            if (debounceTimerId_) loop_->cancelTimer(debounceTimerId_);
            debounceTimerId_ = loop_->addTimer(300, false, [this]() {
                debounceTimerId_ = 0;
                if (surfaceOpen_) refresh();
            });
        }
    } else {
        dirty_ = true;
    }

    // First emission on startup reflects pre-existing clipboard contents — prime silently
    if (!primed_) {
        primed_ = true;
        return;
    }
    if (steadyNowMs() < suppressUntilMs_) return;

    lastUrl_.clear();
    lastColorHex_.clear();
    lastColor_ = Color::rgba(0, 0, 0, 0);

    if (line == "SECRET") {
        lastKind_ = "text";
        lastPreview_.clear();
        return;
    }

    if (line == "IMG") {
        lastKind_ = "image";
        lastPreview_ = "Image Copied";
        if (onCopied) onCopied();
        return;
    }

    if (line.rfind("TXT\t", 0) == 0) {
        std::string txt = line.substr(4);
        size_t s = 0;
        while (s < txt.size() && std::isspace(static_cast<unsigned char>(txt[s]))) s++;
        size_t e = txt.size();
        while (e > s && std::isspace(static_cast<unsigned char>(txt[e - 1]))) e--;
        txt = txt.substr(s, e - s);
        if (txt.empty()) return;

        std::string clean;
        clean.reserve(txt.size());
        bool prevSp = false;
        for (char c : txt) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!prevSp) clean.push_back(' ');
                prevSp = true;
            } else {
                clean.push_back(c);
                prevSp = false;
            }
        }

        std::string normHex;
        Color col;
        if (parseHexColorStr(clean, normHex, col)) {
            lastKind_ = "color";
            lastColorHex_ = normHex;
            lastColor_ = col;
            lastPreview_ = normHex;
        } else if ((clean.rfind("http://", 0) == 0 || clean.rfind("https://", 0) == 0) &&
                   clean.find(' ') == std::string::npos) {
            lastKind_ = "url";
            lastUrl_ = clean;
            size_t hostStart = clean.find("://") + 3;
            size_t hostEnd = clean.find('/', hostStart);
            std::string host = (hostEnd == std::string::npos)
                                   ? clean.substr(hostStart)
                                   : clean.substr(hostStart, hostEnd - hostStart);
            if (host.rfind("www.", 0) == 0) host = host.substr(4);
            lastPreview_ = utf8Truncate(host.empty() ? clean : host, 20);
        } else {
            lastKind_ = "text";
            lastPreview_ = utf8Truncate(clean, 18);
        }

        if (onCopied) onCopied();
    }
}

} // namespace dn
