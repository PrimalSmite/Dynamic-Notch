#include "IslandWindow.hpp"
#include "IslandWindowHelpers.hpp"

#include <cmath>
#include <cstdio>
#include <linux/input-event-codes.h>

namespace dn {

using namespace island_detail;

void IslandWindow::showOsd(const std::string& kind, int impulseDir) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    if (mode() == "dashboard" || mode() == "panel") return;
    if (hub.hyprland.isGameActiveOnMonitor(monitorName_) &&
        T.hideInGames && !T.showOsdInGames) {
        return;
    }

    osd_ = kind;
    lastOsd_ = kind;
    osdAnimPhaseMs_ = 0.0;

    if (kind == "call") {
        osdTimerMs_ = hub.calls.ringing() ? 0.0 : 5000.0;
    } else if (kind == "rec_countdown") {
        osdTimerMs_ = 0.0;
        int tot = std::max(1, hub.recorder.countdownTotal());
        int left = hub.recorder.countdownLeft();
        lastRecCountdownLeft_ = left;
        recCountdownRing_.snap(std::clamp(static_cast<double>(left) / static_cast<double>(tot), 0.0, 1.0));
        osdIconPop_.restartFrom(1.45, 1.0);
    } else if (kind == "layout") {
        osdTimerMs_ = T.layoutOsdMs;
    } else if (kind == "dnd") {
        osdTimerMs_ = T.instantOsdMs;
        dndIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "mic") {
        osdTimerMs_ = T.instantOsdMs;
        micIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "caps" || kind == "mode" || kind == "clipboard" || kind == "submap" || kind == "rec_start") {
        osdTimerMs_ = T.instantOsdMs;
        osdIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "sink") {
        osdTimerMs_ = T.sinkOsdMs;
        osdIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "cpu_profile") {
        osdTimerMs_ = T.cpuProfileOsdMs;
        osdIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "device") {
        osdTimerMs_ = (hub.lastDevice.connected && !hub.lastDevice.openIcon.empty()) ? T.deviceOpenOsdMs : T.deviceOsdMs;
        osdIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "screenshot") {
        osdTimerMs_ = T.screenshotOsdMs;
        osdIconPop_.restartFrom(0.72, 1.0);
    } else if (kind == "rec_saved") {
        osdTimerMs_ = T.recSavedOsdMs;
        osdIconPop_.restartFrom(0.55, 1.0);
    } else if (kind == "timer_done") {
        osdTimerMs_ = T.timerDoneOsdMs;
    } else if (kind == "track") {
        osdTimerMs_ = hub.trackPending ? (T.trackOsdMs + 800.0) : T.trackOsdMs;
        if (hub.trackSwipeSeq != seenTrackSwipeSeq_) {
            seenTrackSwipeSeq_ = hub.trackSwipeSeq;
            int dir = (hub.trackSwipeDir != 0) ? hub.trackSwipeDir : 1;
            float dist = T.pxf(56);
            bool hasOut = !hub.prevTrackTitle.empty() || hub.prevTrackSkeleton;
            trackOutX_.restart(0.0, -dir * dist, 260.0, EasingType::OutCubic);
            trackOutOp_.restart(hasOut ? 1.0 : 0.0, 0.0, 200.0, EasingType::OutCubic);
            trackInX_.restart(dir * dist, 0.0, 320.0, EasingType::OutCubic);
            trackInOp_.restart(0.0, 1.0, 240.0, EasingType::OutCubic);
            trackArtScale_.restartFrom(0.82, 1.0);
        }
    } else if (kind == "notif") {
        osdTimerMs_ = T.notifMs;
    } else {
        osdTimerMs_ = T.osdMs;
    }

    if (kind == "volume" && impulseDir != 0) {
        triggerVolOvershoot(impulseDir);
    } else if (kind == "track" && impulseDir != 0) {
        triggerImpulse(static_cast<float>(impulseDir) * T.pxf(6), T.pxf(10), 0.0f);
    } else if (kind == "device") {
        triggerImpulse(0.0f, T.pxf(10), 0.0f);
    } else if (kind == "cpu_profile") {
        triggerImpulse(0.0f, T.pxf(8), 0.0f);
    } else {
        triggerImpulse(0.0f, T.pxf(12), T.pxf(1));
    }
}

void IslandWindow::cancelOsd(const std::string& kind) {
    if (osd_ == kind) {
        osd_.clear();
        osdTimerMs_ = 0.0;
    }
}

