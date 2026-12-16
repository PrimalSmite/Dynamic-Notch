#include "Panels.hpp"
#include "../core/ProcessUtil.hpp"
#include "../services/ServiceHub.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace dn {

namespace {

std::string popUtf8CharLocal(const std::string& s) {
    if (s.empty()) return s;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return s.substr(0, i);
}

struct PowerActionDef {
    const char* key;
    const char* label;
    const char* icon;
    const char* cmd;
    bool confirm;
};

constexpr PowerActionDef kPowerActions[5] = {
    {"lock", "Lock", "lock",
     "hyprlock >/dev/null 2>&1 || loginctl lock-session >/dev/null 2>&1", false},
    {"suspend", "Suspend", "bedtime", "systemctl suspend", true},
    {"logout", "Log Out", "logout",
     "hyprctl dispatch exit >/dev/null 2>&1 || loginctl terminate-session \"${XDG_SESSION_ID:-self}\" >/dev/null 2>&1 || loginctl terminate-user \"$USER\" >/dev/null 2>&1",
     true},
    {"reboot", "Reboot", "refresh", "systemctl reboot", true},
    {"poweroff", "Power Off", "power_settings_new", "systemctl poweroff", true},
};

constexpr const char* kMonthNames[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};

constexpr const char* kDayHeaders[7] = {"M", "T", "W", "T", "F", "S", "S"};

int daysInMonth(int year, int month0) {
    static constexpr int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month0 == 1) {
        bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        return leap ? 29 : 28;
    }
    return kDays[std::clamp(month0, 0, 11)];
}

// Mon = 0 .. Sun = 6 for the 1st day of (year, month0)
int firstWeekdayMon0(int year, int month0) {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month0;
    tm.tm_mday = 1;
    tm.tm_hour = 12;
    std::mktime(&tm);
    return (tm.tm_wday + 6) % 7;
}

} // namespace

// ───────────────────────── Lifecycle & Dimensions ─────────────────────────

void PanelManager::calResetToday() {
    std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_r(&now, &lt);
    calYear_ = lt.tm_year + 1900;
    calMonth_ = lt.tm_mon;
}

void PanelManager::calShiftMonth(int delta) {
    int total = calYear_ * 12 + calMonth_ + delta;
    calYear_ = total / 12;
    calMonth_ = total % 12;
    if (calMonth_ < 0) {
        calMonth_ += 12;
        calYear_ -= 1;
    }
}

void PanelManager::p0OnOpened(const std::string& panelName) {
    auto& hub = ServiceHub::instance();
    if (panelName == "calendar") {
        calResetToday();
        calHoveredCell_ = -1;
        calPrevHovered_ = false;
        calNextHovered_ = false;
        calTitleHovered_ = false;
        calPrevScale_.snap(1.0);
        calNextScale_.snap(1.0);
    } else if (panelName == "power") {
        powerArmedIdx_ = -1;
        powerDisarmMs_ = 0.0;
        powerHoveredIdx_ = -1;
        powerPressedIdx_ = -1;
        for (int i = 0; i < 5; ++i) {
            powerScales_[i].snap(1.0);
            powerBgColors_[i].snap(Color::hex(0x131818));
        }
    } else if (panelName == "timer") {
        // Never mutate hub.timers.mode() on open (AGENTS.md contract)
        double targetMin = hub.timers.running()
                               ? (static_cast<double>(hub.timers.remainSec()) / 60.0)
                               : std::round(static_cast<double>(hub.timers.totalSec()) / 60.0);
        timerDisplayMin_.snap(targetMin);
        timerLastRunning_ = hub.timers.running();
        timerRunningMix_.snap(timerLastRunning_ ? 1.0 : 0.0);
        timerStartScale_.snap(1.0);
        timerCancelScale_.snap(1.0);
        timerPauseScale_.snap(1.0);
        timerStartHovered_ = timerStartPressed_ = false;
        timerCancelHovered_ = timerCancelPressed_ = false;
        timerPauseHovered_ = timerPausePressed_ = false;
        timerScrubbing_ = timerDragged_ = false;
    } else if (panelName == "clipboard") {
        clipQuery_.clear();
        clipSelected_ = 0;
        clipScrollPx_ = 0.0f;
        clipPointerX_ = -1.0f;
        clipPointerY_ = -1.0f;
        clipPointerActive_ = true;
        clipClearHovered_ = false;
        clipDelHoveredIdx_ = -1;
        caret_.resetBlink();
        hub.clipboard.setSurfaceOpen(true);
    }
}

void PanelManager::p0OnClosed(const std::string& panelName) {
    if (panelName == "clipboard") {
        ServiceHub::instance().clipboard.setSurfaceOpen(false);
    } else if (panelName == "power") {
        powerArmedIdx_ = -1;
        powerDisarmMs_ = 0.0;
        powerPressedIdx_ = -1;
    } else if (panelName == "timer") {
        timerScrubbing_ = false;
        timerDragged_ = false;
    }
}

bool PanelManager::p0GetDimensions(const std::string& panelName, float& outW, float& outH) const {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();

    if (panelName == "calendar") {
        // CalendarPanel.qml: width 360; header(36) + sp(10) + spacer(2) + sp(10) + headers(16) + sp(10) + 6*34 + 5*4 = 308
        outW = T.pxf(360);
        outH = T.pxf(308);
        return true;
    }

    if (panelName == "power") {
        // PowerPanel.qml: width 390; pill padding(12*2) + button height(76) = 100
        outW = T.pxf(390);
        outH = T.pxf(100);
        return true;
    }

    if (panelName == "timer") {
        // TimerPanel.qml: width 350, height 196
        outW = T.pxf(350);
        outH = T.pxf(196);
        return true;
    }

    if (panelName == "clipboard") {
        // ClipboardPanel.qml: width 440; top bar(40) + gap(10) + (empty 100 OR min(300, contentH))
        outW = T.pxf(440);
        auto res = hub.clipboard.search(clipQuery_);
        if (res.empty()) {
            outH = T.pxf(40 + 10 + 100);
        } else {
            float contentH = 0.0f;
            for (size_t i = 0; i < res.size(); ++i) {
                if (i > 0) contentH += T.pxf(6);
                contentH += res[i]->isImage ? T.pxf(48) : T.pxf(42);
            }
            outH = T.pxf(40 + 10) + std::min(T.pxf(300), contentH);
        }
        return true;
    }

    return false;
}

