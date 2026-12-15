#include "RecorderService.hpp"
#include "../core/ProcessUtil.hpp"
#include "../core/Theme.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace dn {

namespace fs = std::filesystem;

RecorderService::~RecorderService() {
    shutdown();
}

void RecorderService::init(EventLoop& loop) {
    loop_ = &loop;
    available_ = proc::commandExists("gpu-screen-recorder");

    // Resolve XDG_VIDEOS_DIR -> fallback ~/Videos/Recordings
    const char* xdgVid = std::getenv("XDG_VIDEOS_DIR");
    if (xdgVid && xdgVid[0]) {
        outDir_ = std::string(xdgVid) + "/Recordings";
    } else {
        std::string vid;
        if (FILE* fp = popen("xdg-user-dir VIDEOS 2>/dev/null", "r")) {
            char buf[512];
            if (fgets(buf, sizeof(buf), fp)) {
                vid = buf;
                while (!vid.empty() && (vid.back() == '\n' || vid.back() == '\r')) vid.pop_back();
            }
            pclose(fp);
        }
        if (vid.empty()) {
            const char* home = std::getenv("HOME");
            vid = std::string(home ? home : "/tmp") + "/Videos";
        }
        outDir_ = vid + "/Recordings";
    }
}

void RecorderService::shutdown() {
    if (loop_) {
        if (countdownTimerId_) { loop_->cancelTimer(countdownTimerId_); countdownTimerId_ = 0; }
        if (elapsedTimerId_) { loop_->cancelTimer(elapsedTimerId_); elapsedTimerId_ = 0; }
        if (waitTimerId_) { loop_->cancelTimer(waitTimerId_); waitTimerId_ = 0; }
        if (watchdogTimerId_) { loop_->cancelTimer(watchdogTimerId_); watchdogTimerId_ = 0; }
    }
    if (recPid_ > 0) {
        kill(recPid_, SIGINT);
        int st = 0;
        waitpid(recPid_, &st, WNOHANG);
        recPid_ = -1;
    }
    recording_ = false;
    counting_ = false;
    loop_ = nullptr;
}

