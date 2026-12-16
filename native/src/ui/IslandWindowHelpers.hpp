#pragma once

#include "../services/LiveActivityService.hpp"
#include "../services/ServiceHub.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace dn::island_detail {

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * std::clamp(t, 0.0f, 1.0f);
}

inline float evenCeil(float v) {
    return std::ceil(v * 0.5f) * 2.0f;
}

inline LiveActivityService::ActiveInputs buildLiveInputs() {
    const auto& hub = ServiceHub::instance();
    LiveActivityService::ActiveInputs in;
    in.callActive = hub.calls.active();
    in.recorderActive = hub.recorder.recording();
    in.submapActive = !hub.hyprland.submap().empty();
    in.hasPlayer = hub.media.hasPlayer();
    in.mediaPlaying = hub.media.playing();
    in.timerRunning = hub.timers.running();
    in.micInUse = hub.audio.micInUse();
    in.micMuted = hub.audio.micMuted();
    in.thermalAlert = hub.sysInfo.thermalAlert();
    in.modesActive = hub.sysToggles.anyActive();
    in.audioMuted = hub.audio.muted();
    return in;
}

inline std::string toUpperAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

inline std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

inline std::string submapIconName(const std::string& submap) {
    std::string low = toLowerAscii(submap);
    if (low.find("resize") != std::string::npos) return "open_with";
    if (low.find("pass") != std::string::npos) return "lock_open";
    return "keyboard_command_key";
}

} // namespace dn::island_detail