void IslandWindow::computeAmbientGlow(Color& outColor, float& outOpacity, bool& outBreathing) const {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    std::string m = mode();

    outColor = Color(0, 0, 0, 0);
    outOpacity = 0.0f;
    outBreathing = false;

    if (!T.liveAmbientGlow || isNotchHidden() || (m != "compact" && m != "osd")) {
        return;
    }

    float osdOp = T.glowOpacityOsd;
    float cmpOp = T.glowOpacityCompact;

    if (m == "osd") {
        if (lastOsd_ == "call") {
            outColor = (hub.calls.inCall() && hub.calls.muted()) ? Theme::red : Theme::green;
            outOpacity = std::min(1.0f, osdOp + 0.08f);
            outBreathing = hub.calls.ringing();
            return;
        }
        if (lastOsd_ == "timer_done") {
            outColor = Theme::orange;
            outOpacity = std::min(1.0f, osdOp + 0.08f);
            outBreathing = true;
            return;
        }
        if (lastOsd_ == "screenshot") {
            outColor = Theme::mint;
            outOpacity = osdOp;
            return;
        }
        if (lastOsd_ == "device") {
            outColor = hub.lastDevice.connected ? Theme::mint : Theme::red;
            outOpacity = osdOp;
            return;
        }
        if (lastOsd_ == "cpu_profile") {
            outColor = CpuProfileService::colorForKey(hub.lastCpuProfileKey);
            outOpacity = osdOp;
            return;
        }
        if (lastOsd_ == "rec_countdown" || lastOsd_ == "rec_start") {
            outColor = Theme::red;
            outOpacity = std::min(1.0f, osdOp + 0.08f);
            outBreathing = true;
            return;
        }
        if (lastOsd_ == "rec_saved") {
            outColor = Color::hex(0xFF6B4A);
            outOpacity = osdOp;
            return;
        }
        if (lastOsd_ == "volume") {
            outColor = hub.audio.muted() ? Theme::alert : T.accentColor;
            outOpacity = osdOp * 0.85f;
            return;
        }
        if (lastOsd_ == "notif" || lastOsd_ == "layout" || lastOsd_ == "sink") {
            outColor = Theme::blue;
            outOpacity = osdOp;
            return;
        }
        if (lastOsd_ == "dnd") {
            outColor = hub.notifs.dnd() ? Theme::purple : Theme::mint;
            outOpacity = osdOp * 0.9f;
            return;
        }
        if (lastOsd_ == "mic") {
            outColor = hub.audio.micMuted() ? Theme::red : Theme::mint;
            outOpacity = osdOp * 0.9f;
            return;
        }
        if (lastOsd_ == "caps" || lastOsd_ == "submap") {
            outColor = Theme::orange;
            outOpacity = osdOp * 0.85f;
            return;
        }
        if (lastOsd_ == "clipboard") {
            outColor = (T.liveClipboardPreview && hub.clipboard.lastKind() == "url") ? Theme::blue : Theme::mint;
            outOpacity = osdOp * 0.85f;
            return;
        }
        if (lastOsd_ == "mode") {
            outColor = !hub.lastModeEnabled ? Theme::text2
                     : (hub.lastModeKey == "nightLight" ? Theme::orange
                     : (hub.lastModeKey == "keepAwake" ? Theme::yellow : Theme::teal));
            outOpacity = osdOp * 0.9f;
            return;
        }
        if (lastOsd_ == "track") {
            outColor = cachedTrackAccent_;
            outOpacity = osdOp;
            return;
        }
    }

    if (hub.calls.active()) {
        outColor = (hub.calls.inCall() && hub.calls.muted()) ? Theme::red : Theme::green;
        outOpacity = hub.calls.ringing() ? std::min(1.0f, osdOp + 0.08f) : std::min(1.0f, cmpOp * 1.25f);
        outBreathing = hub.calls.ringing();
        return;
    }
    if (hub.timers.running() && hub.timers.mode() == "timer" && hub.timers.remainSec() <= 10) {
        outColor = Theme::orange;
        outOpacity = std::min(1.0f, osdOp + 0.08f);
        outBreathing = true;
        return;
    }
    if (hub.recorder.recording() || hub.recorder.counting()) {
        outColor = Theme::red;
        outOpacity = std::min(1.0f, osdOp + 0.08f);
        outBreathing = true;
        return;
    }
    if (T.liveThermalAlert && hub.sysInfo.thermalAlert()) {
        outColor = Theme::red;
        outOpacity = cmpOp * 1.3f;
        return;
    }
    if (hub.audio.micInUse() && !hub.audio.micMuted()) {
        outColor = Theme::orange;
        outOpacity = osdOp;
        outBreathing = true;
        return;
    }
    if (hub.media.hasPlayer() && hub.media.playing()) {
        outColor = cachedTrackAccent_;
        outOpacity = cmpOp;
        return;
    }
    if (hub.notifs.unread() > 0 && !hub.notifs.dnd()) {
        outColor = Theme::blue;
        outOpacity = cmpOp;
    }
}