bool PanelManager::p0Update(const std::string& panelName, double dtMs) {
    bool anim = false;
    const auto& hub = ServiceHub::instance();

    if (panelName == "calendar") {
        calPrevScale_.setTarget(calPrevHovered_ ? 1.05 : 1.0);
        calNextScale_.setTarget(calNextHovered_ ? 1.05 : 1.0);
        anim |= calPrevScale_.update(dtMs);
        anim |= calNextScale_.update(dtMs);
        return anim;
    }

    if (panelName == "power") {
        if (powerArmedIdx_ >= 0 && powerDisarmMs_ > 0.0) {
            powerDisarmMs_ -= dtMs;
            if (powerDisarmMs_ <= 0.0) {
                powerDisarmMs_ = 0.0;
                powerArmedIdx_ = -1;
            }
            anim = true;
        }
        for (int i = 0; i < 5; ++i) {
            bool isSelected = (powerArmedIdx_ == i) || (powerHoveredIdx_ == i);
            Color targetBg = isSelected ? Theme::controlFill : Color::hex(0x131818);
            if (powerBgColors_[i].target().r != targetBg.r ||
                powerBgColors_[i].target().g != targetBg.g ||
                powerBgColors_[i].target().b != targetBg.b ||
                powerBgColors_[i].target().a != targetBg.a) {
                powerBgColors_[i].animateTo(targetBg, 160.0, EasingType::OutCubic);
            }
            powerScales_[i].setTarget(powerPressedIdx_ == i ? 0.93 : 1.0);
            anim |= powerBgColors_[i].update(dtMs);
            anim |= powerScales_[i].update(dtMs);
        }
        return anim;
    }

    if (panelName == "timer") {
        bool running = hub.timers.running();
        double targetMin = running
                               ? (static_cast<double>(hub.timers.remainSec()) / 60.0)
                               : std::round(static_cast<double>(hub.timers.totalSec()) / 60.0);
        timerDisplayMin_.setTarget(targetMin);
        anim |= timerDisplayMin_.update(dtMs);

        if (running != timerLastRunning_) {
            timerLastRunning_ = running;
            timerRunningMix_.animateTo(running ? 1.0 : 0.0, 180.0, EasingType::OutCubic);
        }
        anim |= timerRunningMix_.update(dtMs);

        timerStartScale_.setTarget(timerStartPressed_ ? 0.94 : (timerStartHovered_ ? 1.03 : 1.0));
        timerCancelScale_.setTarget(timerCancelPressed_ ? 0.90 : (timerCancelHovered_ ? 1.05 : 1.0));
        timerPauseScale_.setTarget(timerPausePressed_ ? 0.90 : (timerPauseHovered_ ? 1.05 : 1.0));
        anim |= timerStartScale_.update(dtMs);
        anim |= timerCancelScale_.update(dtMs);
        anim |= timerPauseScale_.update(dtMs);
        return anim;
    }

    if (panelName == "clipboard") {
        anim |= caret_.update(dtMs, true);
        return anim;
    }

    return false;
}

bool PanelManager::p0IsGeometryAnimating(const std::string& panelName) const {
    if (panelName == "calendar") {
        return calPrevScale_.isRunning() || calNextScale_.isRunning();
    }
    if (panelName == "power") {
        for (const auto& sc : powerScales_) {
            if (sc.isRunning()) return true;
        }
        return false;
    }
    if (panelName == "timer") {
        return timerDisplayMin_.isRunning() || timerRunningMix_.isRunning() ||
               timerStartScale_.isRunning() || timerCancelScale_.isRunning() ||
               timerPauseScale_.isRunning();
    }
    return false;
}

// ───────────────────────── 1. CalendarPanel ─────────────────────────