std::string RecorderService::elapsedText() const {
    int m = elapsed_ / 60;
    int s = elapsed_ % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

void RecorderService::start(const std::string& monitorName) {
    if (recording_ || counting_ || !available_) return;
    std::string target = monitorName.empty() ? "screen" : monitorName;
    beginCountdown(target);
}

void RecorderService::beginCountdown(const std::string& target) {
    int cdSec = Theme::instance().recCountdown;
    if (cdSec <= 0) {
        launchRecorder(target);
        return;
    }
    countdownTarget_ = target;
    countdownTotal_ = cdSec;
    countdownLeft_ = cdSec;
    counting_ = true;
    if (onCountdownStarted) onCountdownStarted(countdownTotal_);
    if (onCountdownTick) onCountdownTick(countdownLeft_);
    if (onChanged) onChanged();

    if (loop_) {
        if (countdownTimerId_) loop_->cancelTimer(countdownTimerId_);
        countdownTimerId_ = loop_->addTimer(1000, true, [this]() {
            countdownLeft_ = std::max(0, countdownLeft_ - 1);
            if (countdownLeft_ <= 0) {
                if (loop_ && countdownTimerId_) {
                    loop_->cancelTimer(countdownTimerId_);
                    countdownTimerId_ = 0;
                }
                std::string tgt = countdownTarget_;
                counting_ = false;
                countdownTarget_.clear();
                launchRecorder(tgt);
            } else {
                if (onCountdownTick) onCountdownTick(countdownLeft_);
                if (onChanged) onChanged();
            }
        });
    }
}

void RecorderService::cancelCountdown() {
    if (!counting_) return;
    if (loop_ && countdownTimerId_) {
        loop_->cancelTimer(countdownTimerId_);
        countdownTimerId_ = 0;
    }
    counting_ = false;
    countdownLeft_ = 0;
    countdownTarget_.clear();
    if (onCountdownCancelled) onCountdownCancelled();
    if (onChanged) onChanged();
}

void RecorderService::launchRecorder(const std::string& target) {
    std::error_code ec;
    fs::create_directories(outDir_, ec);

    std::time_t now = std::time(nullptr);
    std::tm lt {};
    localtime_r(&now, &lt);
    char ts[64];
    std::snprintf(ts, sizeof(ts), "%04d-%02d-%02d_%02d-%02d-%02d",
                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                  lt.tm_hour, lt.tm_min, lt.tm_sec);
    lastFile_ = outDir_ + "/rec_" + ts + ".mp4";

    const auto& T = Theme::instance();
    std::string fpsStr = std::to_string(std::clamp(T.recFps, 15, 240));
    std::string brStr = std::to_string(std::clamp(T.recBitrateKbps, 1000, 200000));
    std::string codecStr = (T.recCodec == "hevc" || T.recCodec == "h264") ? T.recCodec : "auto";
    std::string curStr = T.recShowCursor ? "yes" : "no";
    bool audDesk = T.recAudioDesktop;
    bool audMic = T.recAudioMic;

    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        std::vector<std::string> args = {
            "gpu-screen-recorder",
            "-w", target,
            "-f", fpsStr,
            "-bm", "cbr",
            "-q", brStr,
            "-cr", "full",
            "-fm", "cfr",
            "-tune", "quality",
            "-k", codecStr,
            "-fallback-cpu-encoding", "yes",
            "-cursor", curStr
        };
        if (audDesk) { args.push_back("-a"); args.push_back("default_output"); }
        if (audMic) { args.push_back("-a"); args.push_back("default_input"); }
        args.push_back("-o");
        args.push_back(lastFile_);

        std::vector<char*> cargs;
        cargs.reserve(args.size() + 1);
        for (auto& a : args) cargs.push_back(a.data());
        cargs.push_back(nullptr);
        execvp(cargs[0], cargs.data());
        _exit(127);
    } else if (pid < 0) {
        return;
    }

    recPid_ = pid;
    elapsed_ = 0;
    recording_ = true;

    if (loop_) {
        if (elapsedTimerId_) loop_->cancelTimer(elapsedTimerId_);
        elapsedTimerId_ = loop_->addTimer(1000, true, [this]() {
            if (!recording_) return;
            elapsed_++;
            if (onChanged) onChanged();
        });
        if (waitTimerId_) loop_->cancelTimer(waitTimerId_);
        waitTimerId_ = loop_->addTimer(250, true, [this]() {
            pollRecorderChild();
        });
    }

    if (onRecordingStarted) onRecordingStarted();
    if (onChanged) onChanged();
}

void RecorderService::pollRecorderChild() {
    if (recPid_ <= 0) return;
    int st = 0;
    pid_t r = waitpid(recPid_, &st, WNOHANG);
    if (r == 0) return;

    recPid_ = -1;
    bool wasRecording = recording_;
    recording_ = false;
    lastSavedDuration_ = elapsedText();
    if (loop_) {
        if (elapsedTimerId_) { loop_->cancelTimer(elapsedTimerId_); elapsedTimerId_ = 0; }
        if (waitTimerId_) { loop_->cancelTimer(waitTimerId_); waitTimerId_ = 0; }
        if (watchdogTimerId_) { loop_->cancelTimer(watchdogTimerId_); watchdogTimerId_ = 0; }
    }
    if (onChanged) onChanged();
    if (wasRecording && !lastFile_.empty()) {
        std::error_code ec;
        if (fs::exists(lastFile_, ec) && fs::file_size(lastFile_, ec) > 0) {
            if (onRecordingSaved) onRecordingSaved(lastFile_, lastSavedDuration_);
        }
    }
}

void RecorderService::stop() {
    if (counting_) {
        cancelCountdown();
        return;
    }
    if (!recording_ || recPid_ <= 0) return;
    kill(recPid_, SIGINT);
    if (loop_ && watchdogTimerId_ == 0) {
        watchdogTimerId_ = loop_->addTimer(8000, false, [this]() {
            watchdogTimerId_ = 0;
            if (recPid_ > 0) {
                kill(recPid_, SIGKILL);
                pollRecorderChild();
            }
        });
    }
}

void RecorderService::toggle(const std::string& monitorName) {
    if (recording_ || counting_) stop();
    else start(monitorName);
}

void RecorderService::openPathDetached(const std::string& path) {
    proc::openDetached(path);
}

void RecorderService::openLastFile() const {
    openPathDetached(lastFile_);
}

void RecorderService::openOutDir() const {
    openPathDetached(outDir_);
}

} // namespace dn
