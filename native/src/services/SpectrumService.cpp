#include "SpectrumService.hpp"
#include "../core/ProcessUtil.hpp"
#include "../core/Theme.hpp"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

SpectrumService::~SpectrumService() {
    shutdown();
}

void SpectrumService::init(EventLoop& loop) {
    loop_ = &loop;
    available_ = proc::commandExists("cava");
}

void SpectrumService::shutdown() {
    stopCava();
    loop_ = nullptr;
}

void SpectrumService::setConsumerWanted(const void* consumer, bool wanted, bool mediaPlaying) {
    if (wanted) activeConsumers_.insert(consumer);
    else activeConsumers_.erase(consumer);
    wanted_ = !activeConsumers_.empty();
    playing_ = mediaPlaying;
    bool shouldRun = available_ && wanted_ && playing_;
    if (shouldRun && childPid_ <= 0) {
        startCava();
    } else if (!shouldRun && childPid_ > 0) {
        stopCava();
    }
}

void SpectrumService::onConfigReloaded() {
    const auto& T = Theme::instance();
    if (childPid_ > 0 && (T.spectrumFramerate != activeFps_ || T.spectrumNoiseReduction != activeNoiseRed_)) {
        stopCava();
        if (available_ && wanted_ && playing_) {
            startCava();
        }
    }
}

void SpectrumService::startCava() {
    if (!loop_ || !available_ || childPid_ > 0) return;

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    const auto& T = Theme::instance();
    activeFps_ = std::clamp(T.spectrumFramerate, 5, 60);
    activeNoiseRed_ = std::clamp(T.spectrumNoiseReduction, 0, 100);

    std::string cavaCmd =
        "exec cava -p /dev/stdin <<'EOF'\n"
        "[general]\n"
        "framerate = " + std::to_string(activeFps_) + "\n"
        "bars = 4\n"
        "sleep_timer = 1\n"
        "autosens = 1\n"
        "[input]\n"
        "method = pipewire\n"
        "source = auto\n"
        "[output]\n"
        "method = raw\n"
        "raw_target = /dev/stdout\n"
        "data_format = ascii\n"
        "ascii_max_range = 100\n"
        "bar_delimiter = 59\n"
        "[smoothing]\n"
        "noise_reduction = " + std::to_string(activeNoiseRed_) + "\n"
        "EOF";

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
        execlp("sh", "sh", "-c", cavaCmd.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    childPid_ = pid;
    pipeFd_ = pfd[0];
    buf_.clear();

    loop_->addFd(pipeFd_, POLLIN, [this](short revents) {
        handleReadable(revents);
    });
}

void SpectrumService::stopCava() {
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
    buf_.clear();
    targetLevels_ = {0.0f, 0.0f, 0.0f, 0.0f};
}

void SpectrumService::handleReadable(short revents) {
    if (revents & (POLLERR | POLLHUP)) {
        stopCava();
        return;
    }
    char tmp[512];
    for (;;) {
        ssize_t n = read(pipeFd_, tmp, sizeof(tmp));
        if (n > 0) {
            buf_.append(tmp, static_cast<size_t>(n));
        } else {
            if (n == 0) stopCava();
            break;
        }
    }

    size_t pos = 0;
    std::string lastLine;
    while ((pos = buf_.find('\n')) != std::string::npos) {
        std::string line = buf_.substr(0, pos);
        buf_.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lastLine = std::move(line);
    }
    if (!lastLine.empty()) {
        parseLine(lastLine);
    }
}

void SpectrumService::parseLine(const std::string& line) {
    int vals[4] = {0, 0, 0, 0};
    int parsed = std::sscanf(line.c_str(), "%d;%d;%d;%d", &vals[0], &vals[1], &vals[2], &vals[3]);
    if (parsed < 4) return;

    bool changed = false;
    for (int i = 0; i < 4; ++i) {
        float nv = std::clamp(static_cast<float>(vals[i]) / 100.0f, 0.0f, 1.0f);
        if (std::abs(nv - targetLevels_[i]) >= 0.005f) {
            targetLevels_[i] = nv;
            changed = true;
        }
    }
    if (changed && onLevelsUpdated) {
        onLevelsUpdated();
    }
}

bool SpectrumService::updateSmoothing(double dtMs) {
    float dt = static_cast<float>(std::clamp(dtMs, 0.0, 50.0) / 1000.0);
    bool moving = false;
    for (int i = 0; i < 4; ++i) {
        float tgt = (playing_ && wanted_) ? targetLevels_[i] : 0.0f;
        float cur = displayLevels_[i];
        float rate = (tgt > cur) ? 28.0f : 14.0f; // snappy attack, smooth release
        float k = 1.0f - std::exp(-rate * dt);
        float next = cur + (tgt - cur) * k;
        if (std::abs(next - tgt) < 0.004f) {
            next = tgt;
        } else {
            moving = true;
        }
        displayLevels_[i] = next;
    }
    return moving || (childPid_ > 0);
}

float SpectrumService::level(int band) const {
    if (band < 0 || band >= 4) return 0.0f;
    float v = std::clamp(displayLevels_[static_cast<size_t>(band)], 0.0f, 1.0f);
    return std::pow(v, static_cast<float>(Theme::instance().spectrumPower));
}

} // namespace dn