void PanelManager::drawCalendar(GlRenderer& gl, TextRenderer& tr, float w, float /*h*/) {
    const auto& T = Theme::instance();

    std::time_t nowT = std::time(nullptr);
    std::tm nowTm{};
    localtime_r(&nowT, &nowTm);
    int todayY = nowTm.tm_year + 1900;
    int todayM = nowTm.tm_mon;
    int todayD = nowTm.tm_mday;

    float y = 0.0f;

    // 1. Month Navigation Header (height 36)
    float hdrH = T.pxf(36);
    float btnS = T.pxf(34);
    float btnY = y + (hdrH - btnS) * 0.5f;

    calPrevBtn_ = Rect{0.0f, btnY, btnS, btnS};
    {
        float sc = calPrevScale_.valuef();
        gl.pushTransform(calPrevBtn_.x, calPrevBtn_.y, sc, sc, btnS * 0.5f, btnS * 0.5f);
        gl.drawRoundedRect(0, 0, btnS, btnS, btnS * 0.5f,
                           calPrevHovered_ ? Theme::cardHover : Color::rgba(1, 1, 1, 0.08f));
        tr.drawIcon(gl, "arrow_back", btnS * 0.5f, btnS * 0.5f, T.px(18), Theme::text);
        gl.popTransform();
    }

    std::string title = std::string(kMonthNames[std::clamp(calMonth_, 0, 11)]) + " " + std::to_string(calYear_);
    TextStyle titleSt{T.fontFamily, T.px(15), FontWeight::DemiBold};
    int tw = 0, th = 0;
    tr.measureText(title, titleSt, tw, th);
    calTitleHit_ = Rect{w * 0.5f - static_cast<float>(tw) * 0.5f - T.pxf(10), y,
                        static_cast<float>(tw) + T.pxf(20), hdrH};
    tr.drawTextCentered(gl, title, w * 0.5f, y + hdrH * 0.5f, titleSt,
                        calTitleHovered_ ? Color::hex(0x8AB4F8) : Theme::text);

    calNextBtn_ = Rect{w - btnS, btnY, btnS, btnS};
    {
        float sc = calNextScale_.valuef();
        gl.pushTransform(calNextBtn_.x, calNextBtn_.y, sc, sc, btnS * 0.5f, btnS * 0.5f);
        gl.drawRoundedRect(0, 0, btnS, btnS, btnS * 0.5f,
                           calNextHovered_ ? Theme::cardHover : Color::rgba(1, 1, 1, 0.08f));
        tr.drawIcon(gl, "arrow_forward", btnS * 0.5f, btnS * 0.5f, T.px(18), Theme::text);
        gl.popTransform();
    }

    y += hdrH + T.pxf(10) + T.pxf(2) + T.pxf(10);

    // 2. Day of week abbreviations (M T W T F S S)
    float colW = w / 7.0f;
    float dowH = T.pxf(16);
    TextStyle dowSt{T.fontFamily, T.px(12), FontWeight::DemiBold};
    for (int c = 0; c < 7; ++c) {
        tr.drawTextCentered(gl, kDayHeaders[c], colW * (static_cast<float>(c) + 0.5f),
                            y + dowH * 0.5f, dowSt, Color::rgba(1, 1, 1, 0.45f));
    }

    y += dowH + T.pxf(10);

    // 3. 6x7 Days Grid (42 cells)
    int startOffset = firstWeekdayMon0(calYear_, calMonth_);
    int curDays = daysInMonth(calYear_, calMonth_);
    int prevM = (calMonth_ == 0) ? 11 : (calMonth_ - 1);
    int prevY = (calMonth_ == 0) ? (calYear_ - 1) : calYear_;
    int prevDays = daysInMonth(prevY, prevM);

    float cellH = T.pxf(34);
    float rowGap = T.pxf(4);
    float circleS = T.pxf(30);

    TextStyle dayRegSt{T.fontFamily, T.px(13), FontWeight::Regular, true};
    TextStyle dayBoldSt{T.fontFamily, T.px(13), FontWeight::Bold, true};

    for (int i = 0; i < 42; ++i) {
        int r = i / 7;
        int c = i % 7;
        float cx = static_cast<float>(c) * colW;
        float cy = y + static_cast<float>(r) * (cellH + rowGap);
        calCellHits_[static_cast<size_t>(i)] = Rect{cx, cy, colW, cellH};

        int num = i - startOffset + 1;
        int day = num;
        bool isCur = true;
        int shift = 0;
        if (num <= 0) {
            day = prevDays + num;
            isCur = false;
            shift = -1;
        } else if (num > curDays) {
            day = num - curDays;
            isCur = false;
            shift = 1;
        }
        calCellMonthShift_[static_cast<size_t>(i)] = shift;

        bool isToday = isCur && (calYear_ == todayY && calMonth_ == todayM && day == todayD);
        bool isHov = (calHoveredCell_ == i);

        float midX = cx + colW * 0.5f;
        float midY = cy + cellH * 0.5f;

        if (isToday) {
            gl.drawRoundedRect(midX - circleS * 0.5f, midY - circleS * 0.5f,
                               circleS, circleS, circleS * 0.5f, Color::hex(0x8AB4F8));
        } else if (isHov) {
            gl.drawRoundedRect(midX - circleS * 0.5f, midY - circleS * 0.5f,
                               circleS, circleS, circleS * 0.5f, Color::rgba(1, 1, 1, 0.10f));
        }

        Color txtCol = isToday ? Color::hex(0x0A1224)
                               : (!isCur ? Color::rgba(1, 1, 1, 0.28f) : Theme::text);
        tr.drawTextCentered(gl, std::to_string(day), midX, midY,
                            isToday ? dayBoldSt : dayRegSt, txtCol);
    }
}

// ───────────────────────── 2. PowerPanel ─────────────────────────

void PanelManager::powerTrigger(int idx) {
    if (idx < 0 || idx >= 5) return;
    const auto& act = kPowerActions[idx];
    if (act.confirm && powerArmedIdx_ != idx) {
        powerArmedIdx_ = idx;
        powerDisarmMs_ = 2800.0;
        return;
    }
    powerArmedIdx_ = -1;
    powerDisarmMs_ = 0.0;
    if (onRequestCollapse) onRequestCollapse();
    proc::spawnDetachedSh(act.cmd);
}

void PanelManager::drawPower(GlRenderer& gl, TextRenderer& tr, float w, float h) {
    const auto& T = Theme::instance();

    // Outer solid charcoal pill (#080B0B, radius 24)
    gl.drawRoundedRect(0, 0, w, h, T.pxf(24), Color::hex(0x080B0B));

    float itemW = T.pxf(66);
    float itemH = T.pxf(76);
    float gap = T.pxf(8);
    float totalW = 5.0f * itemW + 4.0f * gap;
    float startX = (w - totalW) * 0.5f;
    float startY = (h - itemH) * 0.5f;

    TextStyle lblMedSt{T.fontFamily, T.fpx(11), FontWeight::Medium};
    TextStyle lblBoldSt{T.fontFamily, T.fpx(11), FontWeight::Bold};

    for (int i = 0; i < 5; ++i) {
        float bx = startX + static_cast<float>(i) * (itemW + gap);
        powerBtnHits_[static_cast<size_t>(i)] = Rect{bx, startY, itemW, itemH};

        bool isArmed = (powerArmedIdx_ == i);
        bool isSelected = isArmed || (powerHoveredIdx_ == i);
        float sc = powerScales_[static_cast<size_t>(i)].valuef();
        Color bg = powerBgColors_[static_cast<size_t>(i)].value();

        gl.pushTransform(bx, startY, sc, sc, itemW * 0.5f, itemH * 0.5f);
        gl.drawRoundedRect(0, 0, itemW, itemH, T.pxf(18), bg);

        // Centered vertical column: icon(20) + spacing(7) + label(11)
        float iconCy = itemH * 0.5f - T.pxf(10);
        float lblCy = itemH * 0.5f + T.pxf(14);
        tr.drawIcon(gl, kPowerActions[i].icon, itemW * 0.5f, iconCy, T.px(20),
                    isSelected ? T.textOnAccent() : Theme::text);
        tr.drawTextCentered(gl, isArmed ? "Confirm?" : kPowerActions[i].label,
                            itemW * 0.5f, lblCy,
                            isSelected ? lblBoldSt : lblMedSt,
                            isSelected ? T.textOnAccent() : Theme::text2);
        gl.popTransform();
    }
}

// ───────────────────────── 3. TimerPanel ─────────────────────────

void PanelManager::timerEnsureMode() {
    auto& timers = ServiceHub::instance().timers;
    if (timers.mode() != "timer") timers.setMode("timer");
}

void PanelManager::timerToggle() {
    timerEnsureMode();
    ServiceHub::instance().timers.toggleStart();
}

