#pragma once

#include "../anim/Easing.hpp"
#include "../anim/Spring.hpp"
#include "../core/Theme.hpp"
#include "../render/GlRenderer.hpp"
#include "../render/IconCache.hpp"
#include "../render/TextRenderer.hpp"
#include "../services/Calculator.hpp"
#include "Components.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dn {

class PanelManager {
public:
    PanelManager();
    ~PanelManager() = default;

    void onPanelOpened(const std::string& panelName);
    void getPanelDimensions(const std::string& panelName, float& outImplicitW, float& outImplicitH) const;

    bool wantsTextInput(const std::string& panelName) const;

    bool update(const std::string& panelName, double dtMs);
    void draw(GlRenderer& gl, TextRenderer& tr, IconCache& icons,
              const std::string& panelName, float x, float y, float w, float h);

    // Input handling inside the active panel (local coordinates relative to panelArea (0,0)..(w,h))
    bool onPointerMove(const std::string& panelName, float lx, float ly, float w, float h);
    bool onPointerButton(const std::string& panelName, float lx, float ly, float w, float h, int button, bool pressed);
    bool onWheel(const std::string& panelName, float deltaY);
    bool onKeyPress(const std::string& panelName, uint32_t keysym, const std::string& utf8);

    std::function<void()> onRequestCollapse;

private:
    void drawLauncher(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawNotifications(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawMixer(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawMedia(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawWeather(GlRenderer& gl, TextRenderer& tr, float w, float h);
    void drawPlaceholder(GlRenderer& gl, TextRenderer& tr, const std::string& panelName, float w, float h);

    // Shared caret
    CaretWidget caret_;

    // ── Launcher state (LauncherPanel.qml) ──
    std::string launcherQuery_;
    int launcherSelected_ = 0;
    int launcherScroll_ = 0;
    int launcherHovered_ = -1;
    Rect launcherClearBtn_;
    std::string calcJustCopied_;
    double calcCopiedTimerMs_ = 0.0;

    // ── Notifications state (NotificationsPanel.qml) ──
    int notifScroll_ = 0;
    int notifHovered_ = -1;
    bool notifDndHovered_ = false;
    bool notifClearHovered_ = false;
    SpringValue notifDndScale_{1.0, 0.0005};
    SpringValue notifClearScale_{1.0, 0.0005};
    Rect notifDndBtn_;
    Rect notifClearBtn_;
    struct NotifDismissHit { uint32_t id = 0; Rect rect; };
    std::vector<NotifDismissHit> notifDismissHits_;

    // ── Mixer state (MixerPanel.qml + VolumeCard.qml) ──
    BarWidget mixerMasterBar_;
    BarWidget mixerMicBar_;
    SpringValue mixerMuteScale_{1.0, 0.0005};
    SpringValue mixerMicMuteScale_{1.0, 0.0005};
    bool mixerMuteHovered_ = false;
    bool mixerMicMuteHovered_ = false;
    Rect mixerMasterHit_;
    Rect mixerMasterMuteHit_;
    Rect mixerMicHit_;
    Rect mixerMicMuteHit_;
    bool draggingMaster_ = false;
    bool draggingMic_ = false;
    int draggingStreamIdx_ = -1;
    std::vector<Rect> sinkPillHits_;
    struct StreamHit { uint32_t paIndex = 0; Rect barRect; Rect muteRect; };
    std::vector<StreamHit> streamHits_;

    // ── Media state (MediaPanel.qml + MediaCard.qml) ──
    BarWidget mediaProgBar_;
    SpringValue mediaStarScale_{1.0, 0.0005};
    SpringValue mediaPrevScale_{1.0, 0.0005};
    SpringValue mediaPlayScale_{1.0, 0.0005};
    SpringValue mediaNextScale_{1.0, 0.0005};
    SpringValue mediaSinkScale_{1.0, 0.0005};
    int mediaHoveredBtn_ = -1; // 0=star, 1=prev, 2=play, 3=next, 4=sink
    bool mediaStarred_ = false;
    bool mediaSinkMenuOpen_ = false;
    double mediaWavePhaseMs_ = 0.0;
    Rect mediaStarHit_;
    Rect mediaPrevHit_;
    Rect mediaPlayHit_;
    Rect mediaNextHit_;
    Rect mediaSinkBtnHit_;
    std::vector<Rect> mediaSinkRowHits_;
    std::vector<Rect> mediaPlayerPillHits_;
    double mediaBusSyncAccumMs_ = 0.0;

    // ── Weather state (WeatherPanel.qml) ──
    bool weatherCityHovered_ = false;
    SpringValue weatherCityScale_{1.0, 0.0005};
    Rect weatherCityBtn_;
};

} // namespace dn