void IslandWindow::renderOsdView(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float bw, float bh) {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    float op = osdMorph_.opacity();
    float sc = osdMorph_.scale();
    float oy = osdMorph_.offsetY();

    osdBtn1Hit_ = Rect{};
    osdBtn2Hit_ = Rect{};
    osdBtn3Hit_ = Rect{};

    gl.pushTransform(0.0f, oy, sc, sc, bw * 0.5f, bh * 0.5f, op);

    auto drawPillBtn = [&](Rect& hitOut, int btnIdx, float x, float cy2, const std::string& lbl,
                           const Color& txtCol, float hOverride = 0.0f) -> float {
        TextStyle bSt{T.fontFamily, T.px(11), FontWeight::Bold};
        int tw = 0, th = 0;
        tr.measureText(lbl, bSt, tw, th);
        float ph = (hOverride > 0.0f) ? hOverride : T.pxf(22);
        float pw = static_cast<float>(tw) + T.pxf(12);
        float py = cy2 - ph * 0.5f;
        hitOut = Rect{x, py, pw, ph};
        bool hov = (hoveredOsdBtn_ == btnIdx);
        gl.drawRoundedRect(x, py, pw, ph, ph * 0.5f,
                           Color::rgba(1, 1, 1, hov ? 0.18f : 0.09f));
        tr.drawTextCentered(gl, lbl, x + pw * 0.5f, cy2, bSt, txtCol);
        return pw;
    };

    float cy = bh * 0.5f;
    if (lastOsd_ == "volume") {
        tr.drawIcon(gl, hub.audio.audioIcon(), T.pxf(22), cy, T.px(18),
                    hub.audio.muted() ? Theme::alert : Theme::text);
        float bx = T.pxf(42);
        float barW = bw - bx - T.pxf(48);
        osdVolBar_.draw(gl, bx, cy - T.pxf(3.5f), barW, T.pxf(7),
                        hub.audio.muted() ? Theme::alert : T.accentColor);
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(hub.audio.volume() * 100.0)));
        TextStyle st{T.fontFamily, T.px(12), FontWeight::Bold, true};
        tr.drawTextRightVCentered(gl, hub.audio.muted() ? "Mute" : buf, bw - T.pxf(14), cy, st,
                                  hub.audio.muted() ? Theme::alert : Theme::text2);
    } else if (lastOsd_ == "layout") {
        std::string code = hub.hyprland.kbShortCode();
        std::string name = hub.hyprland.kbLayoutName();
        auto paren = name.find('(');
        if (paren != std::string::npos) name = name.substr(0, paren);
        while (!name.empty() && name.back() == ' ') name.pop_back();

        TextStyle codeSt{T.fontFamily, T.px(13), FontWeight::Bold};
        TextStyle nameSt{T.fontFamily, T.px(12), FontWeight::Medium, false, 0, T.px(110)};
        int cw2 = 0, ch2 = 0, nw = 0, nh = 0;
        tr.measureText(code, codeSt, cw2, ch2);
        tr.measureText(name, nameSt, nw, nh);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float totalW = evenCeil(iconW + sp + static_cast<float>(cw2) + (nw > 0 ? sp + static_cast<float>(nw) : 0.0f));
        float rx = (bw - totalW) * 0.5f;

        tr.drawIcon(gl, "language", rx + iconW * 0.5f, cy, T.px(15), Theme::blue);
        rx += iconW + sp;
        tr.drawTextVCentered(gl, code, rx, cy, codeSt, Theme::text);
        if (nw > 0) {
            rx += static_cast<float>(cw2) + sp;
            tr.drawTextVCentered(gl, name, rx, cy, nameSt, Theme::text2);
        }
    } else if (lastOsd_ == "dnd") {
        bool dnd = hub.notifs.dnd();
        std::string label = dnd ? "Do Not Disturb" : "Notifications On";
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float rx = (bw - evenCeil(iconW + sp + static_cast<float>(tw))) * 0.5f;
        float isc = dndIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, dnd ? "notifications_off" : "notifications_active", 0.0f, 0.0f, T.px(15),
                    dnd ? Theme::purple : Theme::mint);
        gl.popTransform();
        tr.drawTextVCentered(gl, label, rx + iconW + sp, cy, st, Theme::text);
    } else if (lastOsd_ == "mic") {
        bool muted = hub.audio.micMuted();
        std::string label = muted ? "Mic Muted" : "Mic Live";
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float rx = (bw - evenCeil(iconW + sp + static_cast<float>(tw))) * 0.5f;
        float isc = micIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, muted ? "mic_off" : "mic", 0.0f, 0.0f, T.px(15),
                    muted ? Theme::red : Theme::mint);
        gl.popTransform();
        tr.drawTextVCentered(gl, label, rx + iconW + sp, cy, st, Theme::text);
    } else if (lastOsd_ == "caps") {
        bool on = hub.hyprland.capsLock();
        std::string label = on ? "Caps Lock ON" : "Caps Lock OFF";
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float rx = (bw - evenCeil(iconW + sp + static_cast<float>(tw))) * 0.5f;
        float isc = osdIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, "keyboard_capslock", 0.0f, 0.0f, T.px(15), on ? Theme::warn : Theme::text2);
        gl.popTransform();
        tr.drawTextVCentered(gl, label, rx + iconW + sp, cy, st, Theme::text);
    } else if (lastOsd_ == "submap") {
        std::string sub = hub.hyprland.submap();
        std::string label = "Submap: " + toUpperAscii(sub);
        int maxTW = std::max(T.px(40), static_cast<int>(targetBw_ - T.pxf(52)));
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, maxTW};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float rx = (bw - evenCeil(iconW + sp + std::min(static_cast<float>(tw), static_cast<float>(maxTW)))) * 0.5f;
        tr.drawIcon(gl, submapIconName(sub), rx + iconW * 0.5f, cy, T.px(15), Theme::orange);
        tr.drawTextVCentered(gl, label, rx + iconW + sp, cy, st, Theme::text);
    } else if (lastOsd_ == "mode") {
        std::string ico = (hub.lastModeKey == "nightLight") ? "bedtime"
                        : (hub.lastModeKey == "keepAwake" ? "coffee" : "sports_esports");
        Color col = (hub.lastModeKey == "nightLight") ? Theme::orange
                  : (hub.lastModeKey == "keepAwake" ? Theme::yellow : Theme::teal);
        std::string name = (hub.lastModeKey == "nightLight") ? "Night Light"
                         : (hub.lastModeKey == "keepAwake" ? "Keep Awake" : "Game Mode");
        std::string label = name + (hub.lastModeEnabled ? " ON" : " OFF");
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float rx = (bw - evenCeil(iconW + sp + static_cast<float>(tw))) * 0.5f;
        float isc = osdIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, ico, 0.0f, 0.0f, T.px(15), hub.lastModeEnabled ? col : Theme::text2);
        gl.popTransform();
        tr.drawTextVCentered(gl, label, rx + iconW + sp, cy, st, Theme::text);
    } else if (lastOsd_ == "clipboard") {
        bool prev = T.liveClipboardPreview;
        const auto& kind = hub.clipboard.lastKind();
        bool isColor = prev && kind == "color" && !hub.clipboard.lastColorHex().empty();
        bool isUrl = prev && kind == "url" && !hub.clipboard.lastUrl().empty();
        std::string label = !prev ? "Copied"
                          : (kind == "image" ? "Image Copied"
                          : (!hub.clipboard.lastPreview().empty() ? ("Copied · " + hub.clipboard.lastPreview()) : "Copied"));
        int maxTW = isUrl ? T.px(136) : T.px(185);
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, maxTW};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float textW = std::min(static_cast<float>(maxTW), static_cast<float>(tw));
        float openBtnW = 0.0f;
        if (isUrl) {
            int bw2 = 0, bh2 = 0;
            tr.measureText("Open", TextStyle{T.fontFamily, T.px(11), FontWeight::Bold}, bw2, bh2);
            openBtnW = static_cast<float>(bw2) + T.pxf(12);
        }
        float iconW = T.pxf(15), sp = T.pxf(8);
        float totalW = iconW + sp + textW + (isUrl ? sp + openBtnW : 0.0f);
        float rx = (bw - evenCeil(totalW)) * 0.5f;

        if (isColor) {
            float d = T.pxf(14);
            gl.drawRoundedRect(rx, cy - d * 0.5f, d, d, d * 0.5f, hub.clipboard.lastColor(),
                               1.5f, Color::rgba(1, 1, 1, 0.55f));
        } else {
            std::string ico = !prev ? "content_paste"
                            : (kind == "url" ? "link" : (kind == "image" ? "image" : "content_paste"));
            tr.drawIcon(gl, ico, rx + iconW * 0.5f, cy, T.px(15), isUrl ? Theme::blue : Theme::mint);
        }
        rx += iconW + sp;
        tr.drawTextVCentered(gl, label, rx, cy, st, Theme::text);
        if (isUrl) {
            rx += textW + sp;
            drawPillBtn(osdBtn1Hit_, 1, rx, cy, "Open", Theme::blue);
        }
    } else if (lastOsd_ == "screenshot") {
        std::string label = (hub.lastScreenshotMode == "full") ? "Screen" : "Region";
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold};
        int tw = 0, th = 0, sw = 0, sh = 0, ew = 0, eh = 0;
        tr.measureText(label, st, tw, th);
        TextStyle bSt{T.fontFamily, T.px(11), FontWeight::Bold};
        tr.measureText("Save", bSt, sw, sh);
        tr.measureText("Edit", bSt, ew, eh);
        float saveW = static_cast<float>(sw) + T.pxf(12);
        float editW = static_cast<float>(ew) + T.pxf(12);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float totalW = iconW + sp + static_cast<float>(tw) + sp + saveW + sp + editW;
        float rx = (bw - evenCeil(totalW)) * 0.5f;
        tr.drawIcon(gl, "photo_camera", rx + iconW * 0.5f, cy, T.px(15), Theme::mint);
        rx += iconW + sp;
        tr.drawTextVCentered(gl, label, rx, cy, st, Theme::text);
        rx += static_cast<float>(tw) + sp;
        rx += drawPillBtn(osdBtn1Hit_, 1, rx, cy, "Save", Theme::mint) + sp;
        drawPillBtn(osdBtn2Hit_, 2, rx, cy, "Edit", Theme::text);
    } else if (lastOsd_ == "timer_done") {
        std::string label = "Time's up!";
        TextStyle st{T.fontFamily, T.px(13), FontWeight::Bold};
        TextStyle bSt{T.fontFamily, T.px(11), FontWeight::Bold};
        int tw = 0, th = 0, w1 = 0, h1 = 0, w2 = 0, h2 = 0;
        tr.measureText(label, st, tw, th);
        tr.measureText("+1m", bSt, w1, h1);
        tr.measureText("Repeat", bSt, w2, h2);
        float bw1 = static_cast<float>(w1) + T.pxf(12);
        float bw2 = static_cast<float>(w2) + T.pxf(12);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float totalW = iconW + sp + static_cast<float>(tw) + sp + bw1 + sp + bw2;
        float rx = (bw - evenCeil(totalW)) * 0.5f;
        float shake = std::sin(static_cast<float>(osdAnimPhaseMs_ / 55.0)) * T.pxf(1.5f);
        tr.drawIcon(gl, "alarm", rx + iconW * 0.5f + shake, cy, T.px(15), Theme::orange);
        rx += iconW + sp;
        tr.drawTextVCentered(gl, label, rx, cy, st, Theme::text);
        rx += static_cast<float>(tw) + sp;
        rx += drawPillBtn(osdBtn1Hit_, 1, rx, cy, "+1m", Theme::orange) + sp;
        drawPillBtn(osdBtn2Hit_, 2, rx, cy, "Repeat", Theme::text);
    } else if (lastOsd_ == "cpu_profile") {
        Color pCol = CpuProfileService::colorForKey(hub.lastCpuProfileKey);
        std::string label = hub.lastCpuProfileLabel.empty() ? "Balanced" : hub.lastCpuProfileLabel;
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float barsW = 3.0f * T.pxf(10) + 2.0f * T.pxf(3);
        float totalW = iconW + sp + static_cast<float>(tw) + sp + barsW;
        float rx = (bw - evenCeil(totalW)) * 0.5f;
        float isc = osdIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, hub.lastCpuProfileIcon.empty() ? "balance" : hub.lastCpuProfileIcon,
                    0.0f, 0.0f, T.px(15), pCol);
        gl.popTransform();
        rx += iconW + sp;
        tr.drawTextVCentered(gl, label, rx, cy, st, Theme::text);
        rx += static_cast<float>(tw) + sp;
        for (int i = 0; i < 3; ++i) {
            gl.drawRoundedRect(rx + i * T.pxf(13), cy - T.pxf(1.5f), T.pxf(10), T.pxf(3), T.pxf(1.5f),
                               (i <= hub.lastCpuProfileTier) ? pCol : Theme::track);
        }
    } else if (lastOsd_ == "device") {
        bool conn = hub.lastDevice.connected;
        bool hasOpen = conn && !hub.lastDevice.openIcon.empty();
        std::string name = hub.lastDevice.name.empty() ? "Device" : hub.lastDevice.name;
        std::string status = conn ? "Connected" : "Disconnected";
        Color col = conn ? Theme::mint : Theme::red;
        TextStyle nSt{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, T.px(130)};
        TextStyle sSt{T.fontFamily, T.px(11), FontWeight::Bold};
        int nw = 0, nh = 0, sw = 0, sh = 0;
        tr.measureText(name, nSt, nw, nh);
        tr.measureText(status, sSt, sw, sh);
        float nameW = std::min(T.pxf(130), static_cast<float>(nw));
        float badgeW = static_cast<float>(sw) + T.pxf(12);
        float openW = hasOpen ? T.pxf(22) : 0.0f;
        float iconW = T.pxf(15), sp = T.pxf(7);
        float totalW = iconW + sp + nameW + sp + badgeW + (hasOpen ? sp + openW : 0.0f);
        float rx = (bw - evenCeil(totalW)) * 0.5f;

        float isc = osdIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, hub.lastDevice.icon.empty() ? "usb" : hub.lastDevice.icon, 0.0f, 0.0f, T.px(15), col);
        gl.popTransform();
        rx += iconW + sp;
        tr.drawTextVCentered(gl, name, rx, cy, nSt, Theme::text);
        rx += nameW + sp;
        float bh2 = T.pxf(20);
        gl.drawRoundedRect(rx, cy - bh2 * 0.5f, badgeW, bh2, bh2 * 0.5f, col.withAlpha(0.16f));
        tr.drawTextCentered(gl, status, rx + badgeW * 0.5f, cy, sSt, col);
        if (hasOpen) {
            rx += badgeW + sp;
            osdBtn1Hit_ = Rect{rx, cy - openW * 0.5f, openW, openW};
            gl.drawRoundedRect(rx, cy - openW * 0.5f, openW, openW, openW * 0.5f,
                               Color::rgba(1, 1, 1, hoveredOsdBtn_ == 1 ? 0.22f : 0.12f));
            tr.drawIcon(gl, hub.lastDevice.openIcon, rx + openW * 0.5f, cy, T.px(13), Theme::text);
        }
    } else if (lastOsd_ == "rec_countdown") {
        int left = hub.recorder.countdownLeft();
        float prog = recCountdownRing_.valuef();
        std::string lbl = "Recording";
        std::string numStr = std::to_string(left);
        TextStyle lSt{T.fontFamily, T.px(13), FontWeight::DemiBold};
        TextStyle nSt{T.fontFamily, T.px(15), FontWeight::Bold, true};
        int lw = 0, lh = 0, nw = 0, nh = 0;
        tr.measureText(lbl, lSt, lw, lh);
        tr.measureText(numStr, nSt, nw, nh);
        float ringD = T.pxf(20), sp = T.pxf(10);
        float totalW = ringD + sp + static_cast<float>(lw) + sp + static_cast<float>(nw);
        float rx = (bw - evenCeil(totalW)) * 0.5f;
        drawProgressRing(gl, rx + ringD * 0.5f, cy, ringD * 0.5f, T.pxf(2.5f),
                         prog, Theme::text, Color::rgba(1, 1, 1, 0.22f), false);
        rx += ringD + sp;
        tr.drawTextVCentered(gl, lbl, rx, cy, lSt, Theme::text);
        rx += static_cast<float>(lw) + sp;
        float nsc = osdIconPop_.valuef();
        gl.pushTransform(rx + nw * 0.5f, cy, nsc, nsc, 0.0f, 0.0f);
        tr.drawTextCentered(gl, numStr, 0.0f, 0.0f, nSt, Theme::text);
        gl.popTransform();
    } else if (lastOsd_ == "rec_start") {
        std::string el = hub.recorder.elapsedText();
        TextStyle rSt{T.fontFamily, T.px(13), FontWeight::Bold};
        TextStyle eSt{T.fontFamily, T.px(13), FontWeight::DemiBold, true};
        int rw = 0, rh = 0, ew = 0, eh = 0;
        tr.measureText("REC", rSt, rw, rh);
        tr.measureText(el, eSt, ew, eh);
        float dotW = T.pxf(14), sp = T.pxf(9);
        float totalW = dotW + sp + static_cast<float>(rw) + sp + static_cast<float>(ew);
        float rx = (bw - evenCeil(totalW)) * 0.5f;
        float t = std::clamp(static_cast<float>(osdAnimPhaseMs_ / 700.0), 0.0f, 1.0f);
        float halo = T.pxf(14) * (0.6f + 1.4f * t);
        gl.drawRoundedRect(rx + dotW * 0.5f - halo * 0.5f, cy - halo * 0.5f, halo, halo, halo * 0.5f,
                           Theme::red.withAlpha(0.5f * (1.0f - t)));
        float d = T.pxf(8);
        gl.drawRoundedRect(rx + dotW * 0.5f - d * 0.5f, cy - d * 0.5f, d, d, d * 0.5f, Theme::red);
        rx += dotW + sp;
        tr.drawTextVCentered(gl, "REC", rx, cy, rSt, Theme::red);
        rx += static_cast<float>(rw) + sp;
        tr.drawTextVCentered(gl, el, rx, cy, eSt, Theme::text);
    } else if (lastOsd_ == "rec_saved") {
        Color coral = Color::hex(0xFF6B4A);
        float lx = T.pxf(18);
        float btnS = T.pxf(32);
        float dirX = bw - T.pxf(16) - btnS;
        float playX = dirX - T.pxf(8) - btnS;

        float dotS = T.pxf(9) * osdIconPop_.valuef();
        gl.drawRoundedRect(lx + T.pxf(4.5f) - dotS * 0.5f, cy - T.pxf(10) - dotS * 0.5f,
                           dotS, dotS, dotS * 0.5f, coral);
        TextStyle dSt{T.fontFamily, T.px(13), FontWeight::Bold, true};
        tr.drawTextVCentered(gl, hub.lastSavedRecDur, lx + T.pxf(16), cy - T.pxf(10), dSt, coral);
        float stablePlayX = targetBw_ - T.pxf(16) - btnS - T.pxf(8) - btnS;
        int titleMaxW = std::max(T.px(40), static_cast<int>(stablePlayX - lx - T.pxf(10)));
        TextStyle tSt{T.fontFamily, T.px(14), FontWeight::DemiBold, false, 0, titleMaxW};
        tr.drawTextVCentered(gl, "Recording Saved", lx, cy + T.pxf(11), tSt, Theme::text);

        osdBtn1Hit_ = Rect{playX, cy - btnS * 0.5f, btnS, btnS};
        gl.drawRoundedRect(playX, cy - btnS * 0.5f, btnS, btnS, btnS * 0.5f,
                           Color::rgba(1, 1, 1, hoveredOsdBtn_ == 1 ? 0.20f : 0.11f));
        tr.drawIcon(gl, "play_arrow", playX + btnS * 0.5f, cy, T.px(17), Theme::text);

        osdBtn2Hit_ = Rect{dirX, cy - btnS * 0.5f, btnS, btnS};
        gl.drawRoundedRect(dirX, cy - btnS * 0.5f, btnS, btnS, btnS * 0.5f,
                           Color::rgba(1, 1, 1, hoveredOsdBtn_ == 2 ? 0.20f : 0.11f));
        tr.drawIcon(gl, "folder_open", dirX + btnS * 0.5f, cy, T.px(16), Theme::text);
    } else if (lastOsd_ == "sink") {
        std::string label = hub.lastSinkName.empty() ? "Audio Output" : hub.lastSinkName;
        int maxTW = std::max(T.px(40), static_cast<int>(targetBw_ - T.pxf(46)));
        TextStyle st{T.fontFamily, T.px(13), FontWeight::DemiBold, false, 0, maxTW};
        int tw = 0, th = 0;
        tr.measureText(label, st, tw, th);
        float iconW = T.pxf(15), sp = T.pxf(8);
        float rx = (bw - evenCeil(iconW + sp + std::min(static_cast<float>(tw), static_cast<float>(maxTW)))) * 0.5f;
        float isc = osdIconPop_.valuef();
        gl.pushTransform(rx + iconW * 0.5f, cy, isc, isc, 0.0f, 0.0f);
        tr.drawIcon(gl, hub.lastSinkIcon, 0.0f, 0.0f, T.px(15), Theme::blue);
        gl.popTransform();
        tr.drawTextVCentered(gl, label, rx + iconW + sp, cy, st, Theme::text);
    } else if (lastOsd_ == "track") {
        float hA = trackHoverAlpha_.valuef();
        float ctrlW = T.pxf(80);
        float waveW = T.pxf(18);
        float rightW = lerpf(waveW, ctrlW, hA);
        float cardL = T.pxf(14);
        float cardR = bw - T.pxf(16) - rightW - T.pxf(10);
        float cardW = std::max(T.pxf(80), cardR - cardL);
        float stableRightW = (trackHoverAlpha_.target() > 0.5) ? ctrlW : waveW;
        float stableCardW = std::max(T.pxf(80), targetBw_ - T.pxf(16) - stableRightW - T.pxf(10) - cardL);

        auto drawTrackCard = [&](const std::string& title, const std::string& artist,
                                 const std::string& artUrl, bool skeleton, float ox, float cardOp, float artSc) {
            if (cardOp <= 0.01f) return;
            gl.pushTransform(cardL + ox, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, cardOp);
            float artS = evenCeil(T.pxf(T.trackArtSizeBase));
            gl.pushTransform(0.0f, cy - artS * 0.5f, artSc, artSc, artS * 0.5f, artS * 0.5f);
            gl.drawRoundedRect(0, 0, artS, artS, T.pxf(11), Color::rgba(1, 1, 1, 0.09f));
            if (!skeleton) {
                GLuint artTex = icons.getTexture(artUrl, T.px(96));
                if (artTex != 0) {
                    gl.drawTexture(artTex, 0, 0, artS, artS, Color(1, 1, 1, 1), T.pxf(11));
                } else {
                    tr.drawIcon(gl, "music_note", artS * 0.5f, artS * 0.5f, T.px(20), cachedTrackAccent_);
                }
            }
            gl.popTransform();

            float tx = artS + T.pxf(11);
            int maxW = std::max(20, static_cast<int>(stableCardW - tx));
            if (skeleton) {
                int skelMaxW = std::max(20, static_cast<int>(cardW - tx));
                gl.drawRoundedRect(tx, cy - T.pxf(11), std::min(static_cast<float>(skelMaxW), T.pxf(140)),
                                   T.pxf(11), T.pxf(5), Color::rgba(1, 1, 1, 0.16f));
                gl.drawRoundedRect(tx, cy + T.pxf(6), std::min(static_cast<float>(skelMaxW), T.pxf(88)),
                                   T.pxf(9), T.pxf(4.5f), Color::rgba(1, 1, 1, 0.10f));
            } else {
                TextStyle tSt{T.fontFamily, T.fpx(13.5), FontWeight::DemiBold, false, 0, maxW};
                TextStyle aSt{T.fontFamily, T.fpx(11.5), FontWeight::Regular, false, 0, maxW};
                if (artist.empty()) {
                    tr.drawTextVCentered(gl, title, tx, cy, tSt, Theme::text);
                } else {
                    tr.drawTextVCentered(gl, title, tx, cy - T.pxf(9), tSt, Theme::text);
                    tr.drawTextVCentered(gl, artist, tx, cy + T.pxf(10), aSt, Theme::text2);
                }
            }
            gl.popTransform();
        };

        gl.pushClip(cardL, 0.0f, cardW, bh, 0.0f);
        drawTrackCard(hub.prevTrackTitle, hub.prevTrackArtist, hub.prevTrackArt,
                      hub.prevTrackSkeleton, trackOutX_.valuef(), trackOutOp_.valuef(), 1.0f);
        std::string curT = hub.lastTrackTitle.empty() ? hub.media.trackTitle() : hub.lastTrackTitle;
        std::string curA = hub.lastTrackArtist.empty() ? hub.media.trackArtist() : hub.lastTrackArtist;
        std::string curArt = hub.lastTrackArt.empty() ? hub.media.artUrl() : hub.lastTrackArt;
        drawTrackCard(curT, curA, curArt, hub.trackPending,
                      trackInX_.valuef(), trackInOp_.valuef(), trackArtScale_.valuef());
        gl.popClip();

        if (1.0f - hA > 0.02f) {
            gl.pushOpacity(1.0f - hA);
            float wx = bw - T.pxf(16) - waveW;
            bool playing = hub.media.playing();
            for (int b = 0; b < 4; ++b) {
                float lvl = playing ? (hub.spectrum.available()
                                           ? hub.spectrum.level(b)
                                           : (0.24f + 0.76f * (0.5f + 0.5f * std::sin(static_cast<float>(osdAnimPhaseMs_ / 320.0) + b * 1.15f))))
                                    : 0.0f;
                float bh2 = T.pxf(3.0f) + T.pxf(13.0f) * lvl;
                gl.drawRoundedRect(wx + b * T.pxf(3.8f), cy - bh2 * 0.5f, T.pxf(2.2f), bh2,
                                   T.pxf(1.1f), playing ? cachedTrackAccent_ : Theme::text3);
            }
            gl.popTransform();
        }
        if (hA > 0.02f) {
            gl.pushOpacity(hA);
            float btnS = T.pxf(24);
            float gapB = T.pxf(4);
            float startX = bw - T.pxf(16) - (3.0f * btnS + 2.0f * gapB);
            const char* tIcons[3] = {"skip_previous", hub.media.playing() ? "pause" : "play_arrow", "skip_next"};
            Rect* hits[3] = {&osdBtn1Hit_, &osdBtn2Hit_, &osdBtn3Hit_};
            for (int i = 0; i < 3; ++i) {
                float bx = startX + i * (btnS + gapB);
                *hits[i] = Rect{bx, cy - btnS * 0.5f, btnS, btnS};
                bool hov = (hoveredOsdBtn_ == (i + 1));
                gl.drawRoundedRect(bx, cy - btnS * 0.5f, btnS, btnS, btnS * 0.5f,
                                   Color::rgba(1, 1, 1, hov ? 0.16f : 0.07f));
                tr.drawIcon(gl, tIcons[i], bx + btnS * 0.5f, cy, T.px(14), Theme::text);
            }
            gl.popTransform();
        }
    } else if (lastOsd_ == "call") {
        bool ringing = hub.calls.ringing();
        bool muted = hub.calls.muted();
        float avatarS = evenCeil(T.pxf(38));
        float avatarX = T.pxf(14);
        float avatarY = cy - avatarS * 0.5f;

        if (ringing) {
            float ringS = evenCeil(T.pxf(44));
            float ringOp = 0.14f + 0.58f * (0.5f + 0.5f * std::sin(static_cast<float>(osdAnimPhaseMs_ / 750.0 * 3.14159)));
            gl.drawRoundedRect(avatarX + avatarS * 0.5f - ringS * 0.5f,
                               cy - ringS * 0.5f, ringS, ringS, ringS * 0.5f,
                               Color(0, 0, 0, 0), T.pxf(1.5f), Theme::green.withAlpha(ringOp));
        }

        gl.drawRoundedRect(avatarX, avatarY, avatarS, avatarS, avatarS * 0.5f,
                           Color::rgba(0.19f, 0.82f, 0.35f, 0.16f), 1.0f,
                           Color::rgba(0.19f, 0.82f, 0.35f, 0.36f));
        GLuint avTex = hub.calls.avatarLocalPath().empty()
            ? 0
            : icons.getTexture(hub.calls.avatarLocalPath(), T.px(76));
        if (avTex != 0) {
            gl.drawTexture(avTex, avatarX, avatarY, avatarS, avatarS, Color(1, 1, 1, 1), avatarS * 0.5f);
        } else {
            std::string initial = "?";
            if (!hub.calls.caller().empty()) {
                unsigned char c = static_cast<unsigned char>(hub.calls.caller()[0]);
                if (c < 0x80) {
                    initial = std::string(1, static_cast<char>(std::toupper(c)));
                } else {
                    // Extract first UTF-8 codepoint
                    size_t len = 1;
                    if ((c & 0xE0) == 0xC0) len = 2;
                    else if ((c & 0xF0) == 0xE0) len = 3;
                    else if ((c & 0xF8) == 0xF0) len = 4;
                    initial = hub.calls.caller().substr(0, std::min(len, hub.calls.caller().size()));
                }
            }
            TextStyle iSt{T.fontFamily, T.px(15), FontWeight::Bold};
            tr.drawTextCentered(gl, initial, avatarX + avatarS * 0.5f, cy, iSt, Theme::green);
        }

        float btnS = evenCeil(T.pxf(36));
        float btnGap = T.pxf(8);
        float btn2X = bw - T.pxf(14) - btnS;
        float btn1X = btn2X - btnGap - btnS;

        // Button 1: Decline (ringing) or Mute toggle (active)
        osdBtn1Hit_ = Rect{btn1X, cy - btnS * 0.5f, btnS, btnS};
        bool hov1 = (hoveredOsdBtn_ == 1);
        if (ringing) {
            Color bg1 = hov1 ? Color::hex(0xFF5C52) : Theme::red;
            gl.drawRoundedRect(osdBtn1Hit_.x, osdBtn1Hit_.y, btnS, btnS, btnS * 0.5f, bg1);
            tr.drawIcon(gl, "call_end", btn1X + btnS * 0.5f, cy, T.px(18), Color(1, 1, 1, 1));
        } else {
            Color bg1 = muted
                ? Color::rgba(1.0f, 0.27f, 0.23f, hov1 ? 0.36f : 0.24f)
                : Color::rgba(1.0f, 1.0f, 1.0f, hov1 ? 0.20f : 0.12f);
            gl.drawRoundedRect(osdBtn1Hit_.x, osdBtn1Hit_.y, btnS, btnS, btnS * 0.5f, bg1);
            tr.drawIcon(gl, muted ? "mic_off" : "mic", btn1X + btnS * 0.5f, cy, T.px(18),
                        muted ? Theme::red : Theme::text);
        }

        // Button 2: Accept (ringing) or Hangup (active)
        osdBtn2Hit_ = Rect{btn2X, cy - btnS * 0.5f, btnS, btnS};
        bool hov2 = (hoveredOsdBtn_ == 2);
        if (ringing) {
            Color bg2 = hov2 ? Color::hex(0x3CE065) : Theme::green;
            gl.drawRoundedRect(osdBtn2Hit_.x, osdBtn2Hit_.y, btnS, btnS, btnS * 0.5f, bg2);
            tr.drawIcon(gl, "call", btn2X + btnS * 0.5f, cy, T.px(18), Color(1, 1, 1, 1));
        } else {
            Color bg2 = hov2 ? Color::hex(0xFF5C52) : Theme::red;
            gl.drawRoundedRect(osdBtn2Hit_.x, osdBtn2Hit_.y, btnS, btnS, btnS * 0.5f, bg2);
            tr.drawIcon(gl, "call_end", btn2X + btnS * 0.5f, cy, T.px(18), Color(1, 1, 1, 1));
        }

        // Center text column
        float tx = avatarX + avatarS + T.pxf(12);
        float stableBtn1X = targetBw_ - T.pxf(14) - btnS - btnGap - btnS;
        int maxW = std::max(20, static_cast<int>(stableBtn1X - T.pxf(10) - tx));
        std::string topText;
        Color topCol;
        if (ringing) {
            topText = !hub.calls.subtitle().empty()
                ? hub.calls.subtitle()
                : (hub.calls.app() + " · Incoming call");
            topCol = Theme::text2;
        } else {
            topText = hub.calls.app() + " · " + hub.calls.elapsedText() + (muted ? " · Muted" : "");
            topCol = muted ? Theme::red : Theme::green;
        }
        gl.pushClip(tx, 0.0f, std::max(0.0f, btn1X - T.pxf(8) - tx), bh);
        TextStyle topSt{T.fontFamily, T.px(11), FontWeight::Medium, true, 0, maxW};
        tr.drawTextVCentered(gl, topText, tx, cy - T.pxf(9), topSt, topCol);

        std::string callerText = hub.calls.caller().empty() ? "Unknown" : hub.calls.caller();
        TextStyle botSt{T.fontFamily, T.px(14), FontWeight::Bold, false, 0, maxW};
        tr.drawTextVCentered(gl, callerText, tx, cy + T.pxf(9), botSt, Theme::text);
        gl.popClip();
    } else if (lastOsd_ == "notif") {
        const auto& n = hub.notifs.activePopup();
        gl.drawRoundedRect(T.pxf(12), cy - T.pxf(16), T.pxf(32), T.pxf(32), T.pxf(9), Color::rgba(1, 1, 1, 0.08f));
        GLuint nTex = n.iconPath.empty() ? 0 : icons.getTexture(n.iconPath, T.px(64));
        if (nTex == 0 && !n.pixRgba.empty()) {
            nTex = icons.getOrUploadRgba("notif:" + std::to_string(n.id) + "#" + std::to_string(n.iconRev),
                                         n.pixW, n.pixH, n.pixRgba.data());
        }
        if (nTex != 0) {
            gl.drawTexture(nTex, T.pxf(12), cy - T.pxf(16), T.pxf(32), T.pxf(32), Color(1, 1, 1, 1), T.pxf(9));
        } else {
            tr.drawIcon(gl, "notifications", T.pxf(28), cy, T.px(17), Theme::blue);
        }
        float tx = T.pxf(54);
        int maxW = std::max(T.px(40), static_cast<int>(targetBw_ - tx - T.pxf(14)));
        TextStyle sSt{T.fontFamily, T.px(12), FontWeight::Bold, false, 0, maxW};
        tr.drawTextVCentered(gl, n.summary.empty() ? n.appName : n.summary, tx, cy - T.pxf(9), sSt, Theme::text);
        TextStyle bSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, maxW};
        tr.drawTextVCentered(gl, n.body.empty() ? n.appName : n.body, tx, cy + T.pxf(10), bSt, Theme::text2);
    }

    gl.popTransform();
}