void PanelManager::timerReset() {
    timerEnsureMode();
    ServiceHub::instance().timers.reset();
}

void PanelManager::drawTimer(GlRenderer& gl, TextRenderer& tr, float w, float h) {
    const auto& T = Theme::instance();
    const auto& timers = ServiceHub::instance().timers;

    const Color accentOrange = Color::hex(0xFF9F0A);
    const Color cardBg = Color::hex(0x15120E);
    const Color cardBorder = Color::rgba(1.0f, 0.62f, 0.04f, 0.14f);
    const Color btnBg = Color::hex(0x362511);
    const Color btnBgHover = Color::hex(0x483116);
    const Color pauseBtnBg = Color::hex(0x543A1B);
    const Color pauseBtnBgHover = Color::hex(0x694821);

    // Outer rounded card (radius 26, border 1px)
    gl.drawRoundedRect(0, 0, w, h, T.pxf(26), cardBg, 1.0f, cardBorder);

    // ── Top Section: Interactive Horizontal Tick Ruler ──
    float padX = T.pxf(14);
    float rulerX = padX;
    float rulerY = T.pxf(14);
    float rulerW = w - padX * 2.0f;
    float rulerH = T.pxf(96);
    timerRulerHit_ = Rect{rulerX, rulerY, rulerW, rulerH};

    bool running = timers.running();
    bool paused = timers.paused();

    {
        gl.pushTransform(rulerX, rulerY);
        gl.pushClip(0, 0, rulerW, rulerH);

        float cx = rulerW * 0.5f;
        float stepPx = T.pxf(11);
        float cur = timerDisplayMin_.valuef();
        int activeThreshold = running
                                  ? static_cast<int>(std::ceil(cur - 0.02f))
                                  : static_cast<int>(std::round(cur));

        int minM = std::max(0, static_cast<int>(std::floor(cur - (cx / stepPx) - 2.0f)));
        int maxM = std::min(120, static_cast<int>(std::ceil(cur + (cx / stepPx) + 2.0f)));

        float labelY = T.pxf(15);
        float tickTop = T.pxf(26);
        float tickH = T.pxf(34);
        float tickW = std::max(2.0f, T.pxf(2.4f));
        float edgeZone = T.pxf(32);

        TextStyle numSt{T.fontFamily, T.px(13), FontWeight::Bold, true};

        for (int m = minM; m <= maxM; ++m) {
            float tx = cx + (static_cast<float>(m) - cur) * stepPx;
            if (tx < -stepPx || tx > rulerW + stepPx) continue;

            float distFromEdge = std::min(tx, rulerW - tx);
            float edgeFade = std::clamp(distFromEdge / edgeZone, 0.0f, 1.0f);
            if (edgeFade <= 0.01f) continue;

            bool isLit = running
                             ? (m <= activeThreshold && (cur > 0.01f || m == 0))
                             : (m <= activeThreshold);

            if (m % 5 == 0) {
                float labelAlpha = (isLit ? 0.95f : 0.24f) * edgeFade;
                tr.drawTextCentered(gl, std::to_string(m), tx, labelY, numSt,
                                    accentOrange.mulAlpha(labelAlpha));
            }

            float tickAlpha = (isLit ? 0.96f : 0.19f) * edgeFade;
            gl.drawRoundedRect(tx - tickW * 0.5f, tickTop, tickW, tickH,
                               tickW * 0.5f, accentOrange.mulAlpha(tickAlpha));
        }

        // Center pointer below ticks (▲ in idle, ⏏ with underline when running)
        float ptrTop = rulerH - T.pxf(18);
        float triH = running ? T.pxf(9) : T.pxf(10);
        float halfW = T.pxf(5.5f);
        gl.drawUpTriangle(cx, ptrTop + T.pxf(1), halfW, triH, accentOrange);
        if (running) {
            float barY = ptrTop + T.pxf(12.5f);
            float barH = std::max(1.5f, T.pxf(2));
            gl.drawRoundedRect(cx - halfW, barY, halfW * 2.0f, barH, 0.5f, accentOrange);
        }

        gl.popClip();
        gl.popTransform();
    }

    // ── Bottom Section: Controls (Left) + Large Digital Readout (Right) ──
    float botX = T.pxf(20);
    float botW = w - botX * 2.0f;
    float botH = T.pxf(56);
    float botY = h - T.pxf(18) - botH;
    float botCy = botY + botH * 0.5f;

    float runMix = timerRunningMix_.valuef();
    float idleMix = 1.0f - runMix;

    // State 1: "Start timer" pill button
    float startW = T.pxf(142);
    float startH = T.pxf(48);
    timerStartHit_ = Rect{botX, botCy - startH * 0.5f, startW, startH};
    if (idleMix > 0.01f) {
        float sc = (0.85f + 0.15f * idleMix) * timerStartScale_.valuef();
        gl.pushTransform(timerStartHit_.x, timerStartHit_.y, sc, sc, startW * 0.5f, startH * 0.5f, idleMix);
        gl.drawRoundedRect(0, 0, startW, startH, startH * 0.5f,
                           timerStartHovered_ ? btnBgHover : btnBg);
        TextStyle stLbl{T.fontFamily, T.px(14), FontWeight::Bold};
        tr.drawTextCentered(gl, "Start timer", startW * 0.5f, startH * 0.5f, stLbl, accentOrange);
        gl.popTransform();
    }

    // State 2: Cancel (✕) and Pause/Resume (⏸/▶) circular buttons
    float circS = T.pxf(50);
    float circGap = T.pxf(12);
    timerCancelHit_ = Rect{botX, botCy - circS * 0.5f, circS, circS};
    timerPauseHit_ = Rect{botX + circS + circGap, botCy - circS * 0.5f, circS, circS};
    if (runMix > 0.01f) {
        float groupSc = 0.85f + 0.15f * runMix;
        {
            float sc = groupSc * timerCancelScale_.valuef();
            gl.pushTransform(timerCancelHit_.x, timerCancelHit_.y, sc, sc,
                             circS * 0.5f, circS * 0.5f, runMix);
            gl.drawRoundedRect(0, 0, circS, circS, circS * 0.5f,
                               timerCancelHovered_ ? btnBgHover : btnBg);
            tr.drawIcon(gl, "close", circS * 0.5f, circS * 0.5f, T.px(20), accentOrange);
            gl.popTransform();
        }
        {
            float sc = groupSc * timerPauseScale_.valuef();
            gl.pushTransform(timerPauseHit_.x, timerPauseHit_.y, sc, sc,
                             circS * 0.5f, circS * 0.5f, runMix);
            gl.drawRoundedRect(0, 0, circS, circS, circS * 0.5f,
                               timerPauseHovered_ ? pauseBtnBgHover : pauseBtnBg);
            tr.drawIcon(gl, paused ? "play_arrow" : "pause",
                        circS * 0.5f, circS * 0.5f, T.px(22), accentOrange);
            gl.popTransform();
        }
    }

    // Large Digital Readout on the Right
    std::string disp = timers.display();
    TextStyle bigSt{T.fontFamily, T.px(44), FontWeight::Bold, true};
    int dw = 0, dh = 0;
    tr.measureText(disp, bigSt, dw, dh);
    float rightX = botX + botW;
    timerReadoutHit_ = Rect{rightX - static_cast<float>(dw) - T.pxf(6), botY,
                            static_cast<float>(dw) + T.pxf(6), botH};
    tr.drawTextVCentered(gl, disp, rightX - static_cast<float>(dw), botCy, bigSt,
                         accentOrange.mulAlpha(paused ? 0.65f : 1.0f));
}

