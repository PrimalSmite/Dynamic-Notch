#include "TimersService.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

static int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

TimersService::~TimersService() {
    shutdown();
}

void TimersService::init(EventLoop& loop) {
    loop_ = &loop;
}

void TimersService::shutdown() {
    if (loop_ && tickTimerId_) {
        loop_->cancelTimer(tickTimerId_);
        tickTimerId_ = 0;
    }
    loop_ = nullptr;
}

std::string TimersService::fmt(int seconds) {
    int s = std::max(0, seconds);
    int h = s / 3600;
    int m = (s % 3600) / 60;
    int sec = s % 60;
    char buf[32];
    if (h > 0) std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, sec);
    else std::snprintf(buf, sizeof(buf), "%02d:%02d", m, sec);
    return buf;
}

double TimersService::progress() const {
    if (mode_ == "timer") {
        return totalSec_ > 0 ? std::clamp(static_cast<double>(remainSec_) / static_cast<double>(totalSec_), 0.0, 1.0) : 0.0;
    }
    return static_cast<double>(elapsedSec_ % 60) / 60.0;
}

std::string TimersService::display() const {
    return fmt(mode_ == "timer" ? remainSec_ : elapsedSec_);
}

std::string TimersService::compactDisplay() const {
    int s = std::max(0, mode_ == "timer" ? remainSec_ : elapsedSec_);
    if (s < 60) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0:%02d", s);
        return buf;
    }
    return display();
}

void TimersService::setMode(const std::string& nextMode) {
    if (nextMode != "timer" && nextMode != "stopwatch") return;
    if (mode_ == nextMode) return;
    running_ = false;
    paused_ = false;
    mode_ = nextMode;
    syncTickTimer();
    if (onChanged) onChanged();
}

void TimersService::setPreset(int seconds) {
    mode_ = "timer";
    running_ = false;
    paused_ = false;
    totalSec_ = std::clamp(seconds, 5, 7200);
    remainSec_ = totalSec_;
    syncTickTimer();
    if (onChanged) onChanged();
}

void TimersService::addSeconds(int delta) {
    if (mode_ != "timer") return;
    totalSec_ = std::clamp(totalSec_ + delta, 10, 7200);
    if (!running_) {
        remainSec_ = totalSec_;
    } else {
        remainSec_ = std::clamp(remainSec_ + delta, 1, 7200);
        if (!paused_) endEpochMs_ = nowMs() + static_cast<int64_t>(remainSec_) * 1000;
    }
    if (onChanged) onChanged();
}

void TimersService::toggleStart() {
    if (!running_) {
        if (mode_ == "timer") {
            if (remainSec_ <= 0) remainSec_ = totalSec_;
            endEpochMs_ = nowMs() + static_cast<int64_t>(remainSec_) * 1000;
        } else {
            startEpochMs_ = nowMs() - static_cast<int64_t>(elapsedSec_) * 1000;
        }
        running_ = true;
        paused_ = false;
    } else if (!paused_) {
        paused_ = true;
    } else {
        if (mode_ == "timer") {
            endEpochMs_ = nowMs() + static_cast<int64_t>(remainSec_) * 1000;
        } else {
            startEpochMs_ = nowMs() - static_cast<int64_t>(elapsedSec_) * 1000;
        }
        paused_ = false;
    }
    syncTickTimer();
    if (onChanged) onChanged();
}

void TimersService::reset() {
    running_ = false;
    paused_ = false;
    if (mode_ == "timer") {
        remainSec_ = totalSec_;
    } else {
        elapsedSec_ = 0;
        laps_.clear();
        lapCounter_ = 0;
    }
    syncTickTimer();
    if (onChanged) onChanged();
}

void TimersService::addLap() {
    if (mode_ != "stopwatch" || !running_ || paused_) return;
    lapCounter_++;
    laps_.insert(laps_.begin(), fmt(elapsedSec_));
    if (laps_.size() > 20) laps_.resize(20);
    if (onChanged) onChanged();
}

void TimersService::syncTickTimer() {
    if (!loop_) return;
    bool need = running_ && !paused_;
    if (need && tickTimerId_ == 0) {
        tickTimerId_ = loop_->addTimer(250, true, [this]() { tick(); });
    } else if (!need && tickTimerId_ != 0) {
        loop_->cancelTimer(tickTimerId_);
        tickTimerId_ = 0;
    }
}

void TimersService::tick() {
    int64_t now = nowMs();
    if (mode_ == "timer") {
        int rem = static_cast<int>(std::ceil(static_cast<double>(endEpochMs_ - now) / 1000.0));
        if (rem > 0) {
            if (rem != remainSec_) {
                remainSec_ = rem;
                if (onChanged) onChanged();
            }
        } else {
            remainSec_ = 0;
            running_ = false;
            paused_ = false;
            syncTickTimer();
            if (onChanged) onChanged();
            if (onFinished) onFinished();
        }
    } else {
        int el = std::max(0, static_cast<int>((now - startEpochMs_) / 1000));
        if (el != elapsedSec_) {
            elapsedSec_ = el;
            if (onChanged) onChanged();
        }
    }
}

} // namespace dn
