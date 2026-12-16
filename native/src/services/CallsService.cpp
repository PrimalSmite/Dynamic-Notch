#include "CallsService.hpp"
#include "../core/ProcessUtil.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <fcntl.h>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

namespace {

uint64_t callNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string trimStr(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string hashUrlHex(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

bool fileNonEmpty(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

size_t curlWriteFile(void* ptr, size_t size, size_t nmemb, void* userdata) {
    FILE* fp = static_cast<FILE*>(userdata);
    return std::fwrite(ptr, size, nmemb, fp);
}

} // namespace

CallsService::~CallsService() {
    shutdown();
}

void CallsService::init(EventLoop& loop) {
    loop_ = &loop;
    const char* rt = std::getenv("XDG_RUNTIME_DIR");
    socketPath_ = std::string((rt && *rt) ? rt : "/tmp") + "/dynamic-notch-calls.sock";

    const char* xdgCache = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    std::string cacheBase = (xdgCache && *xdgCache)
                                ? std::string(xdgCache)
                                : (std::string(home ? home : "/tmp") + "/.cache");
    avatarCacheDir_ = cacheBase + "/dynamic-notch/call-avatars";

    wakeFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeFd_ >= 0) {
        loop_->addFd(wakeFd_, POLLIN, [this](short revents) {
            handleWakeFd(revents);
        });
    }
}

void CallsService::shutdown() {
    if (loop_ && tickTimerId_) {
        loop_->cancelTimer(tickTimerId_);
        tickTimerId_ = 0;
    }
    if (avatarThread_.joinable()) avatarThread_.join();
    if (wakeFd_ >= 0) {
        if (loop_) loop_->removeFd(wakeFd_);
        close(wakeFd_);
        wakeFd_ = -1;
    }
    loop_ = nullptr;
}

std::string CallsService::formatDuration(int sec) {
    int s = std::max(0, sec);
    int h = s / 3600;
    int m = (s % 3600) / 60;
    int r = s % 60;
    char buf[32];
    if (h > 0) std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, r);
    else std::snprintf(buf, sizeof(buf), "%d:%02d", m, r);
    return buf;
}

std::string CallsService::elapsedText() const {
    return formatDuration(elapsedSec_);
}

void CallsService::syncTickTimer() {
    if (!loop_) return;
    bool need = (state_ == "active" && startedAtMs_ > 0);
    if (need && tickTimerId_ == 0) {
        tickTimerId_ = loop_->addTimer(1000, true, [this]() {
            if (state_ != "active" || startedAtMs_ == 0) return;
            uint64_t now = callNowMs();
            int nextSec = (now >= startedAtMs_) ? static_cast<int>((now - startedAtMs_) / 1000) : 0;
            if (nextSec != elapsedSec_) {
                elapsedSec_ = nextSec;
                if (onChanged) onChanged();
            }
        });
    } else if (!need && tickTimerId_ != 0) {
        loop_->cancelTimer(tickTimerId_);
        tickTimerId_ = 0;
    }
}

void CallsService::sendAction(const std::string& action) const {
    if (socketPath_.empty()) return;

    nlohmann::json j = {
        {"action", action},
        {"callId", callId_},
        {"app", app_}
    };
    std::string payload = j.dump() + "\n";

    // Native non-blocking AF_UNIX client (no sh/socat/python3 fork needed)
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;

    struct timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 150000; // 150ms max timeout
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (socketPath_.size() < sizeof(addr.sun_path)) {
        std::strncpy(addr.sun_path, socketPath_.c_str(), sizeof(addr.sun_path) - 1);
        if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
            size_t off = 0;
            while (off < payload.size()) {
                ssize_t w = send(fd, payload.data() + off, payload.size() - off, MSG_NOSIGNAL);
                if (w <= 0) break;
                off += static_cast<size_t>(w);
            }
        }
    }
    close(fd);
}