// ───────────────────────── 4. ClipboardPanel ─────────────────────────

void PanelManager::clipMoveSelection(int delta) {
    auto res = ServiceHub::instance().clipboard.search(clipQuery_);
    if (res.empty()) return;
    int maxIdx = static_cast<int>(res.size()) - 1;
    clipSelected_ = std::clamp(clipSelected_ + delta, 0, maxIdx);
    clipPointerActive_ = false;
    clipEnsureSelectedVisible(Theme::instance().pxf(300));
}

void PanelManager::clipEnsureSelectedVisible(float listH) {
    const auto& T = Theme::instance();
    auto res = ServiceHub::instance().clipboard.search(clipQuery_);
    if (res.empty()) {
        clipScrollPx_ = 0.0f;
        return;
    }
    clipSelected_ = std::clamp(clipSelected_, 0, static_cast<int>(res.size()) - 1);

    float selTop = 0.0f;
    float selH = T.pxf(42);
    float totalH = 0.0f;
    for (int i = 0; i < static_cast<int>(res.size()); ++i) {
        float rh = res[static_cast<size_t>(i)]->isImage ? T.pxf(48) : T.pxf(42);
        if (i == clipSelected_) {
            selTop = totalH;
            selH = rh;
        }
        totalH += rh + (i + 1 < static_cast<int>(res.size()) ? T.pxf(6) : 0.0f);
    }

    if (selTop < clipScrollPx_) {
        clipScrollPx_ = selTop;
    } else if (selTop + selH > clipScrollPx_ + listH) {
        clipScrollPx_ = selTop + selH - listH;
    }
    float maxScroll = std::max(0.0f, totalH - listH);
    clipScrollPx_ = std::clamp(clipScrollPx_, 0.0f, maxScroll);
}

