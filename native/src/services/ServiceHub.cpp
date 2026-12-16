#include "ServiceHub.hpp"
#include "../core/Theme.hpp"

#include <cctype>
#include <cstdio>
#include <ctime>

namespace dn {

void ServiceHub::init(EventLoop& loop) {
    loop_ = &loop;

    prefs.onPreferencesReloaded = [this]() {
        hyprland.syncCapsTimer();
        sysInfo.syncTimer();
        sysToggles.applyNightTempIfActive();
        spectrum.onConfigReloaded();
        if (loop_ && clockTimerId_) {
            loop_->cancelTimer(clockTimerId_);
            clockTimerId_ = 0;
        }
        updateClock();
        scheduleNextClockTick();
        if (onConfigReloaded) onConfigReloaded();
        if (onStateChanged) onStateChanged();
    };
    prefs.init(&loop);
    apps.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    apps.init(loop, prefs);

    live.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    live.init(loop);

    weather.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    weather.init(loop, prefs);

    updateClock();
    scheduleNextClockTick();

    // Hyprland direct socket service (workspaces, layout, submap, Caps Lock)
    hyprland.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    hyprland.onLayoutChanged = [this]() {
        if (Theme::instance().showLayoutOsd && onShowOsd) {
            onShowOsd("layout", 0);
        }
    };
    hyprland.onSubmapChanged = [this](const std::string& sub) {
        if (!sub.empty() && onShowOsd) {
            onShowOsd("submap", 0);
        }
    };
    hyprland.onCapsLockChanged = [this](bool /*on*/) {
        if (Theme::instance().liveCapsLock && onShowOsd) {
            onShowOsd("caps", 0);
        }
    };
    hyprland.init(loop);

    // System health (thermal / load / RAM alert wing)
    sysInfo.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    sysInfo.init(loop);

    // System toggles (Night Light, Keep Awake, Game Mode) & screenshots
    sysToggles.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    sysToggles.onModeToggled = [this](const std::string& key, bool enabled) {
        lastModeKey = key;
        lastModeEnabled = enabled;
        if (Theme::instance().liveModeOsd && onShowOsd) {
            onShowOsd("mode", 0);
        }
    };
    sysToggles.onScreenshotTaken = [this](const std::string& mode) {
        lastScreenshotMode = mode;
        clipboard.suppressForMs(1800);
        if (onShowOsd) onShowOsd("screenshot", 0);
    };
    sysToggles.init(hyprland);

    // CPU power profile (system D-Bus)
    cpuProfile.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    cpuProfile.onProfileSwitched = [this](const std::string& key, const std::string& label,
                                          const std::string& icon, int tier) {
        lastCpuProfileKey = key;
        lastCpuProfileLabel = label;
        lastCpuProfileIcon = icon;
        lastCpuProfileTier = tier;
        if (Theme::instance().liveCpuProfileOsd && onShowOsd) {
            onShowOsd("cpu_profile", 0);
        }
    };
    cpuProfile.init(loop);
    lastCpuProfileKey = cpuProfile.profileKey();
    lastCpuProfileLabel = cpuProfile.profileLabel();
    lastCpuProfileIcon = cpuProfile.profileIcon();
    lastCpuProfileTier = cpuProfile.profileTier();

    // Clipboard watcher (wl-paste --watch) + async cliphist history
    clipboard.onCopied = [this]() {
        if (Theme::instance().liveClipboardPulse && onShowOsd) {
            onShowOsd("clipboard", 0);
        }
    };
    clipboard.onEntriesChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    clipboard.init(loop);

    // Discord / Vencord Call LA & ILA tracker + Unix socket bridge
    calls.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    calls.onIncomingStarted = [this]() {
        if (onShowOsd) onShowOsd("call", 0);
    };
    calls.onExpandRequested = [this]() {
        if (onShowOsd) onShowOsd("call", 0);
    };
    calls.onCallEnded = [this]() {
        if (onCancelOsd) onCancelOsd("call");
    };
    calls.init(loop);

    // Hotplug devices watcher (udevadm monitor: gamepad + USB drive)
    devices.onDeviceChanged = [this](const DeviceEvent& ev) {
        const auto& T = Theme::instance();
        if (ev.kind == "gamepad" && !T.liveGamepadOsd) return;
        if (ev.kind == "usb" && !T.liveUsbOsd) return;
        lastDevice = ev;
        if (onShowOsd) onShowOsd("device", 0);
    };
    devices.init(loop);

    // Countdown timer & stopwatch
    timers.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    timers.onFinished = [this]() {
        if (onShowOsd) onShowOsd("timer_done", 0);
    };
    timers.init(loop);

    // Screen recorder (gpu-screen-recorder)
    recorder.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    recorder.onCountdownStarted = [this](int /*total*/) {
        if (onShowOsd) onShowOsd("rec_countdown", 0);
    };
    recorder.onCountdownTick = [this](int /*left*/) {
        if (onStateChanged) onStateChanged();
    };
    recorder.onCountdownCancelled = [this]() {
        if (onCancelOsd) onCancelOsd("rec_countdown");
    };
    recorder.onRecordingStarted = [this]() {
        if (onShowOsd) onShowOsd("rec_start", 0);
    };
    recorder.onRecordingSaved = [this](const std::string& filePath, const std::string& dur) {
        lastSavedRecFile = filePath;
        lastSavedRecDur = dur;
        if (onShowOsd) onShowOsd("rec_saved", 0);
    };
    recorder.init(loop);

    // Lazy 4-band cava audio spectrum (only runs when visible & playing)
    spectrum.onLevelsUpdated = [this]() {
        if (onStateChanged) onStateChanged();
    };
    spectrum.init(loop);

    // Wallpaper scanner, async thumbnail cache, and applier
    wallpapers.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    wallpapers.init(loop);

    // Async $HOME file search for LauncherPanel
    fileSearch.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    fileSearch.init(loop);

    // PipeWire / PulseAudio service
    audio.onChanged = [this]() {
        if (onStateChanged) onStateChanged();
    };
    audio.onVolumeOsd = [this](int dir) {
        if (Theme::instance().showVolumeOsd && onShowOsd) {
            onShowOsd("volume", dir);
        }
    };
    audio.onMicMuteChanged = [this](bool /*muted*/) {
        if (onShowOsd) onShowOsd("mic", 0);
    };
    audio.onSinkChanged = [this](const std::string& desc, const std::string& icon) {
        lastSinkName = desc;
        lastSinkIcon = icon;
        if (onShowOsd) onShowOsd("sink", 0);
    };
    audio.init(loop);

    // Shared D-Bus session bus (MPRIS2 + org.freedesktop.Notifications)
    try {
        dbusConn_ = sdbus::createSessionBusConnection();
        media.onChanged = [this]() {
            live.syncMediaState(media.hasPlayer(), media.playing());
            if (!trackPending && !media.trackTitle().empty()) {
                lastTrackTitle = media.trackTitle();
                lastTrackArtist = media.trackArtist();
                lastTrackArt = media.artUrl();
            }
            if (onStateChanged) onStateChanged();
        };
        media.onSkipRequested = [this](int dir) {
            if (!Theme::instance().liveTrackOsd) return;
            prevTrackTitle = trackPending ? "" : (lastTrackTitle.empty() ? media.trackTitle() : lastTrackTitle);
            prevTrackArtist = trackPending ? "" : (lastTrackArtist.empty() ? media.trackArtist() : lastTrackArtist);
            prevTrackArt = trackPending ? "" : (lastTrackArt.empty() ? media.artUrl() : lastTrackArt);
            prevTrackSkeleton = trackPending;
            trackPending = true;
            trackSwipeDir = (dir != 0) ? dir : 1;
            trackSwipeSeq++;
            if (onShowOsd) onShowOsd("track", trackSwipeDir);
        };
        media.onTrackChanged = [this](int dir) {
            if (!Theme::instance().liveTrackOsd) return;
            bool wasPending = trackPending;
            if (!wasPending) {
                prevTrackTitle = lastTrackTitle;
                prevTrackArtist = lastTrackArtist;
                prevTrackArt = lastTrackArt;
                prevTrackSkeleton = false;
                trackSwipeDir = (dir != 0) ? dir : 1;
                trackSwipeSeq++;
            }
            trackPending = false;
            lastTrackTitle = media.trackTitle();
            lastTrackArtist = media.trackArtist();
            lastTrackArt = media.artUrl();
            if (onShowOsd) onShowOsd("track", wasPending ? 0 : trackSwipeDir);
        };
        media.init(loop, *dbusConn_);
        live.syncMediaState(media.hasPlayer(), media.playing());
        lastTrackTitle = media.trackTitle();
        lastTrackArtist = media.trackArtist();
        lastTrackArt = media.artUrl();

        notifs.onChanged = [this]() {
            if (onStateChanged) onStateChanged();
        };
        notifs.onPopupNotif = [this]() {
            if (onShowOsd) onShowOsd("notif", 0);
        };
        notifs.onDndChanged = [this]() {
            if (onShowOsd) onShowOsd("dnd", 0);
        };
        notifs.resolveAppIcon = [this](const std::string& entry, const std::string& appName) -> std::string {
            auto low = [](std::string v) {
                for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                return v;
            };
            std::string e = low(entry), n = low(appName);
            if (e.size() > 8 && e.compare(e.size() - 8, 8, ".desktop") == 0) e.resize(e.size() - 8);
            const DesktopApp* byName = nullptr;
            for (const auto& a : apps.allApps()) {
                std::string id = low(a.id);
                if (!e.empty() && (id == e || id.find(e) != std::string::npos)) return a.icon;
                if (!n.empty() && !byName && (low(a.name) == n || id == n)) byName = &a;
            }
            if (byName) return byName->icon;
            return n; // fall back to icon theme name matching the app name
        };
        notifs.init(*dbusConn_);

        tray.onChanged = [this]() {
            if (onStateChanged) onStateChanged();
        };
        tray.init(*dbusConn_);

        auto pd = dbusConn_->getEventLoopPollData();
        dbusFd_ = pd.fd;
        if (dbusFd_ >= 0) {
            loop_->addFd(dbusFd_, pd.events, [this](short /*revents*/) {
                if (!dbusConn_) return;
                while (dbusConn_->processPendingEvent()) {}
                syncDbusPoll();
            });
        }
        while (dbusConn_->processPendingEvent()) {}
        syncDbusPoll();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ServiceHub: D-Bus session init failed: %s\n", e.what());
    }
}

void ServiceHub::syncDbusPoll() {
    cpuProfile.syncDbusPoll();
    if (!dbusConn_ || !loop_ || dbusFd_ < 0) return;
    auto pd = dbusConn_->getEventLoopPollData();
    if (pd.fd != dbusFd_) {
        loop_->removeFd(dbusFd_);
        dbusFd_ = pd.fd;
        if (dbusFd_ >= 0) {
            loop_->addFd(dbusFd_, pd.events, [this](short /*revents*/) {
                if (!dbusConn_) return;
                while (dbusConn_->processPendingEvent()) {}
                syncDbusPoll();
            });
        }
    } else {
        loop_->updateFdEvents(dbusFd_, pd.events);
    }
}

void ServiceHub::shutdown() {
    if (loop_ && clockTimerId_) {
        loop_->cancelTimer(clockTimerId_);
        clockTimerId_ = 0;
    }
    if (loop_ && dbusFd_ >= 0) {
        loop_->removeFd(dbusFd_);
        dbusFd_ = -1;
    }
    tray.shutdown();
    notifs.shutdown();
    media.shutdown();
    dbusConn_.reset();
    fileSearch.shutdown();
    wallpapers.shutdown();
    recorder.shutdown();
    spectrum.shutdown();
    timers.shutdown();
    devices.shutdown();
    calls.shutdown();
    clipboard.shutdown();
    cpuProfile.shutdown();
    sysToggles.shutdown();
    sysInfo.shutdown();
    live.shutdown();
    weather.shutdown();
    audio.shutdown();
    hyprland.shutdown();
    apps.shutdown();
    prefs.shutdown();
    loop_ = nullptr;
}

void ServiceHub::updateClock() {
    std::time_t now = std::time(nullptr);
    std::tm lt {};
    localtime_r(&now, &lt);

    char tbuf[16];
    if (Theme::instance().showSeconds) {
        std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
    } else {
        std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    }

    static const char* kDays[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char* kMonths[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    char dbuf[32];
    std::snprintf(dbuf, sizeof(dbuf), "%s %02d %s",
                  kDays[lt.tm_wday % 7], lt.tm_mday, kMonths[lt.tm_mon % 12]);

    bool changed = (timeString != tbuf) || (dateString != dbuf);
    timeString = tbuf;
    dateString = dbuf;
    if (changed && onStateChanged) {
        onStateChanged();
    }
}

void ServiceHub::scheduleNextClockTick() {
    if (!loop_) return;
    std::time_t now = std::time(nullptr);
    std::tm lt {};
    localtime_r(&now, &lt);

    int delayMs = 1000;
    if (!Theme::instance().showSeconds) {
        delayMs = (60 - lt.tm_sec) * 1000 + 50;
    }

    clockTimerId_ = loop_->addTimer(delayMs, false, [this]() {
        clockTimerId_ = 0;
        updateClock();
        scheduleNextClockTick();
    });
}

} // namespace dn
