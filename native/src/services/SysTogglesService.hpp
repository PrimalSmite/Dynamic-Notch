#pragma once

#include <functional>
#include <string>
#include <sys/types.h>
#include <unordered_map>

namespace dn {

class HyprlandService;

// Global system mode toggles (Night Light, Keep Awake, Game Mode) and screenshot actions.
// Matches services/SysToggles.qml.
class SysTogglesService {
public:
    ~SysTogglesService();

    void init(HyprlandService& hypr);
    void shutdown();

    bool nightLight() const { return nightLight_; }
    int nightTemp() const;
    bool keepAwake() const { return keepAwake_; }
    bool gameMode() const { return gameMode_; }
    bool anyActive() const { return nightLight_ || gameMode_ || keepAwake_; }

    void toggleNightLight();
    void applyNightTempIfActive();
    void toggleKeepAwake();
    void toggleGameMode();

    void screenshotRegion();
    void screenshotFull();
    void notifyScreenshotTaken(const std::string& mode);

    // Screenshot ILA quick actions
    void saveClipboardScreenshot();
    void editClipboardScreenshot();

    std::function<void()> onChanged;
    std::function<void(const std::string& modeKey, bool enabled)> onModeToggled;
    std::function<void(const std::string& mode)> onScreenshotTaken;

private:
    HyprlandService* hypr_ = nullptr;
    bool nightLight_ = false;
    int lastAppliedNightTemp_ = 4200;
    bool keepAwake_ = false;
    bool gameMode_ = false;
    pid_t keepAwakePid_ = -1;

    std::unordered_map<std::string, std::string> savedGameOpts_;
};

} // namespace dn
