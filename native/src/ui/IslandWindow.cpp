#include "IslandWindow.hpp"
#include "IslandWindowHelpers.hpp"
#include "../services/ServiceHub.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <linux/input-event-codes.h>
#include <unordered_map>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace dn {

using namespace island_detail;

static const char* defaultIconForPanel(const std::string& key) {
    static const std::unordered_map<std::string, const char*> kMap = {
        {"launcher", "apps"},
        {"notifications", "notifications"},
        {"mixer", "volume_up"},
        {"sysmon", "speed"},
        {"recorder", "videocam"},
        {"timer", "timer"},
        {"wallpaper", "wallpaper"},
        {"clipboard", "content_paste"},
        {"notes", "edit_note"},
        {"settings", "settings"},
        {"power", "power_settings_new"},
        {"calendar", "calendar_month"},
        {"weather", "cloud"},
        {"media", "music_note"},
    };
    auto it = kMap.find(key);
    return (it != kMap.end()) ? it->second : "widgets";
}

IslandWindow::IslandWindow() {
    rebuildDockButtons();
    panels_.onRequestCollapse = [this]() { collapse(); };
    panels_.onRequestBackToDashboard = [this]() { backToDashboard(); };
    panels_.getMonitorName = [this]() { return monitorName_.empty() ? std::string("screen") : monitorName_; };
}

void IslandWindow::rebuildDockButtons() {
    const auto& T = Theme::instance();
    static const std::vector<std::string> kKnownPanels = {
        "launcher", "notifications", "mixer", "sysmon", "recorder",
        "timer", "wallpaper", "clipboard", "notes", "settings", "power",
        "calendar", "weather", "media"
    };

    panelOrder_.clear();
    for (const auto& k : T.dockOrder) {
        if (std::find(kKnownPanels.begin(), kKnownPanels.end(), k) != kKnownPanels.end() &&
            std::find(panelOrder_.begin(), panelOrder_.end(), k) == panelOrder_.end()) {
            panelOrder_.push_back(k);
        }
    }
    if (panelOrder_.empty()) {
        panelOrder_ = {
            "launcher", "notifications", "mixer", "sysmon", "recorder",
            "timer", "wallpaper", "clipboard", "notes", "settings", "power"
        };
    }

    validPanels_ = kKnownPanels;
    dockButtons_.clear();
    dockButtons_.reserve(panelOrder_.size());
    for (const auto& key : panelOrder_) {
        StripButtonWidget btn;
        btn.key = key;
        btn.icon = defaultIconForPanel(key);
        dockButtons_.push_back(std::move(btn));
    }
    seenConfigRev_ = T.configRevision;
}

void IslandWindow::init(TextRenderer& tr) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();

    rebuildDockButtons();
    mainClock_.setTimeString(hub.timeString, T.px(20), false);
    workspaces_.syncState(hub.hyprland.activeWorkspaceForMonitor(monitorName_));
    computeLayoutTargets(tr);

    bw_.snap(compactW_);
    bh_.snap(evenCeil(static_cast<float>(T.compactH())));
    rad_.snap(T.compactRadius());
    cw_.snap(compactW_);
    ch_.snap(evenCeil(static_cast<float>(T.compactH())));
    notchY_.snap(0.0);
    notchOpacity_.snap(1.0);
    p_.snap(0.0);
    compactAlpha_.snap(1.0);
    dashAlpha_.snap(0.0);
    homeOpacity_.snap(1.0);
    homeScale_.snap(1.0);
    topRowScale_.snap(1.0);
    osdVolBar_.setValue(hub.audio.muted() ? 0.0 : hub.audio.volume(), true);
}

std::string IslandWindow::mode() const {
    if (!panel_.empty()) return "panel";
    if (expanded_) return "dashboard";
    if (!osd_.empty()) return "osd";
    return "compact";
}

bool IslandWindow::isNotchHidden() const {
    if (manualHidden_) return true;
    const auto& T = Theme::instance();
    if (!T.hideInGames) return false;
    if (mode() != "compact") return false;
    return ServiceHub::instance().hyprland.isGameActiveOnMonitor(monitorName_);
}

void IslandWindow::triggerImpulse(float dx, float stretchW, float stretchH) {
    if (Theme::instance().reducedMotion) return;
    volStretchW_ = stretchW;
    volStretchH_ = stretchH;
    volNudgeX_.setTarget(dx);
    overshootResetMs_ = 140.0;
}

void IslandWindow::triggerVolOvershoot(int dir) {
    const auto& T = Theme::instance();
    triggerImpulse(static_cast<float>(dir) * T.pxf(8), T.pxf(22), -T.pxf(3));
}

void IslandWindow::openTrayMenu(size_t itemIdx, float anchorScreenX, float anchorScreenY) {
    auto& hub = ServiceHub::instance();
    auto entries = hub.tray.fetchMenu(itemIdx);
    if (entries.empty()) {
        hub.tray.contextMenu(itemIdx, static_cast<int>(anchorScreenX), static_cast<int>(anchorScreenY));
        return;
    }
    trayMenuOpen_ = true;
    trayMenuItemIdx_ = itemIdx;
    trayMenuEntries_ = std::move(entries);
    trayMenuAnchorX_ = anchorScreenX;
    trayMenuAnchorY_ = anchorScreenY;
    trayMenuHoveredIdx_ = -1;
    trayMenuScrollPx_ = 0.0f;
    collapseTimerMs_ = 0.0;
}

void IslandWindow::closeTrayMenu() {
    trayMenuOpen_ = false;
    trayMenuEntries_.clear();
    trayMenuRowHits_.clear();
    trayMenuRect_ = Rect{};
    trayMenuHoveredIdx_ = -1;
    trayMenuScrollPx_ = 0.0f;
}

void IslandWindow::openPanel(const std::string& name) {
    if (std::find(validPanels_.begin(), validPanels_.end(), name) == validPanels_.end()) {
        return;
    }
    closeTrayMenu();
    const auto& T = Theme::instance();
    osd_.clear();
    osdTimerMs_ = 0.0;
    collapseTimerMs_ = 0.0;
    unloadTimerMs_ = 0.0;

    if (panel_ == name) {
        collapse();
        return;
    }

    int dir = 0;
    if (!panel_.empty() && panel_ != name) {
        auto itOld = std::find(panelOrder_.begin(), panelOrder_.end(), panel_);
        auto itNew = std::find(panelOrder_.begin(), panelOrder_.end(), name);
        if (itOld != panelOrder_.end() && itNew != panelOrder_.end()) {
            dir = (itNew < itOld) ? -1 : 1;
        }
    }

    if (!loadedPanel_.empty() && loadedPanel_ != name) {
        panels_.onPanelClosed(loadedPanel_);
    }

    panel_ = name;
    loadedPanel_ = name;
    expanded_ = false;
    panels_.onPanelOpened(name);

    panelAppearOpacity_.restart(0.0, 1.0, T.fadeInMs, EasingType::OutCubic, 25.0);
    panelAppearScale_.restartFrom(0.95, 1.0);
    if (dir != 0) {
        panelSlideX_.restartFrom(dir * T.pxf(28), 0.0);
    } else {
        panelSlideX_.snap(0.0);
    }
}

void IslandWindow::backToDashboard() {
    osd_.clear();
    osdTimerMs_ = 0.0;
    if (!panel_.empty()) {
        panels_.onPanelClosed(panel_);
        panel_.clear();
    }
    expanded_ = true;
    unloadTimerMs_ = 280.0;
}

void IslandWindow::collapse() {
    closeTrayMenu();
    osd_.clear();
    osdTimerMs_ = 0.0;
    collapseTimerMs_ = 0.0;
    dragExitTimerMs_ = 0.0;
    dragSessionActive_ = false;
    openedForDrag_ = false;
    panels_.setLauncherDragHover(false);
    expanded_ = false;
    if (!panel_.empty()) {
        panels_.onPanelClosed(panel_);
        panel_.clear();
        unloadTimerMs_ = 280.0;
    }
}

void IslandWindow::onDragEnter() {
    dragExitTimerMs_ = 0.0;
    if (!dragSessionActive_) {
        dragSessionActive_ = true;
        openedForDrag_ = (panel_ != "launcher");
    }
    if (panel_ != "launcher") {
        openPanel("launcher");
    }
    panels_.setLauncherDragHover(true);
}

void IslandWindow::onDragMotion() {
    dragExitTimerMs_ = 0.0;
    if (dragSessionActive_) {
        panels_.setLauncherDragHover(true);
    }
}

void IslandWindow::onDragLeave() {
    panels_.setLauncherDragHover(false);
    if (dragSessionActive_) {
        dragExitTimerMs_ = 220.0;
    }
}

void IslandWindow::onDragDrop(bool accepted) {
    dragExitTimerMs_ = 0.0;
    panels_.setLauncherDragHover(false);
    bool wasOpenedForDrag = openedForDrag_;
    dragSessionActive_ = false;
    openedForDrag_ = false;
    if (!accepted && wasOpenedForDrag && panel_ == "launcher") {
        collapse();
    }
}

void IslandWindow::toggle() {
    osd_.clear();
    osdTimerMs_ = 0.0;
    std::string m = mode();
    if (m == "dashboard" || m == "panel") {
        collapse();
    } else {
        panel_.clear();
        expanded_ = true;
    }
}

void IslandWindow::cyclePanel(int delta) {
    if (panelOrder_.empty()) return;
    int cur = -1;
    for (size_t i = 0; i < panelOrder_.size(); ++i) {
        if (panelOrder_[i] == panel_) {
            cur = static_cast<int>(i);
            break;
        }
    }
    int n = static_cast<int>(panelOrder_.size());
    int next = (cur < 0) ? (delta > 0 ? 0 : n - 1) : ((cur + delta + n) % n);
    openPanel(panelOrder_[static_cast<size_t>(next)]);
}