void CallsService::resolveAvatarAsync(const std::string& url) {
    avatarLocalPath_.clear();
    if (url.empty()) return;

    if (url.rfind("file://", 0) == 0) {
        std::string p = url.substr(7);
        if (fileNonEmpty(p)) avatarLocalPath_ = p;
        return;
    }
    if (url[0] == '/') {
        if (fileNonEmpty(url)) avatarLocalPath_ = url;
        return;
    }
    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return;

    std::string cached = avatarCacheDir_ + "/" + hashUrlHex(url) + ".img";
    if (fileNonEmpty(cached)) {
        avatarLocalPath_ = cached;
        return;
    }

    if (avatarThread_.joinable()) avatarThread_.join();
    uint64_t gen = ++avatarGen_;
    std::string cacheDir = avatarCacheDir_;
    avatarThread_ = std::thread([this, url, cached, cacheDir, gen]() {
        std::error_code ec;
        fs::create_directories(cacheDir, ec);
        std::string tmp = cached + ".tmp";
        FILE* fp = std::fopen(tmp.c_str(), "wb");
        if (!fp) return;

        CURL* curl = curl_easy_init();
        CURLcode res = CURLE_FAILED_INIT;
        if (curl) {
            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteFile);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 4L);
            curl_easy_setopt(curl, CURLOPT_USERAGENT, "dynamic-notch/1.1");
            res = curl_easy_perform(curl);
            curl_easy_cleanup(curl);
        }
        std::fclose(fp);

        if (res == CURLE_OK && fileNonEmpty(tmp)) {
            fs::rename(tmp, cached, ec);
            {
                std::lock_guard<std::mutex> lk(avatarMutex_);
                pendingAvatarGen_ = gen;
                pendingAvatarPath_ = cached;
                avatarReady_ = true;
            }
            notifyMainThread();
        } else {
            fs::remove(tmp, ec);
        }
    });
}

void CallsService::notifyMainThread() {
    if (wakeFd_ >= 0) {
        uint64_t one = 1;
        ssize_t r = write(wakeFd_, &one, sizeof(one));
        (void)r;
    }
}

void CallsService::handleWakeFd(short /*revents*/) {
    uint64_t val = 0;
    while (read(wakeFd_, &val, sizeof(val)) > 0) {}

    bool updated = false;
    {
        std::lock_guard<std::mutex> lk(avatarMutex_);
        if (avatarReady_) {
            avatarReady_ = false;
            if (pendingAvatarGen_ == avatarGen_) {
                avatarLocalPath_ = pendingAvatarPath_;
                updated = true;
            }
        }
    }
    if (updated && onChanged) onChanged();
}

void CallsService::incoming(const std::string& id, const std::string& callerName,
                            const std::string& appName, const std::string& avatarUrl,
                            const std::string& subText) {
    std::string nextId = trimStr(id);
    callId_ = nextId.empty() ? ("call-" + std::to_string(callNowMs())) : nextId;
    std::string c = trimStr(callerName);
    caller_ = c.empty() ? "Unknown" : c;
    std::string a = trimStr(appName);
    app_ = a.empty() ? "Discord" : a;
    avatar_ = trimStr(avatarUrl);
    subtitle_ = trimStr(subText);
    muted_ = false;
    deafened_ = false;
    startedAtMs_ = 0;
    elapsedSec_ = 0;
    ilaDismissed_ = false;
    state_ = "ringing";

    syncTickTimer();
    resolveAvatarAsync(avatar_);
    if (onIncomingStarted) onIncomingStarted();
    if (onChanged) onChanged();
}