void PanelManager::drawClipboard(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float h) {
    const auto& T = Theme::instance();
    const auto& clip = ServiceHub::instance().clipboard;
    auto results = clip.search(clipQuery_);

    if (!results.empty() && clipSelected_ >= static_cast<int>(results.size())) {
        clipSelected_ = static_cast<int>(results.size()) - 1;
    } else if (results.empty()) {
        clipSelected_ = 0;
    }

    // 1. Top bar: search input + Clear button (height 40, gap 10)
    float barH = T.pxf(40);
    float gap = T.pxf(10);
    float clrW = T.pxf(120);
    float searchW = w - clrW - gap;

    gl.drawRoundedRect(0, 0, searchW, barH, T.pxf(14), Theme::card);
    tr.drawIcon(gl, "search", T.pxf(23), barH * 0.5f, T.px(18), Theme::text2);

    float textX = T.pxf(42);
    float maxInpW = std::max(T.pxf(20), searchW - textX - T.pxf(12));
    TextStyle inpSt{T.fontFamily, T.px(13), FontWeight::Regular, false, 0, static_cast<int>(maxInpW)};
    if (clipQuery_.empty()) {
        char phBuf[96];
        if (results.size() == clip.count()) {
            std::snprintf(phBuf, sizeof(phBuf), "Search clipboard... (%zu items)", clip.count());
        } else {
            std::snprintf(phBuf, sizeof(phBuf), "Search clipboard... (%zu / %zu items)", results.size(), clip.count());
        }
        tr.drawTextVCentered(gl, phBuf, textX, barH * 0.5f, inpSt, Theme::text3);
        caret_.draw(gl, textX, barH * 0.5f, T.pxf(16));
    } else {
        tr.drawTextVCentered(gl, clipQuery_, textX, barH * 0.5f, inpSt, Theme::text);
        int tw = 0, th = 0;
        tr.measureText(clipQuery_, inpSt, tw, th);
        caret_.draw(gl, std::min(searchW - T.pxf(12), textX + static_cast<float>(tw) + 1.0f),
                    barH * 0.5f, T.pxf(16));
    }

    // Clear button
    clipClearBtn_ = Rect{searchW + gap, 0, clrW, barH};
    gl.drawRoundedRect(clipClearBtn_.x, clipClearBtn_.y, clipClearBtn_.w, clipClearBtn_.h,
                       T.pxf(14), clipClearHovered_ ? Theme::cardHover : Theme::card);
    {
        float cx = clipClearBtn_.x + clrW * 0.5f;
        float cy = barH * 0.5f;
        TextStyle clrSt{T.fontFamily, T.px(12), FontWeight::DemiBold};
        int cw = 0, ch = 0;
        tr.measureText("Clear", clrSt, cw, ch);
        float icS = T.pxf(17);
        float total = icS + T.pxf(6) + static_cast<float>(cw);
        float sx = cx - total * 0.5f;
        tr.drawIcon(gl, "delete_sweep", sx + icS * 0.5f, cy, T.px(17), Theme::red);
        tr.drawTextVCentered(gl, "Clear", sx + icS + T.pxf(6), cy, clrSt, Theme::text2);
    }

    float listY = barH + gap;
    clipRowHits_.clear();

    // 2. Empty state
    if (results.empty()) {
        float empH = T.pxf(100);
        clipListHit_ = Rect{0, listY, w, empH};
        gl.drawRoundedRect(0, listY, w, empH, T.pxf(18), Theme::card);
        TextStyle empSt{T.fontFamily, T.px(13), FontWeight::Regular};
        std::string msg = !clip.cliphistAvailable()
                              ? "cliphist / wl-copy not found"
                              : (clip.count() == 0 ? "Clipboard is empty" : "Nothing found");
        tr.drawTextCentered(gl, msg, w * 0.5f, listY + empH * 0.5f, empSt, Theme::text2);
        return;
    }

    // 3. Scrollable list
    float totalH = 0.0f;
    float rowGap = T.pxf(6);
    for (size_t i = 0; i < results.size(); ++i) {
        if (i > 0) totalH += rowGap;
        totalH += results[i]->isImage ? T.pxf(48) : T.pxf(42);
    }

    float listH = std::min(T.pxf(300), std::min(totalH, std::max(T.pxf(42), h - listY)));
    float maxScroll = std::max(0.0f, totalH - listH);
    clipScrollPx_ = std::clamp(clipScrollPx_, 0.0f, maxScroll);
    clipListHit_ = Rect{0, listY, w, listH};

    gl.pushClip(0, listY, w, listH);

    float curY = listY - clipScrollPx_;
    float delS = T.pxf(24);
    float thumbW = T.pxf(48);
    float thumbH = T.pxf(32);

    for (size_t i = 0; i < results.size(); ++i) {
        const ClipboardEntry* e = results[i];
        float rowH = e->isImage ? T.pxf(48) : T.pxf(42);
        float rowBottom = curY + rowH;

        if (rowBottom >= listY - T.pxf(2) && curY <= listY + listH + T.pxf(2)) {
            int idx = static_cast<int>(i);
            bool isSel = (idx == clipSelected_);
            float cy = curY + rowH * 0.5f;

            gl.drawRoundedRect(0, curY, w, rowH, T.pxf(12), isSel ? Theme::cardHover : Theme::card);

            float x = T.pxf(12);
            if (e->isImage) {
                float ty = cy - thumbH * 0.5f;
                gl.drawRoundedRect(x, ty, thumbW, thumbH, T.pxf(6), Theme::card);
                GLuint tex = e->thumbPath.empty() ? 0 : icons.getTexture(e->thumbPath, T.px(128));
                if (tex != 0) {
                    gl.drawTexture(tex, x, ty, thumbW, thumbH, Color(1, 1, 1, 1), T.pxf(6));
                } else {
                    tr.drawIcon(gl, "image", x + thumbW * 0.5f, cy, T.px(16), Theme::text2);
                }
                x += thumbW + T.pxf(10);
            } else {
                tr.drawIcon(gl, "content_copy", x + T.pxf(8), cy, T.px(16), Theme::text2);
                x += T.pxf(16) + T.pxf(10);
            }

            // Delete button on the right
            Rect delRect{w - T.pxf(10) - delS, cy - delS * 0.5f, delS, delS};
            bool delHov = (clipDelHoveredIdx_ == idx);
            tr.drawIcon(gl, "close", delRect.x + delS * 0.5f, cy, T.px(15),
                        delHov ? Theme::red : Theme::text3);

            // Optional image size label to the left of delete button
            float rightLimit = delRect.x - T.pxf(8);
            if (e->isImage && !e->sizeLabel.empty()) {
                TextStyle szSt{T.monoFamily, T.px(11), FontWeight::Regular};
                int sw = 0, sh = 0;
                tr.measureText(e->sizeLabel, szSt, sw, sh);
                tr.drawTextVCentered(gl, e->sizeLabel, rightLimit - static_cast<float>(sw), cy, szSt, Theme::text3);
                rightLimit -= static_cast<float>(sw) + T.pxf(10);
            }

            // Main entry text / image label
            int maxTextW = std::max(T.px(40), static_cast<int>(rightLimit - x));
            TextStyle txtSt{e->isImage ? T.fontFamily : T.monoFamily,
                            T.fpx(12),
                            isSel ? FontWeight::DemiBold : FontWeight::Regular,
                            false, 0, maxTextW};
            tr.drawTextVCentered(gl, e->isImage ? e->label : e->text, x, cy, txtSt, Theme::text);

            // Clamped visible hit rect
            float hitTop = std::max(listY, curY);
            float hitBot = std::min(listY + listH, rowBottom);
            if (hitBot > hitTop) {
                clipRowHits_.push_back(ClipRowHit{
                    e->id,
                    idx,
                    Rect{0, hitTop, w - T.pxf(36), hitBot - hitTop},
                    Rect{delRect.x - T.pxf(4), hitTop, delS + T.pxf(8), hitBot - hitTop}
                });
            }
        }

        curY = rowBottom + rowGap;
    }

    gl.popClip();
}

// ───────────────────────── Pointer / Wheel / Key Handling ─────────────────────────

