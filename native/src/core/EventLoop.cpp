#include "EventLoop.hpp"

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <sys/eventfd.h>
#include <unistd.h>

namespace dn {

uint64_t EventLoop::monotonicNs() {
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

uint64_t EventLoop::monotonicMs() {
    return monotonicNs() / 1000000ULL;
}

EventLoop::EventLoop() {
    wakeupFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

EventLoop::~EventLoop() {
    if (wakeupFd_ >= 0) {
        close(wakeupFd_);
        wakeupFd_ = -1;
    }
}

void EventLoop::addFd(int fd, short events, FdCallback cb) {
    if (fd < 0) return;
    for (auto& w : watches_) {
        if (w.fd == fd) {
            w.events = events;
            w.cb = std::move(cb);
            return;
        }
    }
    watches_.push_back(FdWatch{fd, events, std::move(cb)});
}

void EventLoop::updateFdEvents(int fd, short events) {
    for (auto& w : watches_) {
        if (w.fd == fd) {
            w.events = events;
            return;
        }
    }
}

void EventLoop::removeFd(int fd) {
    watches_.erase(
        std::remove_if(watches_.begin(), watches_.end(),
                       [fd](const FdWatch& w) { return w.fd == fd; }),
        watches_.end());
}

uint64_t EventLoop::addTimer(int delayMs, bool repeat, TimerCallback cb) {
    if (delayMs < 0) delayMs = 0;
    uint64_t id = nextTimerId_++;
    uint64_t now = monotonicMs();
    timers_.push_back(TimerEntry{
        id,
        now + static_cast<uint64_t>(delayMs),
        delayMs,
        repeat,
        false,
        std::move(cb),
    });
    return id;
}

void EventLoop::cancelTimer(uint64_t timerId) {
    for (auto& t : timers_) {
        if (t.id == timerId) {
            t.cancelled = true;
            return;
        }
    }
}

void EventLoop::post(Task task) {
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        pendingTasks_.push_back(std::move(task));
    }
    wakeSignalSafe();
}

void EventLoop::wakeSignalSafe() noexcept {
    if (wakeupFd_ >= 0) {
        uint64_t one = 1;
        ssize_t r = write(wakeupFd_, &one, sizeof(one));
        (void)r;
    }
}

void EventLoop::drainWakeup() {
    if (wakeupFd_ < 0) return;
    uint64_t val = 0;
    while (read(wakeupFd_, &val, sizeof(val)) > 0) {}
}

void EventLoop::drainTasks() {
    std::vector<Task> batch;
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        batch.swap(pendingTasks_);
    }
    for (auto& fn : batch) {
        if (fn) fn();
    }
}

void EventLoop::fireTimers() {
    uint64_t now = monotonicMs();
    // Copy indices/callbacks because callbacks may add or cancel timers
    std::vector<TimerCallback> due;
    for (auto& t : timers_) {
        if (t.cancelled) continue;
        if (t.fireAtMs <= now) {
            due.push_back(t.cb);
            if (t.repeat) {
                t.fireAtMs = now + static_cast<uint64_t>(std::max(1, t.intervalMs));
            } else {
                t.cancelled = true;
            }
        }
    }
    timers_.erase(
        std::remove_if(timers_.begin(), timers_.end(),
                       [](const TimerEntry& t) { return t.cancelled; }),
        timers_.end());

    for (auto& cb : due) {
        if (cb) cb();
    }
}

int EventLoop::nextTimerTimeoutMs() const {
    if (timers_.empty()) return -1;
    uint64_t now = monotonicMs();
    uint64_t minDiff = UINT64_MAX;
    bool any = false;
    for (const auto& t : timers_) {
        if (t.cancelled) continue;
        any = true;
        if (t.fireAtMs <= now) return 0;
        uint64_t diff = t.fireAtMs - now;
        if (diff < minDiff) minDiff = diff;
    }
    if (!any) return -1;
    return minDiff > 60000ULL ? 60000 : static_cast<int>(minDiff);
}

void EventLoop::dispatchPending() {
    drainWakeup();
    drainTasks();
    fireTimers();
}

int EventLoop::pollOnce(int maxTimeoutMs) {
    // Check if there are already queued tasks before sleeping
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        if (!pendingTasks_.empty()) {
            maxTimeoutMs = 0;
        }
    }

    int timeout = nextTimerTimeoutMs();
    if (maxTimeoutMs >= 0) {
        timeout = (timeout < 0) ? maxTimeoutMs : std::min(timeout, maxTimeoutMs);
    }

    // Snapshot watches so callbacks can mutate watches_ safely
    std::vector<FdWatch> snapshot = watches_;
    std::vector<pollfd> pfds;
    pfds.reserve(snapshot.size() + 1);

    if (wakeupFd_ >= 0) {
        pfds.push_back(pollfd{wakeupFd_, POLLIN, 0});
    }
    for (const auto& w : snapshot) {
        pfds.push_back(pollfd{w.fd, w.events, 0});
    }

    int ret = poll(pfds.data(), static_cast<nfds_t>(pfds.size()), timeout);
    if (ret < 0) {
        if (errno == EINTR) return 0;
        return -1;
    }

    size_t offset = (wakeupFd_ >= 0) ? 1 : 0;
    if (wakeupFd_ >= 0 && (pfds[0].revents & POLLIN)) {
        drainWakeup();
    }

    if (ret > 0) {
        for (size_t i = 0; i < snapshot.size(); ++i) {
            short rev = pfds[i + offset].revents;
            if (rev != 0 && snapshot[i].cb) {
                snapshot[i].cb(rev);
            }
        }
    }

    drainTasks();
    fireTimers();
    return ret;
}

} // namespace dn
