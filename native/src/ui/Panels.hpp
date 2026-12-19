#pragma once

#include "../anim/Easing.hpp"
#include "../anim/Spring.hpp"
#include "../core/Theme.hpp"
#include "../render/GlRenderer.hpp"
#include "../render/IconCache.hpp"
#include "../render/TextRenderer.hpp"
#include "../services/Calculator.hpp"
#include "Components.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

class PanelManager {
public:
    PanelManager();
    ~PanelManager();

    void onPanelOpened(const std::string& panelName);
    void onPanelClosed(const std::string& panelName);
    void getPanelDimensions(const std::string& panelName, float& outImplicitW, float& outImplicitH) const;

    bool wantsTextInput(const std::string& panelName) const;
    bool isGeometryAnimating(const std::string& panelName) const;

    bool update(const std::string& panelName, double dtMs);
    void draw(GlRenderer& gl, TextRenderer& tr, IconCache& icons,
              const std::string& panelName, float x, float y, float w, float h);

    // Input handling inside the active panel (local coordinates relative to panelArea (0,0)..(w,h))
    bool onPointerMove(const std::string& panelName, float lx, float ly, float w, float h);
    bool onPointerButton(const std::string& panelName, float lx, float ly, float w, float h, int button, bool pressed);
    bool onWheel(const std::string& panelName, float deltaY);
    bool onKeyPress(const std::string& panelName, uint32_t keysym, uint32_t modifiers, const std::string& utf8);
    void setLauncherDragHover(bool hovering);