void CallsService::setActive(const std::string& id, const std::string& callerName,
                             const std::string& appName, const std::string& avatarUrl,
                             const std::string& subText, int isMuted, int isDeafened) {
    std::string nextId = trimStr(id);
    bool sameCall = (!nextId.empty() && nextId == callId_);
    bool wasActive = (state_ == "active" && sameCall);

    if (!nextId.empty()) callId_ = nextId;
    else if (callId_.empty()) callId_ = "call-" + std::to_string(callNowMs());

    std::string c = trimStr(callerName);
    if (!c.empty()) caller_ = c;
    else if (caller_.empty()) caller_ = "Voice Call";

    std::string a = trimStr(appName);
    if (!a.empty()) app_ = a;

    std::string av = trimStr(avatarUrl);
    if (!av.empty() && av != avatar_) {
        avatar_ = av;
        resolveAvatarAsync(avatar_);
    }

    if (!subText.empty() || !sameCall) subtitle_ = trimStr(subText);
    if (isMuted >= 0) muted_ = (isMuted != 0);
    if (isDeafened >= 0) deafened_ = (isDeafened != 0);

    if (!wasActive) {
        startedAtMs_ = callNowMs();
        elapsedSec_ = 0;
        ilaDismissed_ = true;
    }
    state_ = "active";
    syncTickTimer();
    if (onChanged) onChanged();
}

void CallsService::updateState(const std::string& id, bool isMuted, bool isDeafened,
                               const std::string& callerName, const std::string& subText) {
    if (state_ == "idle") return;
    std::string nextId = trimStr(id);
    if (!nextId.empty() && !callId_.empty() && nextId != callId_) return;
    muted_ = isMuted;
    deafened_ = isDeafened;
    std::string c = trimStr(callerName);
    if (!c.empty()) caller_ = c;
    if (!subText.empty()) subtitle_ = trimStr(subText);
    if (onChanged) onChanged();
}

void CallsService::end(const std::string& id) {
    std::string nextId = trimStr(id);
    if (!nextId.empty() && !callId_.empty() && nextId != callId_) return;
    if (state_ == "idle") return;

    state_ = "idle";
    callId_.clear();
    caller_.clear();
    subtitle_.clear();
    avatar_.clear();
    avatarLocalPath_.clear();
    muted_ = false;
    deafened_ = false;
    startedAtMs_ = 0;
    elapsedSec_ = 0;
    ilaDismissed_ = false;

    syncTickTimer();
    if (onCallEnded) onCallEnded();
    if (onChanged) onChanged();
}

void CallsService::minimizeIla() {
    if (!active()) return;
    ilaDismissed_ = true;
    if (onChanged) onChanged();
}

void CallsService::expandIla() {
    if (!active()) return;
    ilaDismissed_ = false;
    if (onExpandRequested) onExpandRequested();
    if (onChanged) onChanged();
}

void CallsService::accept() {
    if (state_ != "ringing") return;
    sendAction("accept");
    startedAtMs_ = callNowMs();
    elapsedSec_ = 0;
    state_ = "active";
    ilaDismissed_ = true;
    syncTickTimer();
    if (onChanged) onChanged();
}

void CallsService::decline() {
    if (state_ != "ringing") return;
    sendAction("decline");
    end(callId_);
}

void CallsService::hangup() {
    if (!active()) return;
    sendAction("hangup");
    end(callId_);
}

void CallsService::toggleMute() {
    if (!active()) return;
    muted_ = !muted_;
    sendAction("toggleMute");
    if (onChanged) onChanged();
}

void CallsService::toggleDeafen() {
    if (!active()) return;
    deafened_ = !deafened_;
    sendAction("toggleDeafen");
    if (onChanged) onChanged();
}

void CallsService::focusApp() {
    if (!active()) return;
    sendAction("focus");
    std::string a = toLowerAscii(app_);
    std::string pattern = (a.find("telegram") != std::string::npos) ? "org\\.telegram\\.desktop|telegram"
                        : (a.find("vesktop") != std::string::npos) ? "vesktop"
                        : "discord|vesktop|armcord";
    proc::spawnDetached({"hyprctl", "dispatch", "focuswindow", "class:^(" + pattern + ")$"});
}

} // namespace dn