void IslandWindow::toggleNotchHidden() {
    manualHidden_ = !manualHidden_;
    if (manualHidden_) collapse();
}

void IslandWindow::computeLayoutTargets(TextRenderer& tr) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();

    auto activeLa = hub.live.activeItems(buildLiveInputs());

    leftWingKind_.clear();
    rightWingKind_.clear();
    leftWingPart_ = "compact";
    rightWingPart_ = "compact";
    rightWingOverflow_ = 0;

    if (activeLa.size() == 1) {
        leftWingKind_ = activeLa[0];
        rightWingKind_ = activeLa[0];
        leftWingPart_ = "left";
        rightWingPart_ = "right";
    } else if (activeLa.size() >= 2) {
        leftWingKind_ = activeLa[0];
        leftWingPart_ = "compact";
        rightWingPart_ = "compact";
        bool foundPinned = false;
        for (size_t i = 1; i < activeLa.size(); ++i) {
            if (!pinnedSecondaryKind_.empty() && activeLa[i] == pinnedSecondaryKind_) {
                rightWingKind_ = pinnedSecondaryKind_;
                foundPinned = true;
                break;
            }
        }
        if (!foundPinned) {
            pinnedSecondaryKind_.clear();
            rightWingKind_ = activeLa[1];
        }
        rightWingOverflow_ = static_cast<int>(activeLa.size()) - 2;
    } else {
        pinnedSecondaryKind_.clear();
    }

    leftWingCompactW_ = measureLiveSlot(tr, leftWingKind_, leftWingPart_, 0);
    rightWingCompactW_ = measureLiveSlot(tr, rightWingKind_, rightWingPart_, rightWingOverflow_);

    wsCompactW_ = workspaces_.implicitWidth();
    wsDashW_ = wsCompactW_;
    divCompactW_ = 0.0f;
    divDashW_ = T.pxf(14);

    float cw = 0.0f, ch = 0.0f;
    mainClock_.measure(tr, T.px(17), FontWeight::Bold, cw, ch);
    clockTextW_ = cw;
    float compactScale = static_cast<float>(T.px(14)) / static_cast<float>(std::max(1, T.px(17)));

    TextStyle dateSt{T.fontFamily, T.px(10), FontWeight::Bold, false, T.px(1)};
    int dw = 0, dh = 0;
    tr.measureText(hub.dateString, dateSt, dw, dh);
    dateTextW_ = static_cast<float>(dw);

    clkCompactW_ = std::round(clockTextW_ * compactScale);
    clkDashW_ = clockTextW_ + T.pxf(7) + dateTextW_ + T.pxf(12);

    bool hasMedia = hub.media.hasPlayer() && !hub.media.trackTitle().empty();
    if (hasMedia) {
        TextStyle mSt{T.fontFamily, T.px(12), FontWeight::Medium, false, 0, T.px(120)};
        int mw = 0, mh = 0;
        tr.measureText(hub.media.trackTitle(), mSt, mw, mh);
        medPillW_ = evenCeil(std::min(T.pxf(120), static_cast<float>(mw)) + T.pxf(64));
        medCompactW_ = hub.media.playing() ? evenCeil(T.pxf(20)) : 0.0f;
        medDashW_ = medPillW_;
    } else {
        medPillW_ = 0.0f;
        medCompactW_ = 0.0f;
        medDashW_ = 0.0f;
    }

    bool showWth = hub.weather.ready() && (T.compactWidget == "weather");
    if (showWth) {
        char tbuf[16];
        std::snprintf(tbuf, sizeof(tbuf), "%d°", hub.weather.temp());
        TextStyle wSt{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
        int ww = 0, wh = 0;
        tr.measureText(tbuf, wSt, ww, wh);
        wthRowW_ = T.pxf(17) + T.pxf(4) + static_cast<float>(ww);
        wthCompactW_ = wthRowW_;
        wthDashW_ = wthRowW_ + T.pxf(8);
    } else {
        wthRowW_ = 0.0f;
        wthCompactW_ = 0.0f;
        wthDashW_ = 0.0f;
    }

    bool showNotifBadge = (hub.notifs.unread() > 0 || hub.notifs.dnd());
    notifCompactW_ = 0.0f; // badge is dashboard-only
    notifDashW_ = showNotifBadge ? T.pxf(26) : 0.0f;

    TextStyle kbSt{T.fontFamily, T.px(11), FontWeight::DemiBold};
    int kw = 0, kh = 0;
    tr.measureText(hub.hyprland.kbShortCode(), kbSt, kw, kh);
    kbTxtW_ = static_cast<float>(kw);
    kbCompactW_ = kbTxtW_ + T.pxf(4);
    kbDashW_ = kbTxtW_ + T.pxf(16);

    size_t trayCount = hub.tray.count();
    if (trayCount > 0) {
        // 12px gap + 1px StripDivider + 12px gap + N*26px buttons + (N-1)*6px spacing (Island.qml:1708-1729)
        trayDashW_ = T.pxf(25) + static_cast<float>(trayCount) * T.pxf(26) +
                     static_cast<float>(trayCount - 1) * T.pxf(6);
    } else {
        trayDashW_ = 0.0f;
    }

    float padX = T.pxf(12);
    float gap = T.pxf(10);
    float leftZoneW = (leftWingCompactW_ > 0 ? leftWingCompactW_ + T.pxf(8) : 0.0f) + wsCompactW_;
    float rightZoneW = (wthCompactW_ > 0 ? wthCompactW_ + T.pxf(7) : 0.0f) +
                       (notifCompactW_ > 0 ? notifCompactW_ + T.pxf(6) : 0.0f) +
                       kbCompactW_ +
                       (rightWingCompactW_ > 0 ? T.pxf(8) + rightWingCompactW_ : 0.0f);
    compactW_ = evenCeil(padX * 2.0f + leftZoneW + gap + clkCompactW_ + gap + rightZoneW);

    std::string cleanLay = hub.hyprland.kbLayoutName();
    auto paren = cleanLay.find('(');
    if (paren != std::string::npos) cleanLay = cleanLay.substr(0, paren);
    while (!cleanLay.empty() && cleanLay.back() == ' ') cleanLay.pop_back();
    TextStyle codeSt{T.fontFamily, T.px(13), FontWeight::Bold};
    TextStyle laySt{T.fontFamily, T.px(12), FontWeight::Medium};
    int cw2 = 0, ch2 = 0, lw = 0, lh = 0;
    tr.measureText(hub.hyprland.kbShortCode(), codeSt, cw2, ch2);
    tr.measureText(cleanLay, laySt, lw, lh);
    layoutOsdW_ = evenCeil(std::max(T.pxf(T.instantOsdWBase),
                                    T.pxf(23) + static_cast<float>(cw2) + T.pxf(8) + static_cast<float>(lw) + T.pxf(32)));

    float topDashRowW = wsDashW_ + divDashW_ + clkDashW_ +
                        (wthDashW_ > 0 ? T.pxf(10) + wthDashW_ : 0.0f) +
                        (medDashW_ > 0 ? T.pxf(10) + medDashW_ : 0.0f) +
                        (notifDashW_ > 0 ? T.pxf(8) + notifDashW_ : 0.0f) +
                        T.pxf(10) + kbDashW_ + trayDashW_;
    float dockInnerW = static_cast<float>(dockButtons_.size()) * T.pxf(34) +
                       std::max<size_t>(0, dockButtons_.size() - 1) * T.pxf(3);
    float dockCapsuleW = dockInnerW + T.pxf(14);
    dashW_ = evenCeil(std::max(topDashRowW, dockCapsuleW) + T.pxf(36));

    if (!loadedPanel_.empty()) {
        float pw = 0.0f, ph = 0.0f;
        panels_.getPanelDimensions(loadedPanel_, pw, ph);
        activePanelInnerW_ = evenCeil(pw);
        activePanelInnerH_ = evenCeil(ph);
        activePanelW_ = evenCeil(activePanelInnerW_ + T.pad() * 2.0f);
        activePanelH_ = evenCeil(activePanelInnerH_ + T.pad() * 2.0f);
    }
}

void IslandWindow::getInputRegion(int screenW, int /*screenH*/, int& outX, int& outY, int& outW, int& outH) const {
    if (isNotchHidden()) {
        outX = outY = outW = outH = 0;
        return;
    }
    const auto& T = Theme::instance();
    float bw = bw_.valuef();
    float bh = bh_.valuef();
    float totalW = bw + 2.0f * T.notchFillet();
    float x = (static_cast<float>(screenW) - totalW) * 0.5f + volNudgeX_.valuef();
    int minX = static_cast<int>(std::floor(x)) - 2;
    int minY = 0;
    int maxX = static_cast<int>(std::ceil(x + totalW)) + 2;
    int maxY = static_cast<int>(std::ceil(bh)) + 4;
    if (trayMenuOpen_ && trayMenuRect_.w > 1.0f && trayMenuRect_.h > 1.0f) {
        minX = std::min(minX, static_cast<int>(std::floor(trayMenuRect_.x)) - 2);
        minY = std::min(minY, static_cast<int>(std::floor(trayMenuRect_.y)) - 2);
        maxX = std::max(maxX, static_cast<int>(std::ceil(trayMenuRect_.x + trayMenuRect_.w)) + 2);
        maxY = std::max(maxY, static_cast<int>(std::ceil(trayMenuRect_.y + trayMenuRect_.h)) + 2);
    }
    outX = std::max(0, minX);
    outY = std::max(0, minY);
    outW = std::max(0, maxX - outX);
    outH = std::max(0, maxY - outY);
}