void IslandWindow::handleOsdClick(float lx, float ly, int button) {
    auto& hub = ServiceHub::instance();
    if (button == BTN_RIGHT) {
        if (lastOsd_ == "call") {
            hub.calls.minimizeIla();
            osd_.clear();
            osdTimerMs_ = 0.0;
        } else if (lastOsd_ == "cpu_profile") {
            openPanel("sysmon");
        } else {
            collapse();
        }
        return;
    }
    if (button != BTN_LEFT) return;

    if (lastOsd_ == "call") {
        if (osdBtn1Hit_.contains(lx, ly)) {
            if (hub.calls.ringing()) hub.calls.decline();
            else hub.calls.toggleMute();
            return;
        }
        if (osdBtn2Hit_.contains(lx, ly)) {
            if (hub.calls.ringing()) {
                hub.calls.accept();
                osd_.clear();
                osdTimerMs_ = 0.0;
            } else {
                hub.calls.hangup();
            }
            return;
        }
        hub.calls.focusApp();
        return;
    }

    if (lastOsd_ == "clipboard" && osdBtn1Hit_.contains(lx, ly)) {
        hub.clipboard.openLastUrl();
        collapse();
        return;
    }
    if (lastOsd_ == "screenshot") {
        if (osdBtn1Hit_.contains(lx, ly)) {
            hub.sysToggles.saveClipboardScreenshot();
            collapse();
            return;
        }
        if (osdBtn2Hit_.contains(lx, ly)) {
            hub.sysToggles.editClipboardScreenshot();
            collapse();
            return;
        }
        openPanel("clipboard");
        return;
    }
    if (lastOsd_ == "timer_done") {
        if (osdBtn1Hit_.contains(lx, ly)) {
            hub.timers.setPreset(60);
            hub.timers.toggleStart();
            collapse();
            return;
        }
        if (osdBtn2Hit_.contains(lx, ly)) {
            hub.timers.reset();
            hub.timers.toggleStart();
            collapse();
            return;
        }
        openPanel("timer");
        return;
    }
    if (lastOsd_ == "device") {
        if (osdBtn1Hit_.contains(lx, ly)) {
            hub.devices.openDevice(hub.lastDevice.kind, hub.lastDevice.id);
            collapse();
            return;
        }
        collapse();
        return;
    }
    if (lastOsd_ == "rec_saved") {
        if (osdBtn1Hit_.contains(lx, ly)) {
            hub.recorder.openLastFile();
            collapse();
            return;
        }
        if (osdBtn2Hit_.contains(lx, ly)) {
            hub.recorder.openOutDir();
            collapse();
            return;
        }
        if (!hub.lastSavedRecFile.empty()) hub.recorder.openLastFile();
        else openPanel("recorder");
        collapse();
        return;
    }
    if (lastOsd_ == "track") {
        if (osdBtn1Hit_.contains(lx, ly)) { hub.media.prevTrack(); return; }
        if (osdBtn2Hit_.contains(lx, ly)) { hub.media.togglePlay(); return; }
        if (osdBtn3Hit_.contains(lx, ly)) { hub.media.nextTrack(); return; }
        openPanel("media");
        return;
    }

    if (lastOsd_ == "notif" || lastOsd_ == "dnd") openPanel("notifications");
    else if (lastOsd_ == "volume" || lastOsd_ == "mic" || lastOsd_ == "sink") openPanel("mixer");
    else if (lastOsd_ == "clipboard") openPanel("clipboard");
    else if (lastOsd_ == "caps" || lastOsd_ == "mode") openPanel("settings");
    else if (lastOsd_ == "submap") { hub.hyprland.resetSubmap(); collapse(); }
    else if (lastOsd_ == "cpu_profile") hub.cpuProfile.cycleProfile(1);
    else if (lastOsd_ == "rec_countdown") hub.recorder.stop();
    else if (lastOsd_ == "rec_start") openPanel("recorder");
    else collapse();
}

} // namespace dn
