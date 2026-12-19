#pragma once

#include "../anim/Easing.hpp"
#include "../anim/Spring.hpp"
#include "../core/Theme.hpp"
#include "../render/GlRenderer.hpp"
#include "../render/IconCache.hpp"
#include "../render/TextRenderer.hpp"
#include "../services/Calculator.hpp"
#include "../services/TrayService.hpp"
#include "Components.hpp"
#include "Panels.hpp"
#include <string>
#include <vector>

namespace dn {

class IslandWindow {
public:
    IslandWindow();

    void setMonitorName(const std::string& name) { monitorName_ = name; }
    const std::string& monitorName() const { return monitorName_; }

    void init(TextRenderer& tr);

    // State control API (matches Island.qml & IPC commands)
    void openPanel(const std::string& name);
    void backToDashboard();
    void collapse();
    void toggle();
    void cyclePanel(int delta);
    void showOsd(const std::string& kind, int impulseDir = 0);
    void cancelOsd(const std::string& kind);
    void triggerImpulse(float dx, float stretchW, float stretchH);
    void triggerVolOvershoot(int dir);
    void toggleNotchHidden();
    bool isNotchHidden() const;
    bool isGameOrManualHidden() const;

    std::string mode() const;
    bool wantsExclusiveKeyboard() const {
        if (dragSessionActive_) return false;
        std::string m = mode();
        return (m == "dashboard" || m == "panel");
    }
    bool isDragSessionActive() const { return dragSessionActive_; }

    // Input region in logical screen coordinates (for wl_surface_set_input_region)
    void getInputRegion(int screenW, int screenH, int& outX, int& outY, int& outW, int& outH) const;

    // Frame update & render
    bool update(TextRenderer& tr, double dtMs);
    void render(GlRenderer& gl, TextRenderer& tr, IconCache& icons, int screenW, int screenH);

    // Wayland Pointer & Keyboard events
    void onPointerMove(float sx, float sy);
    void onPointerLeave();
    void onPointerButton(float sx, float sy, int button, bool pressed);
    void onPointerAxis(float sx, float sy, float deltaY);
    void onKeyPress(uint32_t keysym, uint32_t modifiers, const std::string& utf8);

    // Wayland Drag & Drop lifecycle (matches Island.qml beginDragOpenLauncher/endDragSession)
    void onDragEnter();
    void onDragMotion();
    void onDragLeave();
    void onDragDrop(bool accepted);

private:
    void computeLayoutTargets(TextRenderer& tr);
    void rebuildDockButtons();
    bool isAnyGeomAnimating() const;
    void computeAmbientGlow(Color& outColor, float& outOpacity, bool& outBreathing) const;
    void handleDockRightClick(const std::string& key);
    void handleWingClick(const std::string& kind, int button);
    void handleOsdClick(float lx, float ly, int button);
    float measureLiveSlot(TextRenderer& tr, const std::string& kind, const std::string& part, int overflowCount) const;
    void drawLiveSlot(GlRenderer& gl, TextRenderer& tr, IconCache& icons,
                      const std::string& kind, const std::string& part, int overflowCount,
                      float x, float cy, float slotW);
    void drawProgressRing(GlRenderer& gl, float cx, float cy, float radius, float strokeW,
                          float progress, const Color& fillCol, const Color& trackCol, bool indeterminate = false);
    void renderHomeView(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float bw, float bh);
    void renderOsdView(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float bw, float bh);
    void renderPanelView(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float bw, float bh);
    void renderTrayMenu(GlRenderer& gl, TextRenderer& tr, int screenW, int screenH);
    void openTrayMenu(size_t itemIdx, float anchorScreenX, float anchorScreenY);
    void closeTrayMenu();

    std::string monitorName_;

    // ── Mode & Panel State ──
    bool expanded_ = false;
    std::string panel_;
    std::string loadedPanel_;
    std::string osd_;
    std::string lastOsd_ = "volume";
    bool manualHidden_ = false;

    std::vector<std::string> panelOrder_;
    std::vector<std::string> validPanels_;

