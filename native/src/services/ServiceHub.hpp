#pragma once

#include "../core/EventLoop.hpp"
#include "AppsService.hpp"
#include "AudioService.hpp"
#include "CallsService.hpp"
#include "ClipboardService.hpp"
#include "CpuProfileService.hpp"
#include "DevicesService.hpp"
#include "FileSearchService.hpp"
#include "HyprlandService.hpp"
#include "LiveActivityService.hpp"
#include "MediaService.hpp"
#include "NotifService.hpp"
#include "PrefsService.hpp"
#include "RecorderService.hpp"
#include "SpectrumService.hpp"
#include "SysInfoService.hpp"
#include "SysTogglesService.hpp"
#include "TimersService.hpp"
#include "TrayService.hpp"
#include "WallpapersService.hpp"
#include "WeatherService.hpp"
#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>

namespace dn {

// Unified coordinator owning all real C++ services and shared D-Bus connection.
class ServiceHub {
public:
    static ServiceHub& instance() {
        static ServiceHub hub;
        return hub;
    }

    void init(EventLoop& loop);
    void shutdown();

    // Shared services
    PrefsService prefs;
    HyprlandService hyprland;
    AudioService audio;
    MediaService media;
    NotifService notifs;
    AppsService apps;
    WeatherService weather;
    LiveActivityService live;
    SysInfoService sysInfo;
    SysTogglesService sysToggles;
    CpuProfileService cpuProfile;
    CallsService calls;
    ClipboardService clipboard;
    DevicesService devices;
    TimersService timers;
    TrayService tray;
    RecorderService recorder;
    SpectrumService spectrum;
    WallpapersService wallpapers;
    FileSearchService fileSearch;

    // Last ILA metadata snapshots
    std::string lastSinkName;
    std::string lastSinkIcon = "speaker";
    std::string lastModeKey = "nightLight";
    bool lastModeEnabled = false;
    std::string lastScreenshotMode = "region";
    DeviceEvent lastDevice;
    std::string lastCpuProfileKey = "balanced";
    std::string lastCpuProfileLabel = "Balanced";
    std::string lastCpuProfileIcon = "balance";
    int lastCpuProfileTier = 1;
    std::string lastSavedRecFile;
    std::string lastSavedRecDur = "0:00";

    // Track ILA swipe state (mirrors Island.qml trackPending / prevTrack / swipeDir)
    std::string lastTrackTitle;
    std::string lastTrackArtist;
    std::string lastTrackArt;
    std::string prevTrackTitle;
    std::string prevTrackArtist;
    std::string prevTrackArt;
    bool trackPending = false;
    bool prevTrackSkeleton = false;
    int trackSwipeDir = 1;
    uint64_t trackSwipeSeq = 0;

    // Clock (updated via EventLoop timer aligned to minute/second boundaries)
    std::string timeString = "00:00";
    std::string dateString = "MON 01 JAN";

    // Callbacks into WaylandApp / IslandWindow
    std::function<void()> onStateChanged;
    std::function<void()> onConfigReloaded;
    std::function<void(const std::string& kind, int impulseDir)> onShowOsd;
    std::function<void(const std::string& kind)> onCancelOsd;

    // Called from main loop before poll() to refresh D-Bus poll events
    void syncDbusPoll();

private:
    void updateClock();
    void scheduleNextClockTick();

    EventLoop* loop_ = nullptr;
    std::unique_ptr<sdbus::IConnection> dbusConn_;
    int dbusFd_ = -1;
    uint64_t clockTimerId_ = 0;
};

} // namespace dn
