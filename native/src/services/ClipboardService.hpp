#pragma once

#include "../core/EventLoop.hpp"
#include "../core/Theme.hpp"
#include <functional>
#include <string>
#include <sys/types.h>

namespace dn {

// Event-driven Wayland clipboard watcher using `wl-paste --watch` (0% idle CPU).
// Matches services/Clipboard.qml ILA metadata: text / image / url / color swatch.
class ClipboardService {
public:
    ~ClipboardService();

    void init(EventLoop& loop);
    void shutdown();

    bool available() const { return available_; }
    const std::string& lastKind() const { return lastKind_; }       // "text" | "image" | "url" | "color"
    const std::string& lastPreview() const { return lastPreview_; }
    const std::string& lastUrl() const { return lastUrl_; }
    const std::string& lastColorHex() const { return lastColorHex_; }
    Color lastColor() const { return lastColor_; }

    void suppressForMs(int ms);
    void openLastUrl() const;

    std::function<void()> onCopied;

private:
    void handleReadable(short revents);
    void processEventLine(const std::string& line);

    EventLoop* loop_ = nullptr;
    pid_t childPid_ = -1;
    int pipeFd_ = -1;
    std::string buf_;

    bool available_ = false;
    bool primed_ = false;
    uint64_t suppressUntilMs_ = 0;

    std::string lastKind_ = "text";
    std::string lastPreview_;
    std::string lastUrl_;
    std::string lastColorHex_;
    Color lastColor_ = Color::rgba(0, 0, 0, 0);
};

} // namespace dn