    // ── Timers (ms) ──
    double osdTimerMs_ = 0.0;
    double collapseTimerMs_ = 0.0;
    double unloadTimerMs_ = 0.0;
    double overshootResetMs_ = 0.0;
    double dragExitTimerMs_ = 0.0;
    bool dragSessionActive_ = false;
    bool openedForDrag_ = false;

    // ── Elastic Overshoot Impulse (Island.qml lines 750-773) ──
    double volStretchW_ = 0.0;
    double volStretchH_ = 0.0;
    SpringValue volNudgeX_{0.0, 0.02};

    // ── Ambient Rim Glow (Island.qml lines 820-862) ──
    TweenValue glowR_{0.0};
    TweenValue glowG_{0.0};
    TweenValue glowB_{0.0};
    TweenValue glowOpacity_{0.0};
    double glowPulsePhaseMs_ = 0.0;

    // ── Notch Outer Dimensions & Springs (tight epsilon for silky small hover motions) ──
    SpringValue bw_{260.0, 0.02};
    SpringValue bh_{44.0, 0.02};
    SpringValue rad_{17.0, 0.01};
    SpringValue cw_{260.0, 0.02};
    SpringValue ch_{44.0, 0.02};
    SpringValue notchY_{0.0, 0.02};
    TweenValue notchOpacity_{1.0};

    // Cached target dimensions for topRow
    float wsCompactW_ = 0.0f, wsDashW_ = 0.0f;
    float divCompactW_ = 0.0f, divDashW_ = 0.0f;
    float clkCompactW_ = 0.0f, clkDashW_ = 0.0f;
    float clockTextW_ = 0.0f, dateTextW_ = 0.0f;
    float medCompactW_ = 0.0f, medDashW_ = 0.0f, medPillW_ = 0.0f;
    float wthCompactW_ = 0.0f, wthDashW_ = 0.0f, wthRowW_ = 0.0f;
    float notifCompactW_ = 0.0f, notifDashW_ = 0.0f;
    float kbCompactW_ = 0.0f, kbDashW_ = 0.0f, kbTxtW_ = 0.0f;
    float trayDashW_ = 0.0f;
    float compactW_ = 260.0f;
    float layoutOsdW_ = 260.0f;
    float dashW_ = 460.0f;
    float targetBw_ = 260.0f;
    float activePanelInnerW_ = 420.0f;
    float activePanelInnerH_ = 232.0f;
    float activePanelW_ = 448.0f;
    float activePanelH_ = 260.0f;

    // ── Home Surface Animations ──
    SpringValue p_{0.0, 0.0005};
    TweenValue dashAlpha_{0.0};
    TweenValue compactAlpha_{1.0};
    TweenValue homeOpacity_{1.0};
    SpringValue homeScale_{1.0, 0.0005};
    SpringValue topRowScale_{1.0, 0.0005};

    // ── Top Row Sub-Widgets & Pill Hover/Press Springs ──
    WorkspacesWidget workspaces_;
    RollingClockWidget mainClock_;

    SpringValue clkPillScale_{1.0, 0.0005};
    SpringValue wthPillScale_{1.0, 0.0005};
    SpringValue medPillScale_{1.0, 0.0005};
    SpringValue notifPillScale_{1.0, 0.0005};
    SpringValue kbPillScale_{1.0, 0.0005};

    TweenValue clkHoverAlpha_{0.0};
    TweenValue wthHoverAlpha_{0.0};
    TweenValue medHoverAlpha_{0.0};
    TweenValue notifHoverAlpha_{0.0};
    TweenValue kbHoverAlpha_{0.0};

    Rect clkPillHit_;
    Rect wthPillHit_;
    Rect medPillHit_;
    Rect notifPillHit_;
    Rect kbPillHit_;

    bool clkHovered_ = false, clkPressed_ = false;
    bool wthHovered_ = false, wthPressed_ = false;
    bool medHovered_ = false, medPressed_ = false;
    bool notifHovered_ = false, notifPressed_ = false;
    bool kbHovered_ = false, kbPressed_ = false;