bool PanelManager::p0PointerMove(const std::string& panelName, float lx, float ly, float /*w*/, float /*h*/) {
    const auto& T = Theme::instance();
    auto& hub = ServiceHub::instance();

    if (panelName == "calendar") {
        bool prevH = calPrevBtn_.contains(lx, ly);
        bool nextH = calNextBtn_.contains(lx, ly);
        bool titleH = calTitleHit_.contains(lx, ly);
        int cellH = -1;
        for (int i = 0; i < 42; ++i) {
            if (calCellHits_[static_cast<size_t>(i)].contains(lx, ly)) {
                cellH = i;
                break;
            }
        }
        bool changed = (prevH != calPrevHovered_ || nextH != calNextHovered_ ||
                        titleH != calTitleHovered_ || cellH != calHoveredCell_);
        calPrevHovered_ = prevH;
        calNextHovered_ = nextH;
        calTitleHovered_ = titleH;
        calHoveredCell_ = cellH;
        return changed;
    }

    if (panelName == "power") {
        int hov = -1;
        for (int i = 0; i < 5; ++i) {
            if (powerBtnHits_[static_cast<size_t>(i)].contains(lx, ly)) {
                hov = i;
                break;
            }
        }
        bool changed = (hov != powerHoveredIdx_);
        powerHoveredIdx_ = hov;
        return changed;
    }

    if (panelName == "timer") {
        if (timerScrubbing_ && !hub.timers.running()) {
            float dx = lx - timerDragStartX_;
            if (std::abs(dx) > T.pxf(3)) timerDragged_ = true;
            float stepPx = T.pxf(11);
            int deltaMin = -static_cast<int>(std::round(dx / stepPx));
            int nextMin = std::clamp(timerDragStartMin_ + deltaMin, 1, 120);
            if (nextMin * 60 != hub.timers.totalSec()) {
                hub.timers.setPreset(nextMin * 60);
            }
            return true;
        }
        bool run = hub.timers.running();
        bool sh = !run && timerStartHit_.contains(lx, ly);
        bool ch = run && timerCancelHit_.contains(lx, ly);
        bool ph = run && timerPauseHit_.contains(lx, ly);
        bool changed = (sh != timerStartHovered_ || ch != timerCancelHovered_ || ph != timerPauseHovered_);
        timerStartHovered_ = sh;
        timerCancelHovered_ = ch;
        timerPauseHovered_ = ph;
        return changed;
    }

    if (panelName == "clipboard") {
        bool clrH = clipClearBtn_.contains(lx, ly);
        int delH = -1;
        int rowH = -1;
        for (const auto& rh : clipRowHits_) {
            if (rh.delRect.contains(lx, ly)) {
                delH = rh.index;
                break;
            }
            if (rh.rowRect.contains(lx, ly)) {
                rowH = rh.index;
                break;
            }
        }

        bool moved = (std::abs(lx - clipPointerX_) > 0.5f || std::abs(ly - clipPointerY_) > 0.5f);
        if (moved) {
            clipPointerX_ = lx;
            clipPointerY_ = ly;
            clipPointerActive_ = true;
        }

        bool changed = (clrH != clipClearHovered_ || delH != clipDelHoveredIdx_);
        clipClearHovered_ = clrH;
        clipDelHoveredIdx_ = delH;
        if (clipPointerActive_ && rowH >= 0 && rowH != clipSelected_) {
            clipSelected_ = rowH;
            changed = true;
        }
        return changed;
    }

    return false;
}

bool PanelManager::p0PointerButton(const std::string& panelName, float lx, float ly,
                                   float /*w*/, float /*h*/, int button, bool pressed) {
    if (button != BTN_LEFT) return false;
    const auto& T = Theme::instance();
    auto& hub = ServiceHub::instance();

    if (panelName == "calendar") {
        if (!pressed) return false;
        if (calPrevBtn_.contains(lx, ly)) {
            calPrevScale_.restartFrom(0.88, 1.0);
            calShiftMonth(-1);
            return true;
        }
        if (calNextBtn_.contains(lx, ly)) {
            calNextScale_.restartFrom(0.88, 1.0);
            calShiftMonth(1);
            return true;
        }
        if (calTitleHit_.contains(lx, ly)) {
            calResetToday();
            return true;
        }
        for (int i = 0; i < 42; ++i) {
            if (calCellHits_[static_cast<size_t>(i)].contains(lx, ly)) {
                int sh = calCellMonthShift_[static_cast<size_t>(i)];
                if (sh != 0) calShiftMonth(sh);
                return true;
            }
        }
        return false;
    }

    if (panelName == "power") {
        if (pressed) {
            powerPressedIdx_ = -1;
            for (int i = 0; i < 5; ++i) {
                if (powerBtnHits_[static_cast<size_t>(i)].contains(lx, ly)) {
                    powerPressedIdx_ = i;
                    return true;
                }
            }
            return false;
        } else {
            int p = powerPressedIdx_;
            powerPressedIdx_ = -1;
            if (p >= 0 && p < 5 && powerBtnHits_[static_cast<size_t>(p)].contains(lx, ly)) {
                powerTrigger(p);
                return true;
            }
            return p >= 0;
        }
    }

    if (panelName == "timer") {
        bool run = hub.timers.running();
        if (pressed) {
            if (!run && timerRulerHit_.contains(lx, ly)) {
                timerScrubbing_ = true;
                timerDragged_ = false;
                timerDragStartX_ = lx;
                timerDragStartMin_ = static_cast<int>(std::round(static_cast<double>(hub.timers.totalSec()) / 60.0));
                return true;
            }
            if (!run && timerStartHit_.contains(lx, ly)) {
                timerStartPressed_ = true;
                return true;
            }
            if (run && timerCancelHit_.contains(lx, ly)) {
                timerCancelPressed_ = true;
                return true;
            }
            if (run && timerPauseHit_.contains(lx, ly)) {
                timerPausePressed_ = true;
                return true;
            }
            if (timerReadoutHit_.contains(lx, ly)) {
                timerToggle();
                return true;
            }
            return false;
        } else {
            bool handled = false;
            if (timerScrubbing_) {
                bool wasDragged = timerDragged_;
                timerScrubbing_ = false;
                timerDragged_ = false;
                if (!wasDragged && !hub.timers.running()) {
                    // Click on ruler jumps to clicked minute
                    float cx = timerRulerHit_.x + timerRulerHit_.w * 0.5f;
                    float stepPx = T.pxf(11);
                    int clickedOffset = static_cast<int>(std::round((lx - cx) / stepPx));
                    if (clickedOffset != 0) {
                        int curMin = static_cast<int>(std::round(static_cast<double>(hub.timers.totalSec()) / 60.0));
                        int nextMin = std::clamp(curMin + clickedOffset, 1, 120);
                        hub.timers.setPreset(nextMin * 60);
                    }
                }
                handled = true;
            }
            if (timerStartPressed_) {
                timerStartPressed_ = false;
                if (!hub.timers.running() && timerStartHit_.contains(lx, ly)) timerToggle();
                handled = true;
            }
            if (timerCancelPressed_) {
                timerCancelPressed_ = false;
                if (hub.timers.running() && timerCancelHit_.contains(lx, ly)) timerReset();
                handled = true;
            }
            if (timerPausePressed_) {
                timerPausePressed_ = false;
                if (hub.timers.running() && timerPauseHit_.contains(lx, ly)) hub.timers.toggleStart();
                handled = true;
            }
            return handled;
        }
    }

    if (panelName == "clipboard") {
        if (!pressed) return false;
        if (clipClearBtn_.contains(lx, ly)) {
            hub.clipboard.wipe();
            clipSelected_ = 0;
            clipScrollPx_ = 0.0f;
            return true;
        }
        for (const auto& rh : clipRowHits_) {
            if (rh.delRect.contains(lx, ly)) {
                hub.clipboard.removeEntry(rh.id);
                return true;
            }
            if (rh.rowRect.contains(lx, ly)) {
                std::string copyId = rh.id;
                if (onRequestCollapse) onRequestCollapse();
                hub.clipboard.copyEntry(copyId);
                return true;
            }
        }
        return false;
    }

    return false;
}

