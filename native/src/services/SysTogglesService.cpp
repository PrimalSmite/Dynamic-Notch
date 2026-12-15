#include "SysTogglesService.hpp"
#include "HyprlandService.hpp"
#include "../core/ProcessUtil.hpp"
#include "../core/Theme.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

SysTogglesService::~SysTogglesService() {
    shutdown();
}

int SysTogglesService::nightTemp() const {
    return Theme::instance().nightTemp;
}

void SysTogglesService::init(HyprlandService& hypr) {
    hypr_ = &hypr;
    lastAppliedNightTemp_ = Theme::instance().nightTemp;
    int rc = std::system("pgrep -x hyprsunset >/dev/null 2>&1");
    nightLight_ = (WIFEXITED(rc) && WEXITSTATUS(rc) == 0);
}

void SysTogglesService::shutdown() {
    if (keepAwakePid_ > 0) {
        kill(keepAwakePid_, SIGTERM);
        int st = 0;
        waitpid(keepAwakePid_, &st, WNOHANG);
        keepAwakePid_ = -1;
    }
    keepAwake_ = false;
}

void SysTogglesService::toggleNightLight() {
    nightLight_ = !nightLight_;
    if (nightLight_) {
        lastAppliedNightTemp_ = Theme::instance().nightTemp;
        std::string cmd =
            "pkill -x hyprsunset 2>/dev/null; "
            "i=0; while pgrep -x hyprsunset >/dev/null 2>&1 && [ $i -lt 15 ]; do sleep 0.03; i=$((i+1)); done; "
            "exec hyprsunset -t " + std::to_string(lastAppliedNightTemp_) + " >/dev/null 2>&1";
        proc::spawnDetachedSh(cmd);
    } else {
        proc::spawnDetachedSh("pkill -x hyprsunset 2>/dev/null");
    }
    if (onModeToggled) onModeToggled("nightLight", nightLight_);
    if (onChanged) onChanged();
}

void SysTogglesService::applyNightTempIfActive() {
    int temp = Theme::instance().nightTemp;
    if (!nightLight_ || temp == lastAppliedNightTemp_) return;
    lastAppliedNightTemp_ = temp;
    std::string cmd =
        "pkill -x hyprsunset 2>/dev/null; "
        "i=0; while pgrep -x hyprsunset >/dev/null 2>&1 && [ $i -lt 15 ]; do sleep 0.03; i=$((i+1)); done; "
        "exec hyprsunset -t " + std::to_string(temp) + " >/dev/null 2>&1";
    proc::spawnDetachedSh(cmd);
}

void SysTogglesService::toggleKeepAwake() {
    if (keepAwake_) {
        if (keepAwakePid_ > 0) {
            kill(keepAwakePid_, SIGTERM);
            int st = 0;
            waitpid(keepAwakePid_, &st, 0);
            keepAwakePid_ = -1;
        }
        keepAwake_ = false;
    } else {
        pid_t pid = fork();
        if (pid == 0) {
            execlp("systemd-inhibit", "systemd-inhibit",
                   "--what=idle", "--who=DynamicNotch", "--why=KeepAwake",
                   "sleep", "infinity", static_cast<char*>(nullptr));
            _exit(127);
        } else if (pid > 0) {
            keepAwakePid_ = pid;
            keepAwake_ = true;
        }
    }
    if (onModeToggled) onModeToggled("keepAwake", keepAwake_);
    if (onChanged) onChanged();
}

void SysTogglesService::toggleGameMode() {
    if (!hypr_) return;
    static const char* kOpts[] = {
        "animations:enabled",
        "decoration:blur:enabled",
        "general:gaps_in",
        "general:gaps_out"
    };

    if (!gameMode_) {
        savedGameOpts_.clear();
        for (const char* opt : kOpts) {
            std::string raw = hypr_->getOptionJson(opt);
            if (raw.empty()) continue;
            try {
                auto j = nlohmann::json::parse(raw);
                if (j.contains("int") && j["int"].is_number_integer()) {
                    savedGameOpts_[opt] = std::to_string(j["int"].get<int>());
                } else if (j.contains("custom") && j["custom"].is_string()) {
                    std::string s = j["custom"].get<std::string>();
                    auto sp = s.find(' ');
                    savedGameOpts_[opt] = (sp != std::string::npos) ? s.substr(0, sp) : s;
                }
            } catch (...) {}
        }
        hypr_->dispatchKeyword("animations:enabled", "0");
        hypr_->dispatchKeyword("decoration:blur:enabled", "0");
        hypr_->dispatchKeyword("general:gaps_in", "0");
        hypr_->dispatchKeyword("general:gaps_out", "0");
        gameMode_ = true;
    } else {
        auto restore = [&](const char* opt, const char* defVal) {
            auto it = savedGameOpts_.find(opt);
            hypr_->dispatchKeyword(opt, (it != savedGameOpts_.end() && !it->second.empty()) ? it->second : defVal);
        };
        restore("animations:enabled", "1");
        restore("decoration:blur:enabled", "1");
        restore("general:gaps_in", "5");
        restore("general:gaps_out", "10");
        gameMode_ = false;
    }

    if (onModeToggled) onModeToggled("gameMode", gameMode_);
    if (onChanged) onChanged();
}

void SysTogglesService::screenshotRegion() {
    proc::spawnDetachedSh(
        "geo=$(slurp 2>/dev/null) || exit 0; "
        "[ -n \"$geo\" ] || exit 0; "
        "grim -g \"$geo\" - | wl-copy -t image/png && "
        "exec /proc/self/exe ipc screenshotTaken region"
    );
}

void SysTogglesService::screenshotFull() {
    proc::spawnDetachedSh(
        "grim - | wl-copy -t image/png && "
        "exec /proc/self/exe ipc screenshotTaken full"
    );
}

void SysTogglesService::notifyScreenshotTaken(const std::string& mode) {
    std::string m = (mode == "full") ? "full" : "region";
    if (onScreenshotTaken) onScreenshotTaken(m);
}

void SysTogglesService::saveClipboardScreenshot() {
    proc::spawnDetachedSh(
        "BASE=\"${XDG_PICTURES_DIR:-$(xdg-user-dir PICTURES 2>/dev/null)}\"; "
        "[ -n \"$BASE\" ] || BASE=\"$HOME\"; "
        "DIR=\"$BASE/Screenshots\"; mkdir -p \"$DIR\" && "
        "tmp=\"$DIR/.shot.tmp.$$\" && "
        "if wl-paste -t image/png > \"$tmp\" 2>/dev/null && [ -s \"$tmp\" ]; then "
        "  mv -f -- \"$tmp\" \"$DIR/shot_$(date +%Y-%m-%d_%H-%M-%S)_$$.png\"; "
        "else rm -f -- \"$tmp\"; fi"
    );
}

void SysTogglesService::editClipboardScreenshot() {
    proc::spawnDetachedSh(
        "if command -v satty >/dev/null 2>&1; then wl-paste -t image/png | satty -f -; "
        "elif command -v swappy >/dev/null 2>&1; then wl-paste -t image/png | swappy -f -; fi"
    );
}

} // namespace dn