    // ── System Tray (Dashboard Row 1 + DBusMenu Popup) ──
    std::vector<Rect> trayBtnHits_;
    std::vector<SpringValue> trayBtnScales_;
    int trayHoveredIdx_ = -1;
    int trayPressedIdx_ = -1;

    bool trayMenuOpen_ = false;
    size_t trayMenuItemIdx_ = 0;
    std::vector<TrayMenuEntry> trayMenuEntries_;
    float trayMenuAnchorX_ = 0.0f;
    float trayMenuAnchorY_ = 0.0f;
    Rect trayMenuRect_;
    int trayMenuHoveredIdx_ = -1;
    float trayMenuScrollPx_ = 0.0f;
    struct TrayMenuRowHit {
        int32_t id = 0;
        bool enabled = true;
        int entryIndex = 0;
        Rect rect;
    };
    std::vector<TrayMenuRowHit> trayMenuRowHits_;

    // ── Row 2: Dock Bar ──
    std::vector<StripButtonWidget> dockButtons_;
    Rect dockBarHit_;
    float wheelAcc_ = 0.0f;
    float dockWheelAcc_ = 0.0f;

    // ── Live Activity (LA) Left & Right Wings ──
    std::string leftWingKind_;
    std::string rightWingKind_;
    std::string leftWingPart_ = "compact";
    std::string rightWingPart_ = "compact";
    int rightWingOverflow_ = 0;
    std::string pinnedSecondaryKind_;
    float leftWingCompactW_ = 0.0f;
    float rightWingCompactW_ = 0.0f;
    Rect leftWingHit_;
    Rect rightWingHit_;
    bool leftWingHovered_ = false, leftWingPressed_ = false;
    bool rightWingHovered_ = false, rightWingPressed_ = false;
    SpringValue leftWingScale_{1.0, 0.0005};
    SpringValue rightWingScale_{1.0, 0.0005};
    TweenValue leftWingHoverAlpha_{0.0};
    TweenValue rightWingHoverAlpha_{0.0};
    SpringValue mediaArtScale_{1.0, 0.0005};
    TweenValue mediaArtOpacity_{1.0};
    double liveWavePhaseMs_ = 0.0;

    // ── OSD & Panel MorphViews ──
    MorphViewState osdMorph_{0.86, -9.0};
    BarWidget osdVolBar_;
    SpringValue dndIconPop_{1.0, 0.0005};
    SpringValue micIconPop_{1.0, 0.0005};
    SpringValue osdIconPop_{1.0, 0.0005};
    SpringValue recCountdownRing_{1.0, 0.002};
    double dashWavePhaseMs_ = 0.0;
    double osdAnimPhaseMs_ = 0.0;
    int lastRecCountdownLeft_ = -1;

    // Interactive OSD action button hitboxes (populated during renderOsdView in notch-body coords)
    Rect osdBtn1Hit_;
    Rect osdBtn2Hit_;
    Rect osdBtn3Hit_;
    int hoveredOsdBtn_ = 0; // 0 = none, 1..3 = button index

    // Track ILA swipe & hover controls
    uint64_t seenTrackSwipeSeq_ = 0;
    TweenValue trackOutX_{0.0};
    TweenValue trackOutOp_{0.0};
    TweenValue trackInX_{0.0};
    TweenValue trackInOp_{1.0};
    SpringValue trackArtScale_{1.0, 0.0005};
    TweenValue trackHoverAlpha_{0.0};
    Color cachedTrackAccent_ = Theme::green;

    MorphViewState panelMorph_{0.85, -14.0};
    TweenValue panelAppearOpacity_{1.0};
    SpringValue panelAppearScale_{1.0, 0.0005};
    SpringValue panelSlideX_{0.0, 0.02};
    PanelManager panels_;

    // ── Pointer Tracking ──
    float pointerX_ = -1000.0f;
    float pointerY_ = -1000.0f;
    bool notchHovered_ = false;
    int lastScreenW_ = 1920;
    int lastScreenH_ = 1080;
    uint64_t seenConfigRev_ = 0;
};

} // namespace dn
