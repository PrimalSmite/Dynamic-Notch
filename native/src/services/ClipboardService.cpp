#include "ClipboardService.hpp"
#include "../core/ProcessUtil.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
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

ClipboardService::~ClipboardService() {
    shutdown();
}

void ClipboardService::init(EventLoop& loop) {
    loop_ = &loop;
    if (!proc::commandExists("wl-paste")) {
        available_ = false;
        return;
    }

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    // Emit one line per clipboard change:
    //   IMG
    //   TXT<tab><sanitized single-line text up to 240 bytes>
    static const char* kWatchScript =
        "exec wl-paste --watch sh -c '"
        "types=$(wl-paste -l 2>/dev/null); "
        "if printf \"%s\\n\" \"$types\" | grep -q \"^image/\"; then "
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
    childPid_ = pid;
    pipeFd_ = pfd[0];
    available_ = true;

    loop_->addFd(pipeFd_, POLLIN, [this](short revents) {
        handleReadable(revents);
    });
}

void ClipboardService::shutdown() {
    if (pipeFd_ >= 0) {
        if (loop_) loop_->removeFd(pipeFd_);
        close(pipeFd_);
        pipeFd_ = -1;
    }
    if (childPid_ > 0) {
        kill(childPid_, SIGTERM);
        int st = 0;
        waitpid(childPid_, &st, WNOHANG);
        childPid_ = -1;
    }
    loop_ = nullptr;
}

void ClipboardService::suppressForMs(int ms) {
    uint64_t until = steadyNowMs() + static_cast<uint64_t>(std::max(0, ms));
    if (until > suppressUntilMs_) suppressUntilMs_ = until;
}

void ClipboardService::openLastUrl() const {
    if (lastUrl_.rfind("http://", 0) != 0 && lastUrl_.rfind("https://", 0) != 0) return;
    proc::openDetached(lastUrl_);
}

void ClipboardService::handleReadable(short revents) {
    if (revents & (POLLERR | POLLHUP)) {
        shutdown();
        return;
    }
    char tmp[1024];
    for (;;) {
        ssize_t n = read(pipeFd_, tmp, sizeof(tmp));
        if (n > 0) {
            buf_.append(tmp, static_cast<size_t>(n));
        } else {
            if (n == 0) shutdown();
            break;
        }
    }

    size_t pos = 0;
    while ((pos = buf_.find('\n')) != std::string::npos) {
        std::string line = buf_.substr(0, pos);
        buf_.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) processEventLine(line);
    }
}

void ClipboardService::processEventLine(const std::string& line) {
    // First emission on startup reflects pre-existing clipboard contents — prime silently
    if (!primed_) {
        primed_ = true;
        return;
    }
    if (steadyNowMs() < suppressUntilMs_) return;

    lastUrl_.clear();
    lastColorHex_.clear();
    lastColor_ = Color::rgba(0, 0, 0, 0);

    if (line == "IMG") {
        lastKind_ = "image";
        lastPreview_ = "Image Copied";
        if (onCopied) onCopied();
        return;
    }

    if (line.rfind("TXT\t", 0) == 0) {
        std::string txt = line.substr(4);
        // Trim whitespace
        size_t s = 0;
        while (s < txt.size() && std::isspace(static_cast<unsigned char>(txt[s]))) s++;
        size_t e = txt.size();
        while (e > s && std::isspace(static_cast<unsigned char>(txt[e - 1]))) e--;
        txt = txt.substr(s, e - s);
        if (txt.empty()) return;

        // Collapse multiple spaces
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

        // Check hex color (#RGB or #RRGGBB)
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
            // Extract concise domain for preview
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