    std::function<void()> onRequestCollapse;
    std::function<void()> onRequestBackToDashboard;
    std::function<std::string()> getMonitorName;

private:
    // Existing panels (Panels.cpp)
    void drawLauncher(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawNotifications(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawMixer(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawMedia(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawWeather(GlRenderer& gl, TextRenderer& tr, float w, float h);
    void drawPlaceholder(GlRenderer& gl, TextRenderer& tr, const std::string& panelName, float w, float h);

    // P0 panels (PanelsP0.cpp): Calendar, Power, Timer, Clipboard
    void p0OnOpened(const std::string& panelName);
    void p0OnClosed(const std::string& panelName);
    bool p0GetDimensions(const std::string& panelName, float& outW, float& outH) const;
    bool p0Update(const std::string& panelName, double dtMs);
    bool p0IsGeometryAnimating(const std::string& panelName) const;
    void drawCalendar(GlRenderer& gl, TextRenderer& tr, float w, float h);
    void drawPower(GlRenderer& gl, TextRenderer& tr, float w, float h);
    void drawTimer(GlRenderer& gl, TextRenderer& tr, float w, float h);
    void drawClipboard(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    bool p0PointerMove(const std::string& panelName, float lx, float ly, float w, float h);
    bool p0PointerButton(const std::string& panelName, float lx, float ly, float w, float h, int button, bool pressed);
    bool p0Wheel(const std::string& panelName, float deltaY);
    bool p0KeyPress(const std::string& panelName, uint32_t keysym, uint32_t modifiers, const std::string& utf8);

    // P1 panels (PanelsP1.cpp): Sysmon, Wallpaper, Recorder
    void p1OnOpened(const std::string& panelName);
    void p1OnClosed(const std::string& panelName);
    bool p1GetDimensions(const std::string& panelName, float& outW, float& outH) const;
    bool p1Update(const std::string& panelName, double dtMs);
    bool p1IsGeometryAnimating(const std::string& panelName) const;
    void drawSysmon(GlRenderer& gl, TextRenderer& tr, float w, float h);
    void drawWallpaper(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h);
    void drawRecorder(GlRenderer& gl, TextRenderer& tr, float w, float h);
    bool p1PointerMove(const std::string& panelName, float lx, float ly, float w, float h);
    bool p1PointerButton(const std::string& panelName, float lx, float ly, float w, float h, int button, bool pressed);
    bool p1Wheel(const std::string& panelName, float deltaY);
    bool p1KeyPress(const std::string& panelName, uint32_t keysym, uint32_t modifiers, const std::string& utf8);
    void releaseSysmonSparkTex();
    void wallSyncSelection();
    void recToggle();

    // Helpers for Calendar / Power / Timer / Clipboard
    void calResetToday();
    void calShiftMonth(int delta);
    void powerTrigger(int idx);
    void timerEnsureMode();
    void timerToggle();
    void timerReset();
    void clipMoveSelection(int delta);
    void clipEnsureSelectedVisible(float listH);

    // Shared caret
    CaretWidget caret_;

    // ── Launcher state (LauncherPanel.qml) ──
    std::string launcherQuery_;
    int launcherSelected_ = 0;
    int launcherScroll_ = 0;
    int launcherMaxScroll_ = 0;
    int launcherVisibleRows_ = 6;
    SpringValue launcherScrollPos_{0.0, 0.002, 7.4, 0.72};
    SpringValue launcherRubberBand_{0.0, 0.002, 6.2, 0.56};
    SpringValue launcherSelIdxPos_{0.0, 0.002, 8.6, 0.80};
    SpringValue launcherSelAlpha_{1.0, 0.005, 8.5, 0.85};
    SpringValue launcherCapH_{22.0, 0.1, 8.8, 0.65};
    ColorTween launcherCapColor_{Theme::text};
    TweenValue launcherScrollbarAlpha_{0.0};
    double launcherScrollbarHoldMs_ = 0.0;
    TweenValue launcherListFade_{1.0};
    SpringValue launcherListSlideY_{0.0, 0.1, 8.0, 0.78};
    TweenValue launcherCalcMix_{0.0};
    bool launcherLastCalcValid_ = false;
    std::string launcherLastCalcExpr_;
    std::string launcherLastCalcExtra_;
    std::string launcherLastCalcFormatted_;
    int launcherHovered_ = -1;
    bool launcherFilesOnly_ = false;
    bool launcherShowHidden_ = false;
    bool launcherFilesBtnHovered_ = false;
    bool launcherHiddenBtnHovered_ = false;
    Rect launcherClearBtn_;
    Rect launcherFilesBtn_;
    Rect launcherHiddenBtn_;
    struct LauncherRowHit {
        int kind = 0; // 0=app, 1=file, 2=hiddenApp
        std::string key;
        std::string idOrPath;
        std::string dirPath;
        bool isDir = false;
        int index = 0;
        Rect rowRect;
        Rect pinOrFolderRect;
        Rect hideOrUnhideRect;
        Rect deleteRect;
    };
    struct LauncherRowAnim {
        SpringValue offsetY{0.0, 0.15, 6.8, 0.68};      // FLIP vertical reorder offset (px)
        SpringValue pinScale{1.0, 0.002, 9.5, 0.44};    // lively bounce on pin/unpin
        SpringValue pinMix{0.0, 0.002, 8.0, 0.78};      // 0 = unpinned, 1 = pinned tint
        SpringValue actionAlpha{0.0, 0.005, 8.5, 0.82}; // fade/slide for pin/hide/delete
        SpringValue rowScale{1.0, 0.001, 10.5, 0.60};   // press/launch scale
        TweenValue flashAlpha{0.0};                     // subtle launch/pin flash
        Color flashColor{1.0f, 1.0f, 1.0f, 1.0f};
        int lastIdx = -1;
        bool lastPinned = false;
        bool initialized = false;
        bool seenThisFrame = false;
    };
    std::unordered_map<std::string, LauncherRowAnim> launcherRowAnims_;
    std::vector<LauncherRowHit> launcherRowHits_;
    int launcherHoverActionIdx_ = -1; // row index
    int launcherHoverActionBtn_ = 0;  // 0=none, 1=pin/folder, 2=hide/unhide, 3=delete
    std::string launcherPressedKey_;
    int launcherPressedBtn_ = -1;     // 0=row, 1=pin/folder, 2=hide/unhide, 3=delete
    std::string launcherLaunchKey_;
    double launcherLaunchDelayMs_ = 0.0;
    bool launcherLaunchPendingCollapse_ = false;
    bool launcherDragHovering_ = false;
    std::string launcherDeleteArmId_;
    double launcherDeleteArmTimerMs_ = 0.0;
    std::string launcherLastSeenStatus_;
    double launcherStatusTimerMs_ = 0.0;
    std::string calcJustCopied_;
    double calcCopiedTimerMs_ = 0.0;
    Rect calcCardHit_;
    Rect calcCopyBtnHit_;
    bool calcCopyBtnHovered_ = false;
    bool calcCopyBtnPressed_ = false;
    bool calcCardPressed_ = false;
    SpringValue calcCardScale_{1.0, 0.001, 10.0, 0.60};
    SpringValue calcCopyBtnScale_{1.0, 0.001, 10.5, 0.50};
    SpringValue calcCheckScale_{1.0, 0.002, 9.5, 0.44};
    SpringValue calcCapH_{34.0, 0.1, 8.8, 0.65};
    TweenValue calcCopyFlash_{0.0};
    ColorTween calcCardBg_{Color::rgba(1, 1, 1, 0.06f)};
    ColorTween calcCardBd_{Color::rgba(1, 1, 1, 0.10f)};
    ColorTween calcCapCol_{Theme::orange};
    ColorTween calcCopyBg_{Color::rgba(1, 1, 1, 0.09f)};
    ColorTween calcCopyFg_{Theme::text};
    void syncLauncherFileSearch();
    void launcherTriggerCalcCopy(const std::string& formatted);
    void triggerLauncherListTransition();
    void launcherTogglePinAnimated(const std::string& appId);
    void launcherBeginLaunch(const std::string& rowKey);
    void launcherPokeScrollbar();
    std::vector<std::pair<std::string, int>> launcherCaptureRowOrder() const;
    void launcherApplyReorderFlip(const std::vector<std::pair<std::string, int>>& beforeOrder,
                                  const std::string& toggledAppId);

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

    // ── Calendar state (CalendarPanel.qml) ──
    int calYear_ = 2026;
    int calMonth_ = 0; // 0..11
    int calHoveredCell_ = -1;
    bool calPrevHovered_ = false;
    bool calNextHovered_ = false;
    bool calTitleHovered_ = false;
    SpringValue calPrevScale_{1.0, 0.0005};
    SpringValue calNextScale_{1.0, 0.0005};
    Rect calPrevBtn_;
    Rect calNextBtn_;
    Rect calTitleHit_;
    std::array<Rect, 42> calCellHits_{};
    std::array<int, 42> calCellMonthShift_{}; // -1 prev, 0 cur, +1 next

    // ── Power state (PowerPanel.qml) ──
    int powerArmedIdx_ = -1;
    double powerDisarmMs_ = 0.0;
    int powerHoveredIdx_ = -1;
    int powerPressedIdx_ = -1;
    std::array<SpringValue, 5> powerScales_{
        SpringValue(1.0, 0.0005), SpringValue(1.0, 0.0005), SpringValue(1.0, 0.0005),
        SpringValue(1.0, 0.0005), SpringValue(1.0, 0.0005)
    };
    std::array<ColorTween, 5> powerBgColors_{
        ColorTween(Color::hex(0x131818)), ColorTween(Color::hex(0x131818)), ColorTween(Color::hex(0x131818)),
        ColorTween(Color::hex(0x131818)), ColorTween(Color::hex(0x131818))
    };
    std::array<Rect, 5> powerBtnHits_{};

    // ── Timer state (TimerPanel.qml) ──
    SpringValue timerDisplayMin_{15.0, 0.002};
    TweenValue timerRunningMix_{0.0};
    bool timerLastRunning_ = false;
    SpringValue timerStartScale_{1.0, 0.0005};
    SpringValue timerCancelScale_{1.0, 0.0005};
    SpringValue timerPauseScale_{1.0, 0.0005};
    bool timerStartHovered_ = false;
    bool timerStartPressed_ = false;
    bool timerCancelHovered_ = false;
    bool timerCancelPressed_ = false;
    bool timerPauseHovered_ = false;
    bool timerPausePressed_ = false;
    bool timerScrubbing_ = false;
    bool timerDragged_ = false;
    float timerDragStartX_ = 0.0f;
    int timerDragStartMin_ = 15;
    Rect timerRulerHit_;
    Rect timerStartHit_;
    Rect timerCancelHit_;
    Rect timerPauseHit_;
    Rect timerReadoutHit_;

    // ── Clipboard state (ClipboardPanel.qml) ──
    std::string clipQuery_;
    int clipSelected_ = 0;
    float clipScrollPx_ = 0.0f;
    float clipPointerX_ = -1.0f;
    float clipPointerY_ = -1.0f;
    bool clipPointerActive_ = true;
    bool clipClearHovered_ = false;
    int clipDelHoveredIdx_ = -1;
    Rect clipClearBtn_;
    Rect clipListHit_;
    struct ClipRowHit {
        std::string id;
        int index = 0;
        Rect rowRect;
        Rect delRect;
    };
    std::vector<ClipRowHit> clipRowHits_;

    // ── Sysmon state (SysmonPanel.qml) ──
    GLuint sysSparkTex_ = 0;
    int sysSparkW_ = 0;
    int sysSparkH_ = 0;
    uint64_t sysSparkRev_ = 0;
    int sysSparkTone_ = -1; // 0=normal, 1=warn, 2=crit

    // ── Wallpaper state (WallpaperPanel.qml) ──
    std::string wallQuery_;
    int wallSelected_ = 0;
    SpringValue wallScrollPos_{0.0, 0.002};
    bool wallFolderHovered_ = false;
    int wallPressedIdx_ = -1;
    Rect wallFolderHit_;
    struct WallCardHit {
        int index = 0;
        std::string path;
        Rect rect;
    };
    std::vector<WallCardHit> wallCardHits_;

    // ── Recorder state (RecorderPanel.qml) ──
    double recWavePhase_ = 0.0;
    double recDotPhase_ = 0.0;
    bool recBackHovered_ = false;
    bool recVfHovered_ = false;
    int recTargetHovered_ = -1;   // 0=screen, 1=region
    int recCdHovered_ = -1;       // 0..3
    int recQualHovered_ = -1;     // 0..3
    bool recStartHovered_ = false;
    bool recStartPressed_ = false;
    bool recOpenHovered_ = false;
    int recRecentHovered_ = -1;
    bool recDraggingMic_ = false;
    bool recDraggingDesk_ = false;
    SpringValue recStartScale_{1.0, 0.0005};
    Rect recBackHit_;
    Rect recVfHit_;
    std::array<Rect, 2> recTargetHits_{};
    std::array<Rect, 4> recCdHits_{};
    std::array<Rect, 4> recQualHits_{};
    Rect recStartHit_;
    Rect recMicToggleHit_;
    Rect recMicWaveHit_;
    Rect recDeskToggleHit_;
    Rect recDeskWaveHit_;
    Rect recOpenHit_;
    std::vector<std::pair<std::string, Rect>> recRecentHits_;
};

} // namespace dn