bool IslandWindow::update(TextRenderer& tr, double dtMs) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    bool anim = false;

    if (T.configRevision != seenConfigRev_) {
        rebuildDockButtons();
        anim = true;
    }

    if (osd_ == "call" && (!hub.calls.active() || hub.calls.ilaDismissed())) {
        osd_.clear();
        osdTimerMs_ = 0.0;
    }
    if (osd_ == "call" && hub.calls.ringing()) {
        osdTimerMs_ = 0.0;
    }

    if (osdTimerMs_ > 0.0) {
        if (!notchHovered_) {
            osdTimerMs_ -= dtMs;
            if (osdTimerMs_ <= 0.0) {
                osdTimerMs_ = 0.0;
                osd_.clear();
            }
        }
        anim = true;
    }
    if (collapseTimerMs_ > 0.0) {
        collapseTimerMs_ -= dtMs;
        if (collapseTimerMs_ <= 0.0) {
            collapseTimerMs_ = 0.0;
            if (mode() == "dashboard" && T.autoCollapse && !notchHovered_ && !trayMenuOpen_) {
                collapse();
            }
        }
        anim = true;
    }
    if (unloadTimerMs_ > 0.0) {
        unloadTimerMs_ -= dtMs;
        if (unloadTimerMs_ <= 0.0) {
            unloadTimerMs_ = 0.0;
            if (panel_.empty()) loadedPanel_.clear();
        }
        anim = true;
    }
    if (overshootResetMs_ > 0.0) {
        overshootResetMs_ -= dtMs;
        if (overshootResetMs_ <= 0.0) {
            overshootResetMs_ = 0.0;
            volStretchW_ = 0.0;
            volStretchH_ = 0.0;
            volNudgeX_.setTarget(0.0);
        }
        anim = true;
    }
    if (dragExitTimerMs_ > 0.0) {
        dragExitTimerMs_ -= dtMs;
        if (dragExitTimerMs_ <= 0.0) {
            dragExitTimerMs_ = 0.0;
            bool shouldCollapse = openedForDrag_;
            dragSessionActive_ = false;
            openedForDrag_ = false;
            panels_.setLauncherDragHover(false);
            if (shouldCollapse && panel_ == "launcher") {
                collapse();
            }
        }
        anim = true;
    }

    mainClock_.setTimeString(hub.timeString, T.px(20), true);
    workspaces_.syncState(hub.hyprland.activeWorkspaceForMonitor(monitorName_));
    computeLayoutTargets(tr);

    std::string m = mode();
    bool hidden = isNotchHidden();
    bool compactHovered = notchHovered_ && (m == "compact");

    double stretchW = (m == "compact" || m == "osd") ? volStretchW_ : 0.0;
    double stretchH = (m == "compact" || m == "osd") ? volStretchH_ : 0.0;

    double evenCompactH = evenCeil(static_cast<float>(T.compactH()));
    double evenHoverGrowW = evenCeil(static_cast<float>(T.hoverGrowW()));
    double evenHoverGrowH = evenCeil(static_cast<float>(T.hoverGrowH()));

    double targetBw = compactW_ + (compactHovered ? evenHoverGrowW : 0.0);
    double targetBh = evenCompactH + (compactHovered ? evenHoverGrowH : 0.0);
    double targetRad = T.compactRadius() + (compactHovered ? T.px(2) : 0);

    if (m == "panel") {
        targetBw = activePanelW_;
        targetBh = activePanelH_;
        targetRad = T.expandedRadius();
    } else if (m == "dashboard") {
        targetBw = dashW_;
        targetBh = evenCeil(static_cast<float>(T.stripH()));
        targetRad = T.expandedRadius();
    } else if (m == "osd") {
        if (lastOsd_ == "call") {
            targetBw = evenCeil(T.pxf(360));
            targetBh = evenCeil(T.pxf(66));
            targetRad = T.px(26);
        } else if (lastOsd_ == "notif") {
            targetBw = evenCeil(static_cast<float>(T.notifW()));
            targetBh = evenCeil(static_cast<float>(T.notifH()));
            targetRad = T.compactRadius() + T.px(4);
        } else if (lastOsd_ == "track") {
            targetBw = evenCeil(T.pxf(T.trackOsdWBase));
            targetBh = evenCeil(T.pxf(T.trackOsdHBase));
            targetRad = T.px(24);
        } else if (lastOsd_ == "rec_saved") {
            targetBw = evenCeil(T.pxf(T.recSavedWBase));
            targetBh = evenCeil(T.pxf(T.recSavedHBase));
            targetRad = T.px(24);
        } else if (lastOsd_ == "timer_done") {
            targetBw = evenCeil(T.pxf(T.timerDoneOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "screenshot") {
            targetBw = evenCeil(T.pxf(T.screenshotOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "clipboard") {
            if (T.liveClipboardPreview && hub.clipboard.lastKind() == "url") targetBw = evenCeil(T.pxf(258));
            else if (T.liveClipboardPreview && !hub.clipboard.lastPreview().empty()) targetBw = evenCeil(T.pxf(244));
            else targetBw = evenCeil(T.pxf(T.instantOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "device") {
            bool hasOpen = hub.lastDevice.connected && !hub.lastDevice.openIcon.empty();
            targetBw = evenCeil(T.pxf(hasOpen ? T.deviceOsdOpenWBase : T.deviceOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "cpu_profile") {
            targetBw = evenCeil(T.pxf(T.cpuProfileOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "layout") {
            targetBw = layoutOsdW_;
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "dnd" || lastOsd_ == "mic" || lastOsd_ == "caps" ||
                   lastOsd_ == "mode" || lastOsd_ == "submap" || lastOsd_ == "rec_countdown" ||
                   lastOsd_ == "rec_start") {
            targetBw = evenCeil(T.pxf(T.instantOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else if (lastOsd_ == "sink") {
            targetBw = evenCeil(T.pxf(T.sinkOsdWBase));
            targetBh = evenCompactH;
            targetRad = T.compactRadius();
        } else {
            targetBw = evenCeil(static_cast<float>(T.osdW()));
            targetBh = evenCeil(static_cast<float>(T.osdH()));
            targetRad = T.compactRadius() + T.px(4);
        }
    }

    bw_.setTarget(targetBw + stretchW);
    bh_.setTarget(targetBh + stretchH);
    rad_.setTarget(targetRad);
    cw_.setTarget(compactW_ + (compactHovered ? evenHoverGrowW : 0.0));
    ch_.setTarget(evenCompactH + (compactHovered ? evenHoverGrowH : 0.0));
    notchY_.setTarget(hidden ? -(targetBh + T.notchFillet() + T.px(10)) : 0.0);
    notchOpacity_.animateTo(hidden ? 0.0 : 1.0, T.fadeInMs);

    bool homeShown = (m == "compact" || m == "dashboard");
    p_.setTarget(m == "dashboard" ? 1.0 : 0.0);
    dashAlpha_.animateTo(m == "dashboard" ? 1.0 : 0.0, m == "dashboard" ? T.fadeInMs : T.fadeOutMs);
    compactAlpha_.animateTo(m == "compact" ? 1.0 : 0.0, m == "compact" ? T.fadeInMs : T.fadeOutMs);
    homeOpacity_.animateTo(homeShown ? 1.0 : 0.0, homeShown ? T.fadeInMs : T.fadeOutMs);
    homeScale_.setTarget(homeShown ? 1.0 : 0.92);
    topRowScale_.setTarget(1.0);

    osdMorph_.setShown(m == "osd");
    panelMorph_.setShown(m == "panel");

    Color tgtGlowCol;
    float tgtGlowOp = 0.0f;
    bool breathing = false;
    computeAmbientGlow(tgtGlowCol, tgtGlowOp, breathing);
    if (breathing && !T.reducedMotion) {
        glowPulsePhaseMs_ = std::fmod(glowPulsePhaseMs_ + dtMs, 1800.0);
        float s = 0.5f - 0.5f * std::cos(static_cast<float>(glowPulsePhaseMs_ / 1800.0 * 6.2831853));
        tgtGlowOp = 0.22f + 0.40f * s;
        anim = true;
    }
    glowR_.animateTo(tgtGlowCol.r, 240.0);
    glowG_.animateTo(tgtGlowCol.g, 240.0);
    glowB_.animateTo(tgtGlowCol.b, 240.0);
    glowOpacity_.animateTo(tgtGlowOp, 240.0);

    bool trackHov = (m == "osd" && lastOsd_ == "track" && notchHovered_);
    trackHoverAlpha_.animateTo(trackHov ? 1.0 : 0.0, T.hoverFadeMs);

    if (m == "osd" && lastOsd_ == "rec_countdown") {
        int tot = std::max(1, hub.recorder.countdownTotal());
        int left = hub.recorder.countdownLeft();
        double ringTarget = std::clamp(static_cast<double>(left) / static_cast<double>(tot), 0.0, 1.0);
        if (left != lastRecCountdownLeft_) {
            lastRecCountdownLeft_ = left;
            osdIconPop_.restartFrom(1.45, 1.0);
            recCountdownRing_.setTarget(ringTarget);
        }
    }

    bool needOsdAnim = (m == "osd" && (lastOsd_ == "timer_done" || lastOsd_ == "rec_start" ||
                        (lastOsd_ == "call" && hub.calls.ringing()) ||
                        (lastOsd_ == "track" && hub.media.playing()))) ||
                       (m == "compact" && (
                           (hub.calls.active() && hub.calls.ringing()) ||
                           hub.recorder.recording() ||
                           (hub.timers.running() && hub.timers.paused()) ||
                           (hub.live.ipcTask().has_value() && !hub.live.ipcTask()->done && hub.live.ipcTask()->progress < 0.0)
                       ));
    if (needOsdAnim && !T.reducedMotion) {
        osdAnimPhaseMs_ = std::fmod(osdAnimPhaseMs_ + dtMs, 60000.0);
        anim = true;
    }

    clkPillScale_.setTarget(clkPressed_ ? 0.93 : (clkHovered_ ? 1.04 : 1.0));
    wthPillScale_.setTarget(wthPressed_ ? 0.93 : (wthHovered_ ? 1.04 : 1.0));
    medPillScale_.setTarget(medPressed_ ? 0.93 : (medHovered_ ? 1.04 : 1.0));
    notifPillScale_.setTarget(notifPressed_ ? 0.93 : (notifHovered_ ? 1.05 : 1.0));
    kbPillScale_.setTarget(kbPressed_ ? 0.93 : (kbHovered_ ? 1.05 : 1.0));

    clkHoverAlpha_.animateTo(clkHovered_ ? 1.0 : 0.0, T.hoverFadeMs);
    wthHoverAlpha_.animateTo(wthHovered_ ? 1.0 : 0.0, T.hoverFadeMs);
    medHoverAlpha_.animateTo(medHovered_ ? 1.0 : 0.0, T.hoverFadeMs);
    notifHoverAlpha_.animateTo(notifHovered_ ? 1.0 : 0.0, T.hoverFadeMs);
    kbHoverAlpha_.animateTo(kbHovered_ ? 1.0 : 0.0, T.hoverFadeMs);

    for (auto& b : dockButtons_) {
        b.active = (panel_ == b.key);
        b.badge = (b.key == "notifications") && (hub.notifs.unread() > 0) && !hub.notifs.dnd();
        if (b.key == "notifications") {
            b.icon = hub.notifs.dnd() ? "notifications_off" : "notifications";
            b.tint = hub.notifs.dnd() ? Theme::purple : Theme::text;
        } else if (b.key == "mixer") {
            b.icon = hub.audio.audioIcon();
            b.tint = hub.audio.muted() ? Theme::red : Theme::text;
        }
        b.syncTargets();
        anim |= b.update(dtMs);
    }

    // Sync system tray button scale springs
    size_t trayCount = hub.tray.count();
    if (trayBtnScales_.size() != trayCount) {
        trayBtnScales_.assign(trayCount, SpringValue{1.0, 0.0005});
        if (trayHoveredIdx_ >= static_cast<int>(trayCount)) trayHoveredIdx_ = -1;
        if (trayPressedIdx_ >= static_cast<int>(trayCount)) trayPressedIdx_ = -1;
        if (trayMenuOpen_ && trayMenuItemIdx_ >= trayCount) closeTrayMenu();
    }
    for (size_t i = 0; i < trayCount; ++i) {
        int idx = static_cast<int>(i);
        trayBtnScales_[i].setTarget(trayPressedIdx_ == idx ? 0.86 : (trayHoveredIdx_ == idx ? 1.10 : 1.0));
        anim |= trayBtnScales_[i].update(dtMs);
    }

    leftWingScale_.setTarget(leftWingPressed_ ? 0.90 : (leftWingHovered_ ? 1.07 : 1.0));
    rightWingScale_.setTarget(rightWingPressed_ ? 0.90 : (rightWingHovered_ ? 1.07 : 1.0));
    leftWingHoverAlpha_.animateTo(leftWingHovered_ ? 1.0 : 0.0, T.hoverFadeMs);
    rightWingHoverAlpha_.animateTo(rightWingHovered_ ? 1.0 : 0.0, T.hoverFadeMs);
    mediaArtScale_.setTarget(hub.media.playing() ? 1.0 : 0.84);
    mediaArtOpacity_.animateTo(hub.media.playing() ? 1.0 : 0.65, T.fadeInMs);

    bool waveVisible = !hidden && (
        (m == "compact" && rightWingKind_ == "media" && rightWingPart_ == "right") ||
        (m == "dashboard" && hub.media.hasPlayer() && !hub.media.trackTitle().empty()) ||
        (m == "osd" && lastOsd_ == "track") ||
        (m == "panel" && loadedPanel_ == "media")
    );
    ServiceHub::instance().spectrum.setConsumerWanted(this, waveVisible, hub.media.playing());
    if (ServiceHub::instance().spectrum.updateSmoothing(dtMs)) {
        anim = true;
    }

    bool callWaveVisible = !hidden && (m == "compact") &&
                           hub.calls.inCall() &&
                           (rightWingKind_ == "call" && rightWingPart_ == "right");
    ServiceHub::instance().audio.setCallMonitorWanted(
        this,
        callWaveVisible,
        !hub.calls.deafened(),
        !hub.calls.muted() && !hub.audio.micMuted(),
        hub.calls.app());
    if (ServiceHub::instance().audio.updateCallWaveSmoothing(dtMs)) {
        anim = true;
    }

    if (m == "compact" && hub.media.hasPlayer() && hub.media.playing() &&
        !hub.spectrum.available() && (leftWingKind_ == "media" || rightWingKind_ == "media")) {
        liveWavePhaseMs_ = std::fmod(liveWavePhaseMs_ + dtMs, 2400.0);
        anim = true;
    }
    if (m == "dashboard" && hub.media.hasPlayer() && hub.media.playing() && !hub.spectrum.available()) {
        dashWavePhaseMs_ = std::fmod(dashWavePhaseMs_ + dtMs, 2400.0);
        anim = true;
    }

    osdVolBar_.setValue(hub.audio.muted() ? 0.0 : hub.audio.volume(), false);

    anim |= bw_.update(dtMs);
    anim |= bh_.update(dtMs);
    anim |= rad_.update(dtMs);
    anim |= cw_.update(dtMs);
    anim |= ch_.update(dtMs);
    anim |= notchY_.update(dtMs);
    anim |= notchOpacity_.update(dtMs);
    anim |= volNudgeX_.update(dtMs);
    anim |= glowR_.update(dtMs);
    anim |= glowG_.update(dtMs);
    anim |= glowB_.update(dtMs);
    anim |= glowOpacity_.update(dtMs);
    anim |= p_.update(dtMs);
    anim |= dashAlpha_.update(dtMs);
    anim |= compactAlpha_.update(dtMs);
    anim |= homeOpacity_.update(dtMs);
    anim |= homeScale_.update(dtMs);
    anim |= topRowScale_.update(dtMs);
    anim |= mainClock_.update(dtMs);
    anim |= workspaces_.update(dtMs);
    anim |= clkPillScale_.update(dtMs);
    anim |= wthPillScale_.update(dtMs);
    anim |= medPillScale_.update(dtMs);
    anim |= notifPillScale_.update(dtMs);
    anim |= kbPillScale_.update(dtMs);
    anim |= clkHoverAlpha_.update(dtMs);
    anim |= wthHoverAlpha_.update(dtMs);
    anim |= medHoverAlpha_.update(dtMs);
    anim |= notifHoverAlpha_.update(dtMs);
    anim |= kbHoverAlpha_.update(dtMs);
    anim |= osdMorph_.update(dtMs);
    anim |= osdVolBar_.update(dtMs);
    anim |= dndIconPop_.update(dtMs);
    anim |= micIconPop_.update(dtMs);
    anim |= osdIconPop_.update(dtMs);
    anim |= recCountdownRing_.update(dtMs);
    anim |= trackOutX_.update(dtMs);
    anim |= trackOutOp_.update(dtMs);
    anim |= trackInX_.update(dtMs);
    anim |= trackInOp_.update(dtMs);
    anim |= trackArtScale_.update(dtMs);
    anim |= trackHoverAlpha_.update(dtMs);
    anim |= leftWingScale_.update(dtMs);
    anim |= rightWingScale_.update(dtMs);
    anim |= leftWingHoverAlpha_.update(dtMs);
    anim |= rightWingHoverAlpha_.update(dtMs);
    anim |= mediaArtScale_.update(dtMs);
    anim |= mediaArtOpacity_.update(dtMs);
    anim |= panelMorph_.update(dtMs);
    anim |= panelAppearOpacity_.update(dtMs);
    anim |= panelAppearScale_.update(dtMs);
    anim |= panelSlideX_.update(dtMs);

    if (!loadedPanel_.empty()) {
        anim |= panels_.update(loadedPanel_, dtMs);
    }

    return anim;
}

bool IslandWindow::isAnyGeomAnimating() const {
    if (bw_.isRunning() || bh_.isRunning() || cw_.isRunning() || ch_.isRunning() ||
        notchY_.isRunning() || volNudgeX_.isRunning() || p_.isRunning() ||
        homeScale_.isRunning() || topRowScale_.isRunning() ||
        panelMorph_.isGeomAnimating() || panelAppearScale_.isRunning() || panelSlideX_.isRunning() ||
        osdMorph_.isGeomAnimating() || trackInX_.isRunning() || trackOutX_.isRunning() ||
        dndIconPop_.isRunning() || micIconPop_.isRunning() || osdIconPop_.isRunning() ||
        trackArtScale_.isRunning() || leftWingScale_.isRunning() || rightWingScale_.isRunning() ||
        mediaArtScale_.isRunning() || clkPillScale_.isRunning() || wthPillScale_.isRunning() ||
        medPillScale_.isRunning() || notifPillScale_.isRunning() || kbPillScale_.isRunning() ||
        mainClock_.isAnimating()) {
        return true;
    }
    for (const auto& b : dockButtons_) {
        if (b.isGeomAnimating()) return true;
    }
    for (const auto& ts : trayBtnScales_) {
        if (ts.isRunning()) return true;
    }
    if (!loadedPanel_.empty() && panels_.isGeometryAnimating(loadedPanel_)) {
        return true;
    }
    return false;
}

void IslandWindow::render(GlRenderer& gl, TextRenderer& tr, IconCache& icons, int screenW, int screenH) {
    lastScreenW_ = screenW;
    lastScreenH_ = screenH;

    float op = notchOpacity_.valuef();
    if (op <= 0.002f) return;

    // Disable 1:1 integer pixel snapping while any geometric spring/tween is in flight
    // so glyphs and icons glide subpixel-smoothly in lockstep with their containers.
    gl.setPixelSnap(!isAnyGeomAnimating());

    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    if (hub.media.hasPlayer() && !hub.media.artUrl().empty()) {
        cachedTrackAccent_ = icons.getAccentColor(hub.media.artUrl());
    } else {
        cachedTrackAccent_ = Theme::green;
    }

    float bw = bw_.valuef();
    float bh = bh_.valuef();
    float rad = rad_.valuef();
    float fillet = static_cast<float>(T.notchFillet());
    float totalW = bw + 2.0f * fillet;

    float notchX = (static_cast<float>(screenW) - totalW) * 0.5f + volNudgeX_.valuef();
    float notchY = notchY_.valuef();

    gl.pushTransform(notchX, notchY, 1.0f, 1.0f, 0.0f, 0.0f, op);

    Color glowCol(glowR_.valuef(), glowG_.valuef(), glowB_.valuef(), 1.0f);
    gl.drawNotchShape(0.0f, 0.0f, bw, bh, rad, fillet, Theme::bg,
                      glowCol, glowOpacity_.valuef(), T.ambientGlowFull);

    gl.pushTransform(fillet, 0.0f);
    gl.pushClip(0.0f, 0.0f, bw, bh, rad);

    if (homeOpacity_.valuef() > 0.005f) {
        float hs = homeScale_.valuef();
        gl.pushTransform(0.0f, 0.0f, hs, hs, bw * 0.5f, 0.0f, homeOpacity_.valuef());
        renderHomeView(gl, tr, icons, bw, bh);
        gl.popTransform();
    }

    if (osdMorph_.isVisible()) {
        renderOsdView(gl, tr, icons, bw, bh);
    }

    if (panelMorph_.isVisible() && !loadedPanel_.empty()) {
        renderPanelView(gl, tr, icons, bw, bh);
    }

    gl.popClip();
    gl.popTransform();
    gl.popTransform();

    if (trayMenuOpen_) {
        renderTrayMenu(gl, tr, screenW, screenH);
    }
}

void IslandWindow::renderTrayMenu(GlRenderer& gl, TextRenderer& tr, int screenW, int screenH) {
    const auto& T = Theme::instance();
    trayMenuRowHits_.clear();
    if (!trayMenuOpen_ || trayMenuEntries_.empty()) {
        trayMenuRect_ = Rect{};
        return;
    }

    TextStyle lblSt{T.fontFamily, T.px(12), FontWeight::Medium};
    float pad = T.pxf(6);
    float rowH = T.pxf(28);
    float sepH = T.pxf(9);
    float minW = T.pxf(160);
    float maxW = T.pxf(280);
    float maxTextW = 0.0f;
    float totalH = pad * 2.0f;
    bool anyToggle = false;
    for (const auto& e : trayMenuEntries_) {
        if (e.isSeparator) {
            totalH += sepH;
        } else {
            totalH += rowH;
            if (!e.toggleType.empty()) anyToggle = true;
            int tw = 0, th = 0;
            tr.measureText(e.label, lblSt, tw, th);
            maxTextW = std::max(maxTextW, static_cast<float>(tw));
        }
    }

    float leftPad = anyToggle ? T.pxf(28) : T.pxf(12);
    float menuW = std::clamp(evenCeil(leftPad + maxTextW + T.pxf(20) + pad * 2.0f), minW, maxW);
    float maxH = std::max(T.pxf(80), std::min(T.pxf(380), static_cast<float>(screenH) - trayMenuAnchorY_ - T.pxf(12)));
    float menuH = std::min(totalH, maxH);
    float maxScroll = std::max(0.0f, totalH - menuH);
    trayMenuScrollPx_ = std::clamp(trayMenuScrollPx_, 0.0f, maxScroll);

    float mx = std::clamp(trayMenuAnchorX_ - menuW * 0.5f, T.pxf(8), static_cast<float>(screenW) - menuW - T.pxf(8));
    float my = trayMenuAnchorY_;
    trayMenuRect_ = Rect{mx, my, menuW, menuH};

    gl.drawRoundedRect(mx, my, menuW, menuH, T.pxf(12),
                       Color::hex(0x101214).withAlpha(0.97f), 1.0f, Color::rgba(1, 1, 1, 0.12f));

    gl.pushClip(mx + pad, my + pad, menuW - pad * 2.0f, menuH - pad * 2.0f, T.pxf(8));
    float y = my + pad - trayMenuScrollPx_;
    float innerW = menuW - pad * 2.0f;
    int textClipW = std::max(T.px(40), static_cast<int>(innerW - leftPad - T.pxf(10)));
    TextStyle drawSt{T.fontFamily, T.px(12), FontWeight::Medium, false, 0, textClipW};

    for (size_t i = 0; i < trayMenuEntries_.size(); ++i) {
        const auto& e = trayMenuEntries_[i];
        int idx = static_cast<int>(i);
        if (e.isSeparator) {
            if (y + sepH >= my && y <= my + menuH) {
                gl.drawRoundedRect(mx + pad + T.pxf(6), y + sepH * 0.5f, innerW - T.pxf(12), 1.0f,
                                   0.0f, Color::rgba(1, 1, 1, 0.08f));
            }
            y += sepH;
            continue;
        }
        if (y + rowH >= my && y <= my + menuH) {
            Rect rr{mx + pad, y, innerW, rowH};
            bool hov = (trayMenuHoveredIdx_ == idx && e.enabled);
            if (hov) {
                gl.drawRoundedRect(rr.x, rr.y, rr.w, rr.h, T.pxf(7), Color::rgba(1, 1, 1, 0.11f));
            }
            if (!e.toggleType.empty() && e.toggleState == 1) {
                const char* ico = (e.toggleType == "radio") ? "radio_button_checked" : "check";
                tr.drawIcon(gl, ico, rr.x + T.pxf(14), y + rowH * 0.5f, T.px(14),
                            e.enabled ? Theme::text : Theme::text3);
            }
            tr.drawTextVCentered(gl, e.label, rr.x + leftPad, y + rowH * 0.5f, drawSt,
                                 e.enabled ? Theme::text : Theme::text3);

            float hitTop = std::max(my + pad, y);
            float hitBot = std::min(my + menuH - pad, y + rowH);
            if (hitBot > hitTop) {
                trayMenuRowHits_.push_back(TrayMenuRowHit{e.id, e.enabled, idx, Rect{rr.x, hitTop, rr.w, hitBot - hitTop}});
            }
        }
        y += rowH;
    }
    gl.popClip();
}

void IslandWindow::renderHomeView(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float bw, float /*bh*/) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    float p = static_cast<float>(std::clamp(p_.value(), 0.0, 1.0));
    float dA = dashAlpha_.valuef();
    float topH = lerpf(ch_.valuef(), evenCeil(T.pxf(T.dashTopHBase)), p);
    float cy = topH * 0.5f;
    float gap = T.pxf(10);

    bool showWth = hub.weather.ready() && (T.compactWidget == "weather");
    bool showNotif = (hub.notifs.unread() > 0 || hub.notifs.dnd());
    bool hasMedia = hub.media.hasPlayer() && !hub.media.trackTitle().empty();

    float cA = compactAlpha_.valuef();
    float lwW = leftWingCompactW_ * (1.0f - p);
    float lwGap = (leftWingCompactW_ > 0.5f) ? (T.pxf(8) * (1.0f - p)) : 0.0f;
    float rwW = rightWingCompactW_ * (1.0f - p);
    float rwGap = (rightWingCompactW_ > 0.5f) ? (T.pxf(8) * (1.0f - p)) : 0.0f;
    float clkW = lerpf(clkCompactW_, clkDashW_, p);
    float wthW = showWth ? lerpf(wthCompactW_, wthDashW_, p) : 0.0f;
    float kbW = lerpf(kbCompactW_, kbDashW_, p);
    float notifW = showNotif ? lerpf(notifCompactW_, notifDashW_, p) : 0.0f;
    float medW = hasMedia ? (medPillW_ * p) : 0.0f;
    float medGap = hasMedia ? (T.pxf(10) * p) : 0.0f;
    float trayW = trayDashW_ * p;
    float wsToClkGap = lerpf(gap, divDashW_, p);

    float exactRowW = lwW + lwGap + wsCompactW_ + wsToClkGap + clkW +
                      (showWth ? (T.pxf(10) + wthW) : 0.0f) +
                      medGap + medW +
                      (showNotif ? (T.pxf(8) * p + notifW) : 0.0f) +
                      T.pxf(10) + kbW + trayW + rwGap + rwW;
    float x = (bw - exactRowW) * 0.5f;

    auto wingTint = [&](const std::string& kind) -> Color {
        if (kind == "call") return (hub.calls.inCall() && hub.calls.muted()) ? Theme::red : Theme::green;
        if (kind == "media") return cachedTrackAccent_;
        if (kind == "recorder" || kind == "muted" ||
            (kind == "mic" && hub.audio.micMuted()) ||
            (kind == "thermal" && hub.sysInfo.thermalCritical())) return Theme::red;
        if (kind == "submap" || kind == "timer" || kind == "mic" || kind == "thermal") return Theme::orange;
        if (kind == "modes") {
            return hub.sysToggles.nightLight() ? Theme::orange
                 : (hub.sysToggles.gameMode() ? Theme::teal : Theme::yellow);
        }
        return Theme::text;
    };

    // 0. Left LA Wing
    if (lwW > 0.5f && cA > 0.01f && !leftWingKind_.empty()) {
        float wh = T.pxf(24);
        leftWingHit_ = Rect{x, cy - wh * 0.5f, lwW, wh};
        float sc = leftWingScale_.valuef();
        float hA = leftWingHoverAlpha_.valuef();
        gl.pushTransform(leftWingHit_.x, leftWingHit_.y, sc, sc, lwW * 0.5f, wh * 0.5f, cA);
        if (hA > 0.01f) {
            gl.drawRoundedRect(0, 0, lwW, wh, wh * 0.5f, wingTint(leftWingKind_).withAlpha(0.16f * hA));
        }
        drawLiveSlot(gl, tr, icons, leftWingKind_, leftWingPart_, 0, 0.0f, wh * 0.5f, lwW);
        gl.popTransform();
    } else {
        leftWingHit_ = Rect{};
    }
    x += lwW + lwGap;

    // 1. Hyprland workspace capsules
    workspaces_.draw(gl, x, cy);
    x += wsCompactW_;

    if (dA > 0.02f) {
        float divX = x + wsToClkGap * 0.5f;
        gl.drawRoundedRect(divX, cy - T.pxf(7), 1.0f, T.pxf(14), 0.5f, Theme::divider.mulAlpha(dA));
    }
    x += wsToClkGap;

    // 2. Clock & Date
    clkPillHit_ = Rect{x - T.pxf(4), cy - T.pxf(14), clkW + T.pxf(8), T.pxf(28)};
    {
        float sc = clkPillScale_.valuef();
        float hA = clkHoverAlpha_.valuef();
        float compactClkScale = static_cast<float>(T.px(14)) / static_cast<float>(std::max(1, T.px(17)));
        float clkScale = lerpf(compactClkScale, 1.0f, p);
        gl.pushTransform(x, cy - T.pxf(14), sc, sc, clkW * 0.5f, T.pxf(14));
        if (hA > 0.01f) {
            gl.drawRoundedRect(-T.pxf(4), 0, clkW + T.pxf(8), T.pxf(28), T.pxf(9),
                               Theme::surface.mulAlpha(hA));
        }
        mainClock_.draw(gl, tr, 0.0f, T.pxf(14), T.px(17), FontWeight::Bold, Theme::text, clkScale);
        if (dA > 0.02f) {
            TextStyle dateSt{T.fontFamily, T.px(10), FontWeight::Bold, false, T.px(1)};
            tr.drawTextVCentered(gl, hub.dateString, clockTextW_ * clkScale + T.pxf(7),
                                 T.pxf(14), dateSt, Theme::text2.mulAlpha(dA));
        }
        gl.popTransform();
    }
    x += clkW;

    // 3. Weather
    if (showWth) {
        x += T.pxf(10);
        wthPillHit_ = Rect{x, cy - T.pxf(12), wthW, T.pxf(24)};
        float sc = wthPillScale_.valuef();
        float hA = wthHoverAlpha_.valuef();
        gl.pushTransform(wthPillHit_.x, wthPillHit_.y, sc, sc, wthW * 0.5f, T.pxf(12));
        if (hA > 0.01f) {
            gl.drawRoundedRect(0, 0, wthW, T.pxf(24), T.pxf(8), Theme::surface.mulAlpha(hA));
        }
        float innerX = (wthW - wthRowW_) * 0.5f;
        tr.drawIcon(gl, hub.weather.icon(), innerX + T.pxf(8.5f), T.pxf(12), T.px(16), hub.weather.iconColor());
        char tbuf[16];
        std::snprintf(tbuf, sizeof(tbuf), "%d°", hub.weather.temp());
        TextStyle wSt{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
        tr.drawTextVCentered(gl, tbuf, innerX + T.pxf(21), T.pxf(12), wSt, Theme::text);
        gl.popTransform();
        x += wthW;
    } else {
        wthPillHit_ = Rect{};
    }

    // 4. Dashboard Media pill
    if (hasMedia) {
        x += medGap;
        if (medW > 2.0f && dA > 0.01f) {
            float mh = evenCeil(T.pxf(28));
            medPillHit_ = Rect{x, cy - mh * 0.5f, medW, mh};
            float sc = medPillScale_.valuef();
            float hA = medHoverAlpha_.valuef();
            gl.pushTransform(medPillHit_.x, medPillHit_.y, sc, sc, medW * 0.5f, mh * 0.5f, dA);
            Color bg = Color::lerp(Color::rgba(1, 1, 1, 0.06f), Theme::cardHover, hA);
            gl.drawRoundedRect(0, 0, medW, mh, T.pxf(10), bg, 1.0f, Color::rgba(1, 1, 1, 0.07f));
            float artS = evenCeil(T.pxf(18));
            float artX = T.pxf(6);
            if (medW > artX + artS + T.pxf(4)) {
                GLuint artTex = icons.getTexture(hub.media.artUrl(), T.px(36));
                if (artTex != 0) {
                    gl.drawTexture(artTex, artX, (mh - artS) * 0.5f, artS, artS, Color(1, 1, 1, 1), T.pxf(4));
                } else {
                    tr.drawIcon(gl, hub.media.playing() ? "graphic_eq" : "music_note",
                                artX + artS * 0.5f, mh * 0.5f, T.px(14), Theme::text2);
                }
            }
            if (medW > T.pxf(66)) {
                TextStyle mSt{T.fontFamily, T.px(12), FontWeight::Medium, false, 0,
                              static_cast<int>(medW - T.pxf(64))};
                tr.drawTextVCentered(gl, hub.media.trackTitle(), artX + artS + T.pxf(7), mh * 0.5f,
                                     mSt, Theme::text);
                float wx = medW - T.pxf(22);
                bool playing = hub.media.playing();
                for (int b = 0; b < 4; ++b) {
                    float lvl = playing ? (hub.spectrum.available()
                                               ? hub.spectrum.level(b)
                                               : (0.5f + 0.5f * std::sin(static_cast<float>(dashWavePhaseMs_ / 340.0) + b * 1.1f)))
                                        : 0.0f;
                    float bh2 = T.pxf(2.5f) + T.pxf(7.5f) * lvl;
                    gl.drawRoundedRect(wx + b * T.pxf(3.5f), mh * 0.5f - bh2 * 0.5f,
                                       T.pxf(2), bh2, T.pxf(1), playing ? cachedTrackAccent_ : Theme::text2);
                }
            }
            gl.popTransform();
        } else {
            medPillHit_ = Rect{};
        }
        x += medW;
    } else {
        medPillHit_ = Rect{};
    }

    // 5. Notification unread / DND indicator
    if (showNotif && notifW > 0.5f) {
        x += T.pxf(8) * p;
        notifPillHit_ = Rect{x, cy - T.pxf(12), notifW, T.pxf(24)};
        float sc = notifPillScale_.valuef();
        float hA = notifHoverAlpha_.valuef();
        gl.pushTransform(notifPillHit_.x, notifPillHit_.y, sc, sc, notifW * 0.5f, T.pxf(12));
        float bgAlpha = std::max(dA, hA);
        if (bgAlpha > 0.01f) {
            gl.drawRoundedRect(0, 0, notifW, T.pxf(24), T.pxf(8),
                               (hub.notifs.dnd() ? Theme::purple : Theme::blue).withAlpha(0.20f * bgAlpha));
        }
        tr.drawIcon(gl, hub.notifs.dnd() ? "notifications_off" : "notifications",
                    notifW * 0.5f, T.pxf(12), T.px(14),
                    (hub.notifs.dnd() ? Theme::purple : Theme::blue).mulAlpha(dA));
        gl.popTransform();
        x += notifW;
    } else {
        notifPillHit_ = Rect{};
    }

    // 6. Keyboard layout
    x += T.pxf(10);
    kbPillHit_ = Rect{x, cy - T.pxf(12), kbW, T.pxf(24)};
    {
        float sc = kbPillScale_.valuef();
        float hA = kbHoverAlpha_.valuef();
        gl.pushTransform(kbPillHit_.x, kbPillHit_.y, sc, sc, kbW * 0.5f, T.pxf(12));
        float bgAlpha = std::max(dA, hA);
        if (bgAlpha > 0.01f) {
            Color bg = Color::lerp(Color::rgba(1, 1, 1, 0.06f), Theme::cardHover, hA);
            gl.drawRoundedRect(0, 0, kbW, T.pxf(24), T.pxf(8), bg.mulAlpha(bgAlpha));
        }
        TextStyle kbSt{T.fontFamily, T.px(11), FontWeight::DemiBold};
        tr.drawTextCentered(gl, hub.hyprland.kbShortCode(), kbW * 0.5f, T.pxf(12), kbSt, Theme::text2);
        gl.popTransform();
    }
    x += kbW;

    // 6.5. System Tray (Dashboard only, 1:1 with Island.qml lines 1696-1795)
    trayBtnHits_.clear();
    if (trayW > 1.0f && dA > 0.01f && hub.tray.count() > 0) {
        gl.pushClip(x, cy - T.pxf(19), trayW, T.pxf(38), 0.0f);
        gl.drawRoundedRect(x + T.pxf(12), cy - T.pxf(7), 1.0f, T.pxf(14), 0.5f, Theme::divider.mulAlpha(dA));
        float btnS = T.pxf(26);
        float btnGap = T.pxf(6);
        float icoS = T.pxf(17);
        float bx = x + T.pxf(25);
        const auto& trayItems = hub.tray.items();
        trayBtnHits_.resize(trayItems.size());
        for (size_t i = 0; i < trayItems.size(); ++i) {
            const auto& item = trayItems[i];
            int idx = static_cast<int>(i);
            Rect hr{bx, cy - btnS * 0.5f, btnS, btnS};
            trayBtnHits_[i] = hr;
            float sc = (i < trayBtnScales_.size()) ? trayBtnScales_[i].valuef() : 1.0f;
            bool hov = (trayHoveredIdx_ == idx);
            gl.pushTransform(hr.x, hr.y, sc, sc, btnS * 0.5f, btnS * 0.5f, dA);
            gl.drawRoundedRect(0, 0, btnS, btnS, T.pxf(7),
                               Color::rgba(1, 1, 1, hov ? 0.12f : 0.05f));

            GLuint tex = 0;
            if (!item.iconName.empty()) {
                tex = icons.getTexture(item.iconName, T.px(34));
            }
            if (tex == 0 && !item.pixmapRgba.empty() && item.pixmapW > 0 && item.pixmapH > 0) {
                std::string key = "tray:" + item.serviceKey + "#" + std::to_string(item.iconRev);
                tex = icons.getOrUploadRgba(key, item.pixmapW, item.pixmapH, item.pixmapRgba.data());
            }
            if (tex != 0) {
                float off = (btnS - icoS) * 0.5f;
                gl.drawTexture(tex, off, off, icoS, icoS, Color(1, 1, 1, 1), T.pxf(3));
            } else {
                tr.drawIcon(gl, "apps", btnS * 0.5f, btnS * 0.5f, T.px(15), Theme::text2);
            }
            gl.popTransform();
            bx += btnS + btnGap;
        }
        gl.popClip();
    }
    x += trayW;

    // 7. Right LA Wing
    if (rwW > 0.5f && cA > 0.01f && !rightWingKind_.empty()) {
        x += rwGap;
        float wh = T.pxf(24);
        rightWingHit_ = Rect{x, cy - wh * 0.5f, rwW, wh};
        float sc = rightWingScale_.valuef();
        float hA = rightWingHoverAlpha_.valuef();
        gl.pushTransform(rightWingHit_.x, rightWingHit_.y, sc, sc, rwW * 0.5f, wh * 0.5f, cA);
        if (hA > 0.01f) {
            gl.drawRoundedRect(0, 0, rwW, wh, wh * 0.5f, wingTint(rightWingKind_).withAlpha(0.16f * hA));
        }
        drawLiveSlot(gl, tr, icons, rightWingKind_, rightWingPart_, rightWingOverflow_, 0.0f, wh * 0.5f, rwW);
        gl.popTransform();
    } else {
        rightWingHit_ = Rect{};
    }

    // Row 2: Dock capsule
    float dockOp = std::clamp(p * 4.0f, 0.0f, 1.0f);
    if (dockOp > 0.005f) {
        float btnW = T.pxf(34);
        float gapBtn = T.pxf(3);
        float innerW = static_cast<float>(dockButtons_.size()) * btnW +
                       std::max<size_t>(0, dockButtons_.size() - 1) * gapBtn;
        float capW = innerW + T.pxf(14);
        float capH = T.pxf(36);
        float capX = (bw - capW) * 0.5f;
        float capY = T.pxf(50) - T.pxf(4) * (1.0f - p);
        float dockSc = 0.96f + 0.04f * p;
        dockBarHit_ = Rect{capX, capY, capW, capH};

        gl.pushTransform(capX, capY, dockSc, dockSc, capW * 0.5f, 0.0f, dockOp);
        gl.drawRoundedRect(0, 0, capW, capH, T.pxf(13), Color::rgba(1, 1, 1, 0.06f));
        float bx = T.pxf(7);
        for (size_t i = 0; i < dockButtons_.size(); ++i) {
            dockButtons_[i].draw(gl, tr, bx, capH * 0.5f);
            dockButtons_[i].hitBox.x += capX;
            dockButtons_[i].hitBox.y += capY;
            bx += btnW + gapBtn;
        }
        gl.popTransform();
    }
}

void IslandWindow::renderPanelView(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float bw, float /*bh*/) {
    const auto& T = Theme::instance();
    float pad = static_cast<float>(T.pad());
    float op = panelMorph_.opacity() * panelAppearOpacity_.valuef();
    float sc = panelMorph_.scale() * panelAppearScale_.valuef();
    float oy = panelMorph_.offsetY();
    float sx = panelSlideX_.valuef();

    // Keep panel layout locked to its stable target inner dimensions (centered inside animated bw)
    // so child controls never reflow or jitter while the notch width/height spring overshoots.
    float panelW = std::max(10.0f, activePanelInnerW_);
    float panelH = std::max(10.0f, activePanelInnerH_);
    float panelX = (bw - panelW) * 0.5f;

    gl.pushTransform(sx, oy, sc, sc, bw * 0.5f, 0.0f, op);
    panels_.draw(gl, tr, icons, loadedPanel_, panelX, pad, panelW, panelH);
    gl.popTransform();
}

// ───────────────────────── Pointer & Keyboard Input ─────────────────────────

void IslandWindow::onPointerMove(float sx, float sy) {
    pointerX_ = sx;
    pointerY_ = sy;

    const auto& T = Theme::instance();
    float bw = bw_.valuef();
    float bh = bh_.valuef();
    float fillet = static_cast<float>(T.notchFillet());
    float notchX = (static_cast<float>(lastScreenW_) - (bw + 2.0f * fillet)) * 0.5f;
    float lx = sx - (notchX + fillet);
    float ly = sy;

    bool inside = (lx >= -fillet && lx <= bw + fillet && ly >= 0.0f && ly <= bh) ||
                  (trayMenuOpen_ && trayMenuRect_.contains(sx, sy));
    if (inside != notchHovered_) {
        notchHovered_ = inside;
        if (inside) {
            collapseTimerMs_ = 0.0;
        } else if (mode() == "dashboard" && T.autoCollapse && !trayMenuOpen_) {
            collapseTimerMs_ = T.autoCollapseDelayMs;
        }
    }

    if (trayMenuOpen_) {
        trayMenuHoveredIdx_ = -1;
        for (const auto& rh : trayMenuRowHits_) {
            if (rh.rect.contains(sx, sy)) {
                trayMenuHoveredIdx_ = rh.entryIndex;
                break;
            }
        }
    }

    std::string m = mode();
    if (m == "compact" || m == "dashboard") {
        workspaces_.onPointerMove(lx, ly);
        leftWingHovered_ = (m == "compact") && leftWingHit_.contains(lx, ly);
        rightWingHovered_ = (m == "compact") && rightWingHit_.contains(lx, ly);
        clkHovered_ = clkPillHit_.contains(lx, ly);
        wthHovered_ = wthPillHit_.contains(lx, ly);
        medHovered_ = medPillHit_.contains(lx, ly);
        notifHovered_ = notifPillHit_.contains(lx, ly);
        kbHovered_ = kbPillHit_.contains(lx, ly);
        trayHoveredIdx_ = -1;
        if (m == "dashboard") {
            for (auto& b : dockButtons_) {
                b.hovered = b.hitBox.contains(lx, ly);
            }
            for (size_t i = 0; i < trayBtnHits_.size(); ++i) {
                if (trayBtnHits_[i].contains(lx, ly)) {
                    trayHoveredIdx_ = static_cast<int>(i);
                    break;
                }
            }
        }
    } else if (m == "osd") {
        hoveredOsdBtn_ = osdBtn1Hit_.contains(lx, ly) ? 1
                       : osdBtn2Hit_.contains(lx, ly) ? 2
                       : osdBtn3Hit_.contains(lx, ly) ? 3 : 0;
    } else if (m == "panel" && !loadedPanel_.empty()) {
        float pad = static_cast<float>(T.pad());
        float panelW = std::max(10.0f, activePanelInnerW_);
        float panelH = std::max(10.0f, activePanelInnerH_);
        float panelX = (bw - panelW) * 0.5f;
        panels_.onPointerMove(loadedPanel_, lx - panelX, ly - pad, panelW, panelH);
    }
}

void IslandWindow::onPointerLeave() {
    notchHovered_ = false;
    hoveredOsdBtn_ = 0;
    trayHoveredIdx_ = -1;
    trayMenuHoveredIdx_ = -1;
    leftWingHovered_ = rightWingHovered_ = false;
    clkHovered_ = wthHovered_ = medHovered_ = notifHovered_ = kbHovered_ = false;
    for (auto& b : dockButtons_) b.hovered = false;
    const auto& T = Theme::instance();
    if (mode() == "dashboard" && T.autoCollapse && !trayMenuOpen_) {
        collapseTimerMs_ = T.autoCollapseDelayMs;
    }
    if (mode() == "osd" && lastOsd_ != "rec_countdown" &&
        !(lastOsd_ == "call" && ServiceHub::instance().calls.ringing()) && osdTimerMs_ > 0.0) {
        osdTimerMs_ = std::min(osdTimerMs_, 900.0);
    }
}

void IslandWindow::handleDockRightClick(const std::string& key) {
    auto& hub = ServiceHub::instance();
    if (key == "notifications") hub.notifs.toggleDnd();
    else if (key == "mixer") hub.audio.toggleMute();
    else if (key == "media") hub.media.togglePlay();
    else if (key == "recorder") hub.recorder.toggle(monitorName_);
    else if (key == "timer") hub.timers.toggleStart();
    else openPanel(key);
}

void IslandWindow::onPointerButton(float sx, float sy, int button, bool pressed) {
    const auto& T = Theme::instance();
    auto& hub = ServiceHub::instance();
    float bw = bw_.valuef();
    float fillet = static_cast<float>(T.notchFillet());
    float notchX = (static_cast<float>(lastScreenW_) - (bw + 2.0f * fillet)) * 0.5f;
    float lx = sx - (notchX + fillet);
    float ly = sy;

    if (trayMenuOpen_) {
        if (!pressed) return;
        if (button == BTN_LEFT && trayMenuRect_.contains(sx, sy)) {
            for (const auto& rh : trayMenuRowHits_) {
                if (rh.rect.contains(sx, sy)) {
                    if (rh.enabled) {
                        size_t itemIdx = trayMenuItemIdx_;
                        int32_t menuId = rh.id;
                        closeTrayMenu();
                        hub.tray.triggerMenuItem(itemIdx, menuId);
                        collapse();
                    }
                    return;
                }
            }
            return;
        }
        closeTrayMenu();
        // If user clicked outside the menu on another tray button, let it fall through below
        if (!trayMenuRect_.contains(sx, sy)) {
            bool hitAnotherTray = false;
            for (const auto& r : trayBtnHits_) {
                if (r.contains(lx, ly)) { hitAnotherTray = true; break; }
            }
            if (!hitAnotherTray) return;
        }
    }

    std::string m = mode();
    if (m == "panel" && !loadedPanel_.empty()) {
        if (button == BTN_RIGHT && pressed) {
            backToDashboard();
            return;
        }
        float pad = static_cast<float>(T.pad());
        float panelW = std::max(10.0f, activePanelInnerW_);
        float panelH = std::max(10.0f, activePanelInnerH_);
        float panelX = (bw - panelW) * 0.5f;
        panels_.onPointerButton(loadedPanel_, lx - panelX, ly - pad,
                                panelW, panelH, button, pressed);
        return;
    }

    if (m == "osd") {
        if (pressed) handleOsdClick(lx, ly, button);
        return;
    }

    if (m == "compact" || m == "dashboard") {
        if (pressed && m == "compact" && (button == BTN_LEFT || button == BTN_RIGHT || button == BTN_MIDDLE)) {
            if (leftWingHit_.contains(lx, ly) && !leftWingKind_.empty()) {
                leftWingPressed_ = true;
                handleWingClick(leftWingKind_, button);
                return;
            }
            if (rightWingHit_.contains(lx, ly) && !rightWingKind_.empty()) {
                rightWingPressed_ = true;
                handleWingClick(rightWingKind_, button);
                return;
            }
        }
        if (pressed && m == "dashboard" && (button == BTN_LEFT || button == BTN_RIGHT || button == BTN_MIDDLE)) {
            for (size_t i = 0; i < trayBtnHits_.size(); ++i) {
                if (trayBtnHits_[i].contains(lx, ly) && i < hub.tray.count()) {
                    trayPressedIdx_ = static_cast<int>(i);
                    const auto& item = hub.tray.items()[i];
                    float anchorX = notchX + fillet + trayBtnHits_[i].x + trayBtnHits_[i].w * 0.5f;
                    float anchorY = bh_.valuef() + T.pxf(6);
                    if (button == BTN_RIGHT) {
                        if (item.hasMenu) openTrayMenu(i, anchorX, anchorY);
                        else hub.tray.secondaryActivate(i, static_cast<int>(anchorX), static_cast<int>(anchorY));
                    } else if (button == BTN_MIDDLE) {
                        hub.tray.secondaryActivate(i, static_cast<int>(anchorX), static_cast<int>(anchorY));
                    } else {
                        if (item.itemIsMenu && item.hasMenu) {
                            openTrayMenu(i, anchorX, anchorY);
                        } else {
                            hub.tray.activate(i, static_cast<int>(anchorX), static_cast<int>(anchorY));
                            collapse();
                        }
                    }
                    return;
                }
            }
        }
        if (pressed && button == BTN_LEFT) {
            int ws = workspaces_.onClick(lx, ly);
            if (ws > 0) { hub.hyprland.switchWorkspace(ws); return; }
            if (kbPillHit_.contains(lx, ly)) { kbPressed_ = true; hub.hyprland.nextKeyboardLayout(); return; }
            if (wthPillHit_.contains(lx, ly)) { wthPressed_ = true; openPanel("weather"); return; }
            if (notifPillHit_.contains(lx, ly)) { notifPressed_ = true; openPanel("notifications"); return; }
            if (medPillHit_.contains(lx, ly)) { medPressed_ = true; openPanel("media"); return; }
            if (m == "dashboard") {
                for (auto& b : dockButtons_) {
                    if (b.hitBox.contains(lx, ly)) {
                        b.pressed = true;
                        openPanel(b.key);
                        return;
                    }
                }
            }
            if (clkPillHit_.contains(lx, ly)) {
                clkPressed_ = true;
                openPanel("calendar");
                return;
            }
            toggle();
        } else if (pressed && button == BTN_RIGHT) {
            if (m == "dashboard") {
                for (auto& b : dockButtons_) {
                    if (b.hitBox.contains(lx, ly)) {
                        handleDockRightClick(b.key);
                        return;
                    }
                }
                collapse();
            } else {
                openPanel("launcher");
            }
        } else if (!pressed) {
            leftWingPressed_ = rightWingPressed_ = false;
            trayPressedIdx_ = -1;
            clkPressed_ = wthPressed_ = medPressed_ = notifPressed_ = kbPressed_ = false;
            for (auto& b : dockButtons_) b.pressed = false;
        }
    }
}

void IslandWindow::onPointerAxis(float sx, float sy, float deltaY) {
    const auto& T = Theme::instance();
    auto& hub = ServiceHub::instance();
    std::string m = mode();

    if (trayMenuOpen_ && trayMenuRect_.contains(sx, sy)) {
        trayMenuScrollPx_ = std::max(0.0f, trayMenuScrollPx_ + (deltaY > 0.0f ? -T.pxf(32) : T.pxf(32)));
        return;
    }

    if (m == "dashboard" && trayHoveredIdx_ >= 0 && static_cast<size_t>(trayHoveredIdx_) < hub.tray.count()) {
        hub.tray.scroll(static_cast<size_t>(trayHoveredIdx_), deltaY > 0.0f ? 120 : -120, false);
        return;
    }

    if (m == "panel" && !loadedPanel_.empty()) {
        panels_.onWheel(loadedPanel_, deltaY);
        return;
    }

    if (m == "compact" && ((leftWingHovered_ && leftWingKind_ == "timer") ||
                           (rightWingHovered_ && rightWingKind_ == "timer" && rightWingOverflow_ == 0))) {
        wheelAcc_ += deltaY;
        if (std::abs(wheelAcc_) >= 8.0f) {
            int dir = (wheelAcc_ > 0.0f) ? 1 : -1;
            wheelAcc_ = 0.0f;
            hub.timers.addSeconds(dir * 60);
        }
        return;
    }

    if (m == "compact" && rightWingOverflow_ > 0 && rightWingHovered_) {
        auto activeLa = hub.live.activeItems(buildLiveInputs());
        if (activeLa.size() > 2) {
            std::vector<std::string> sec(activeLa.begin() + 1, activeLa.end());
            int cur = 0;
            for (size_t i = 0; i < sec.size(); ++i) {
                if (sec[i] == rightWingKind_) { cur = static_cast<int>(i); break; }
            }
            int dir = (deltaY > 0.0f) ? -1 : 1;
            int next = (cur + dir + static_cast<int>(sec.size())) % static_cast<int>(sec.size());
            pinnedSecondaryKind_ = sec[static_cast<size_t>(next)];
            return;
        }
    }

    if (m == "compact" || m == "osd") {
        wheelAcc_ += deltaY;
        if (std::abs(wheelAcc_) >= 8.0f) {
            double step = (wheelAcc_ > 0.0f) ? T.wheelVolumeStep : -T.wheelVolumeStep;
            wheelAcc_ = 0.0f;
            hub.audio.stepVolume(step);
        }
        return;
    }

    if (m == "dashboard") {
        dockWheelAcc_ += deltaY;
        if (std::abs(dockWheelAcc_) >= 15.0f) {
            int dir = (dockWheelAcc_ > 0.0f) ? -1 : 1;
            dockWheelAcc_ = 0.0f;
            cyclePanel(dir);
        }
    }
    (void)sx;
    (void)sy;
}

void IslandWindow::onKeyPress(uint32_t keysym, uint32_t modifiers, const std::string& utf8) {
    if (keysym == XKB_KEY_Escape) {
        if (trayMenuOpen_) {
            closeTrayMenu();
            return;
        }
        collapse();
        return;
    }

    std::string m = mode();
    if (m == "panel" && !loadedPanel_.empty()) {
        if (panels_.onKeyPress(loadedPanel_, keysym, modifiers, utf8)) return;
        if (keysym == XKB_KEY_BackSpace && !panels_.wantsTextInput(loadedPanel_)) {
            backToDashboard();
            return;
        }
        if (keysym == XKB_KEY_Tab) {
            cyclePanel(1);
            return;
        }
    } else if (m == "dashboard") {
        if (keysym == XKB_KEY_Tab || keysym == XKB_KEY_Right) {
            cyclePanel(1);
        } else if (keysym == XKB_KEY_Left) {
            cyclePanel(-1);
        } else if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
            openPanel("launcher");
        }
    }
}

} // namespace dn