bool PanelManager::p0Wheel(const std::string& panelName, float deltaY) {
    const auto& T = Theme::instance();
    auto& hub = ServiceHub::instance();

    if (panelName == "calendar") {
        calShiftMonth(deltaY > 0.0f ? -1 : 1);
        return true;
    }

    if (panelName == "timer") {
        int delta = (deltaY > 0.0f) ? 60 : -60;
        if (!hub.timers.running()) {
            hub.timers.setPreset(std::clamp(hub.timers.totalSec() + delta, 60, 7200));
        } else {
            hub.timers.addSeconds(delta);
        }
        return true;
    }

    if (panelName == "clipboard") {
        float stepPx = T.pxf(48);
        clipScrollPx_ = std::max(0.0f, clipScrollPx_ + (deltaY > 0.0f ? -stepPx : stepPx));
        return true;
    }

    return false;
}

bool PanelManager::p0KeyPress(const std::string& panelName, uint32_t keysym, uint32_t modifiers,
                              const std::string& utf8) {
    auto& hub = ServiceHub::instance();

    if (panelName == "calendar") {
        if (keysym == XKB_KEY_Left) { calShiftMonth(-1); return true; }
        if (keysym == XKB_KEY_Right) { calShiftMonth(1); return true; }
        if (keysym == XKB_KEY_Up) { calShiftMonth(-12); return true; }
        if (keysym == XKB_KEY_Down) { calShiftMonth(12); return true; }
        if (keysym == XKB_KEY_t || keysym == XKB_KEY_T || keysym == XKB_KEY_Home ||
            utf8 == "t" || utf8 == "T" || utf8 == "е" || utf8 == "Е") {
            calResetToday();
            return true;
        }
        return false;
    }

    if (panelName == "power") {
        if (keysym == XKB_KEY_l || keysym == XKB_KEY_L || utf8 == "l" || utf8 == "L" || utf8 == "д" || utf8 == "Д") {
            powerTrigger(0);
            return true;
        }
        if (keysym == XKB_KEY_s || keysym == XKB_KEY_S || utf8 == "s" || utf8 == "S" || utf8 == "ы" || utf8 == "Ы") {
            powerTrigger(1);
            return true;
        }
        if (keysym == XKB_KEY_e || keysym == XKB_KEY_E || utf8 == "e" || utf8 == "E" || utf8 == "у" || utf8 == "У") {
            powerTrigger(2);
            return true;
        }
        if (keysym == XKB_KEY_r || keysym == XKB_KEY_R || utf8 == "r" || utf8 == "R" || utf8 == "к" || utf8 == "К") {
            powerTrigger(3);
            return true;
        }
        if (keysym == XKB_KEY_p || keysym == XKB_KEY_P || utf8 == "p" || utf8 == "P" || utf8 == "з" || utf8 == "З") {
            powerTrigger(4);
            return true;
        }
        return false;
    }

    if (panelName == "timer") {
        // Wayland xkb Shift modifier is bit 0 (1 << 0)
        int step = (modifiers & 1u) ? 300 : 60;
        if (keysym == XKB_KEY_space || keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
            timerToggle();
            return true;
        }
        if (keysym == XKB_KEY_r || keysym == XKB_KEY_R || utf8 == "r" || utf8 == "R" ||
            utf8 == "к" || utf8 == "К" ||
            (hub.timers.running() && (keysym == XKB_KEY_x || keysym == XKB_KEY_X || utf8 == "ч" || utf8 == "Ч"))) {
            timerReset();
            return true;
        }
        if (keysym == XKB_KEY_Right || keysym == XKB_KEY_Up || keysym == XKB_KEY_plus ||
            keysym == XKB_KEY_equal || keysym == XKB_KEY_KP_Add) {
            if (!hub.timers.running()) {
                hub.timers.setPreset(std::min(7200, hub.timers.totalSec() + step));
            } else {
                hub.timers.addSeconds(step);
            }
            return true;
        }
        if (keysym == XKB_KEY_Left || keysym == XKB_KEY_Down || keysym == XKB_KEY_minus ||
            keysym == XKB_KEY_KP_Subtract) {
            if (!hub.timers.running()) {
                hub.timers.setPreset(std::max(60, hub.timers.totalSec() - step));
            } else {
                hub.timers.addSeconds(-step);
            }
            return true;
        }
        return false;
    }

    if (panelName == "clipboard") {
        auto res = hub.clipboard.search(clipQuery_);

        if (keysym == XKB_KEY_BackSpace) {
            if (!clipQuery_.empty()) {
                clipQuery_ = popUtf8CharLocal(clipQuery_);
                clipSelected_ = 0;
                clipScrollPx_ = 0.0f;
                caret_.resetBlink();
            }
            return true;
        }
        if (keysym == XKB_KEY_Down) {
            clipMoveSelection(1);
            return true;
        }
        if (keysym == XKB_KEY_Up) {
            clipMoveSelection(-1);
            return true;
        }
        if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
            if (!res.empty() && clipSelected_ >= 0 && clipSelected_ < static_cast<int>(res.size())) {
                std::string copyId = res[static_cast<size_t>(clipSelected_)]->id;
                if (onRequestCollapse) onRequestCollapse();
                hub.clipboard.copyEntry(copyId);
            }
            return true;
        }
        if (keysym == XKB_KEY_Delete && clipQuery_.empty()) {
            if (!res.empty() && clipSelected_ >= 0 && clipSelected_ < static_cast<int>(res.size())) {
                std::string delId = res[static_cast<size_t>(clipSelected_)]->id;
                hub.clipboard.removeEntry(delId);
            }
            return true;
        }
        if (!utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20) {
            clipQuery_ += utf8;
            clipSelected_ = 0;
            clipScrollPx_ = 0.0f;
            caret_.resetBlink();
            return true;
        }
        return false;
    }

    return false;
}

} // namespace dn
