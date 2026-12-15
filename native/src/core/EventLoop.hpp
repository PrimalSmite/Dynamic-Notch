#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <poll.h>
#include <vector>

namespace dn {

// Event-driven multi-fd poll() multiplexer with eventfd cross-thread wakeup
// and millisecond timers. Achieves ~0.0% idle CPU by sleeping indefinitely
// until an fd becomes ready or the next scheduled timer expires.
class EventLoop {
public:
    using FdCallback = std::function<void(short revents)>;
    using TimerCallback = std::function<void()>;
    using Task = std::function<void()>;

    EventLoop();
    ~EventLoop();

    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;

    // Register / update / remove an fd watch
    void addFd(int fd, short events, FdCallback cb);
    void updateFdEvents(int fd, short events);
    void removeFd(int fd);

    // Schedule a one-shot or repeating timer. Returns timer id (>0).
    uint64_t addTimer(int delayMs, bool repeat, TimerCallback cb);
    void cancelTimer(uint64_t timerId);

    // Thread-safe post onto main loop thread (wakes poll via eventfd)
    void post(Task task);

    // Async-signal-safe wakeup (safe to call from SIGINT/SIGTERM handler)
    void wakeSignalSafe() noexcept;

    // Run one poll iteration with optional max timeout override (ms, <0 = no cap).
    // Returns number of ready fds (or 0 on timeout, -1 on fatal error).
    int pollOnce(int maxTimeoutMs = -1);

    // Drain posted tasks and expired timers without blocking
    void dispatchPending();

    static uint64_t monotonicMs();
    static uint64_t monotonicNs();

private:
    struct FdWatch {
        int fd = -1;
        short events = 0;
        FdCallback cb;
    };

    struct TimerEntry {
        uint64_t id = 0;
        uint64_t fireAtMs = 0;
        int intervalMs = 0;
        bool repeat = false;
        bool cancelled = false;
        TimerCallback cb;
    };

    void drainWakeup();
    void drainTasks();
    void fireTimers();
    int nextTimerTimeoutMs() const;

    int wakeupFd_ = -1;
    std::vector<FdWatch> watches_;
    std::vector<TimerEntry> timers_;
    uint64_t nextTimerId_ = 1;

    std::mutex taskMutex_;
    std::vector<Task> pendingTasks_;
};

} // namespace dn
