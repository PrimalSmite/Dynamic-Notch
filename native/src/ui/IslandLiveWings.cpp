#include "IslandWindow.hpp"
#include "IslandWindowHelpers.hpp"

#include <cmath>
#include <cstdio>
#include <linux/input-event-codes.h>

namespace dn {

using namespace island_detail;

void IslandWindow::drawProgressRing(GlRenderer& gl, float cx, float cy, float radius, float strokeW,
                                    float progress, const Color& fillCol, const Color& trackCol,
                                    bool indeterminate) {
    float startDeg = -90.0f;
    float sweepDeg = 360.0f * std::clamp(progress, 0.0f, 1.0f);
    if (indeterminate) {
        startDeg = -90.0f + static_cast<float>(std::fmod(osdAnimPhaseMs_ * 0.32, 360.0));
        sweepDeg = 115.0f;
    }
    gl.drawProgressRing(cx, cy, radius, strokeW, startDeg, sweepDeg, fillCol, trackCol);
}

float IslandWindow::measureLiveSlot(TextRenderer& tr, const std::string& kind,
                                    const std::string& part, int overflowCount) const {
    if (kind.empty()) return 0.0f;
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();

    float innerW = 0.0f;
    if (kind == "call") {
        bool ringing = hub.calls.ringing();
        if (part == "left" || part == "compact") {
            innerW = T.pxf(14);
            if (!ringing) {
                TextStyle st{T.fontFamily, T.px(12), FontWeight::Bold, true};
                int tw = 0, th = 0;
                tr.measureText(hub.calls.elapsedText(), st, tw, th);
                innerW += T.pxf(5) + static_cast<float>(tw);
            } else if (part == "compact" && !hub.calls.caller().empty()) {
                TextStyle st{T.fontFamily, T.px(11), FontWeight::Bold, false, 0, T.px(56)};
                int tw = 0, th = 0;
                tr.measureText(hub.calls.caller(), st, tw, th);
                innerW += T.pxf(5) + std::min(T.pxf(56), static_cast<float>(tw));
            }
        } else {
            if (ringing) {
                std::string nm = hub.calls.caller().empty() ? hub.calls.app() : hub.calls.caller();
                TextStyle st{T.fontFamily, T.px(11), FontWeight::Bold, false, 0, T.px(82)};
                int tw = 0, th = 0;
                tr.measureText(nm, st, tw, th);
                innerW = std::min(T.pxf(82), static_cast<float>(tw));
            } else {
                innerW = T.pxf(16);
            }
        }
    } else if (kind == "media") {
        if (part == "left" || part == "compact") {
            innerW = T.pxf(20);
        } else {
            innerW = T.pxf(18);
            if (T.liveMediaShowTitle && !hub.media.trackTitle().empty()) {
                TextStyle st{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, T.px(74)};
                int tw = 0, th = 0;
                tr.measureText(hub.media.trackTitle(), st, tw, th);
                innerW += T.pxf(5) + std::min(T.pxf(74), static_cast<float>(tw));
            }
        }
    } else if (kind == "recorder") {
        TextStyle st{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
        int tw = 0, th = 0;
        tr.measureText(hub.recorder.elapsedText(), st, tw, th);
        if (part == "left") innerW = T.pxf(12);
        else if (part == "right") innerW = static_cast<float>(tw);
        else innerW = T.pxf(11) + T.pxf(5) + static_cast<float>(tw);
    } else if (kind == "submap") {
        std::string txt = toUpperAscii(hub.hyprland.submap());
        TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
        int tw = 0, th = 0;
        tr.measureText(txt, st, tw, th);
        if (part == "left") innerW = T.pxf(15);
        else if (part == "right") innerW = static_cast<float>(tw) + T.pxf(4);
        else innerW = T.pxf(14) + T.pxf(4) + static_cast<float>(tw);
    } else if (kind == "timer") {
        if (part == "left" || part == "compact") {
            innerW = T.pxf(18);
        } else {
            TextStyle st{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
            int tw = 0, th = 0;
            tr.measureText(hub.timers.compactDisplay(), st, tw, th);
            innerW = static_cast<float>(tw);
        }
    } else if (kind == "thermal") {
        char vbuf[16];
        if (hub.sysInfo.cpuTemp() >= T.thermalTempThreshold) {
            std::snprintf(vbuf, sizeof(vbuf), "%d°", hub.sysInfo.cpuTemp());
        } else if (hub.sysInfo.highLoadAlert()) {
            std::snprintf(vbuf, sizeof(vbuf), "%d%%", static_cast<int>(std::lround(hub.sysInfo.cpu() * 100.0)));
        } else {
            std::snprintf(vbuf, sizeof(vbuf), "%d%%", static_cast<int>(std::lround(hub.sysInfo.mem() * 100.0)));
        }
        TextStyle st{T.fontFamily, T.px(11), FontWeight::DemiBold, true};
        int tw = 0, th = 0;
        tr.measureText(vbuf, st, tw, th);
        if (part == "left") innerW = T.pxf(15);
        else if (part == "right") innerW = static_cast<float>(tw);
        else innerW = T.pxf(14) + T.pxf(3) + static_cast<float>(tw);
    } else if (kind == "modes") {
        if (part == "left" || part == "compact") {
            innerW = T.pxf(15);
        } else {
            std::string lbl = hub.sysToggles.nightLight() ? (std::to_string(hub.sysToggles.nightTemp()) + "K")
                            : (hub.sysToggles.gameMode() ? "GAME" : "AWAKE");
            TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
            int tw = 0, th = 0;
            tr.measureText(lbl, st, tw, th);
            innerW = static_cast<float>(tw) + T.pxf(4);
        }
    } else if (kind == "mic") {
        if (part == "left" || part == "compact") {
            innerW = T.pxf(20);
        } else {
            std::string txt = hub.audio.micMuted() ? "MUTED" : "LIVE";
            TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
            int tw = 0, th = 0;
            tr.measureText(txt, st, tw, th);
            innerW = static_cast<float>(tw) + T.pxf(10);
        }
    } else if (kind == "muted") {
        if (part == "left" || part == "compact") {
            innerW = T.pxf(15);
        } else {
            TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
            int tw = 0, th = 0;
            tr.measureText("MUTED", st, tw, th);
            innerW = static_cast<float>(tw) + T.pxf(4);
        }
    } else if (kind == "ipc") {
        const auto& task = hub.live.ipcTask();
        if (part == "left") {
            innerW = T.pxf(16);
        } else if (task) {
            TextStyle st{T.fontFamily, T.px(11), FontWeight::DemiBold, false, 0, T.px(64)};
            int tw = 0, th = 0;
            tr.measureText(task->label, st, tw, th);
            float lw = std::min(T.pxf(64), static_cast<float>(tw));
            innerW = (part == "compact") ? (T.pxf(15) + T.pxf(5) + lw) : lw;
        }
    }

    if (overflowCount > 0) {
        innerW += T.pxf(20);
    }
    return innerW + T.pxf(8);
}

void IslandWindow::drawLiveSlot(GlRenderer& gl, TextRenderer& tr, IconCache& icons,
                                const std::string& kind, const std::string& part, int overflowCount,
                                float x, float cy, float slotW) {
    if (kind.empty()) return;
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    float contentRight = (overflowCount > 0) ? (x + slotW - T.pxf(20)) : (x + slotW);
    float contentCx = (x + contentRight) * 0.5f;

    if (kind == "call") {
        bool ringing = hub.calls.ringing();
        bool inCall = hub.calls.inCall();
        bool muted = hub.calls.muted();
        Color tint = (inCall && muted) ? Theme::red : Theme::green;
        if (part == "left" || part == "compact") {
            std::string ico = ringing ? "ring_volume" : (muted ? "mic_off" : "call");
            float icoOp = ringing
                ? (0.35f + 0.65f * (0.5f + 0.5f * std::sin(static_cast<float>(osdAnimPhaseMs_ / 650.0 * 3.14159))))
                : 1.0f;
            float icoW = T.pxf(14);
            if (!ringing) {
                std::string el = hub.calls.elapsedText();
                TextStyle st{T.fontFamily, T.px(12), FontWeight::Bold, true};
                int tw = 0, th = 0;
                tr.measureText(el, st, tw, th);
                float totalW = icoW + T.pxf(5) + static_cast<float>(tw);
                float sx = contentCx - totalW * 0.5f;
                tr.drawIcon(gl, ico, sx + icoW * 0.5f, cy, T.px(14), tint);
                tr.drawTextVCentered(gl, el, sx + icoW + T.pxf(5), cy, st, tint);
            } else if (part == "compact" && !hub.calls.caller().empty()) {
                TextStyle st{T.fontFamily, T.px(11), FontWeight::Bold, false, 0, T.px(56)};
                int tw = 0, th = 0;
                tr.measureText(hub.calls.caller(), st, tw, th);
                float cw2 = std::min(T.pxf(56), static_cast<float>(tw));
                float totalW = icoW + T.pxf(5) + cw2;
                float sx = contentCx - totalW * 0.5f;
                tr.drawIcon(gl, ico, sx + icoW * 0.5f, cy, T.px(14), tint.mulAlpha(icoOp));
                tr.drawTextVCentered(gl, hub.calls.caller(), sx + icoW + T.pxf(5), cy, st, Theme::green);
            } else {
                tr.drawIcon(gl, ico, contentCx, cy, T.px(14), tint.mulAlpha(icoOp));
            }
        } else {
            if (ringing) {
                std::string nm = hub.calls.caller().empty() ? hub.calls.app() : hub.calls.caller();
                TextStyle st{T.fontFamily, T.px(11), FontWeight::Bold, false, 0, T.px(82)};
                tr.drawTextCentered(gl, nm, contentCx, cy, st, Theme::green);
            } else {
                Color barCol = muted ? Theme::red : Theme::text;
                float barW = T.pxf(2.2f);
                float gapW = T.pxf(1.6f);
                float totalW = 4.0f * barW + 3.0f * gapW;
                float wx = contentCx - totalW * 0.5f;
                for (int b = 0; b < 4; ++b) {
                    float lvl = inCall ? hub.audio.callWaveLevel(b) : 0.0f;
                    float bh2 = T.pxf(2.5f) + (T.pxf(12.0f) - T.pxf(2.5f)) * lvl;
                    gl.drawRoundedRect(wx + b * (barW + gapW), cy - bh2 * 0.5f, barW, bh2,
                                       barW * 0.5f, barCol);
                }
            }
        }
    } else if (kind == "media") {
        if (part == "left" || part == "compact") {
            float artS = T.pxf(20);
            float sc = mediaArtScale_.valuef();
            float op = mediaArtOpacity_.valuef();
            gl.pushTransform(contentCx - artS * 0.5f, cy - artS * 0.5f, sc, sc, artS * 0.5f, artS * 0.5f, op);
            gl.drawRoundedRect(0, 0, artS, artS, T.pxf(6), Color::rgba(1, 1, 1, 0.09f));
            GLuint artTex = icons.getTexture(hub.media.artUrl(), T.px(48));
            if (artTex != 0) {
                gl.drawTexture(artTex, 0, 0, artS, artS, Color(1, 1, 1, 1), T.pxf(6));
            } else {
                tr.drawIcon(gl, "music_note", artS * 0.5f, artS * 0.5f, T.px(12), Theme::text2);
            }
            gl.popTransform();
        } else {
            bool playing = hub.media.playing();
            Color waveCol = playing ? icons.getAccentColor(hub.media.artUrl()) : Theme::text3;
            bool showTitle = T.liveMediaShowTitle && !hub.media.trackTitle().empty();
            float waveW = T.pxf(16);
            float titleW = 0.0f;
            TextStyle tSt{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, T.px(74)};
            if (showTitle) {
                int tw = 0, th = 0;
                tr.measureText(hub.media.trackTitle(), tSt, tw, th);
                titleW = std::min(T.pxf(74), static_cast<float>(tw));
            }
            float totalW = waveW + (showTitle ? T.pxf(5) + titleW : 0.0f);
            float wx = contentCx - totalW * 0.5f;
            for (int b = 0; b < 4; ++b) {
                float lvl = playing ? (hub.spectrum.available()
                                           ? hub.spectrum.level(b)
                                           : (0.28f + 0.72f * (0.5f + 0.5f * std::sin(static_cast<float>(liveWavePhaseMs_ / 340.0) + b * 1.15f))))
                                    : 0.0f;
                float minH = T.pxf(3.0f);
                float maxH = T.pxf(12.0f);
                float bh = minH + (maxH - minH) * lvl;
                gl.drawRoundedRect(wx + b * T.pxf(3.5f), cy - bh * 0.5f, T.pxf(2.0f), bh,
                                   T.pxf(1.0f), waveCol);
            }
            if (showTitle) {
                tr.drawTextVCentered(gl, hub.media.trackTitle(), wx + waveW + T.pxf(5), cy, tSt, Theme::text2);
            }
        }
    } else if (kind == "recorder") {
        std::string el = hub.recorder.elapsedText();
        TextStyle st{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
        float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(osdAnimPhaseMs_ / 650.0 * 3.14159));
        auto drawDot = [&](float dcx) {
            float halo = T.pxf(10);
            gl.drawRoundedRect(dcx - halo * 0.5f, cy - halo * 0.5f, halo, halo, halo * 0.5f,
                               Theme::red.withAlpha(0.16f + 0.22f * pulse));
            float dot = T.pxf(6);
            gl.drawRoundedRect(dcx - dot * 0.5f, cy - dot * 0.5f, dot, dot, dot * 0.5f, Theme::red);
        };
        if (part == "left") {
            drawDot(contentCx);
        } else if (part == "right") {
            tr.drawTextCentered(gl, el, contentCx, cy, st, Theme::red);
        } else {
            int tw = 0, th = 0;
            tr.measureText(el, st, tw, th);
            float totalW = T.pxf(11) + T.pxf(5) + static_cast<float>(tw);
            float sx = contentCx - totalW * 0.5f;
            drawDot(sx + T.pxf(5.5f));
            tr.drawTextVCentered(gl, el, sx + T.pxf(16), cy, st, Theme::red);
        }
    } else if (kind == "submap") {
        std::string txt = toUpperAscii(hub.hyprland.submap());
        std::string ico = submapIconName(hub.hyprland.submap());
        TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
        if (part == "left") {
            tr.drawIcon(gl, ico, contentCx, cy, T.px(13), Theme::orange);
        } else if (part == "right") {
            tr.drawTextCentered(gl, txt, contentCx, cy, st, Theme::orange);
        } else {
            int tw = 0, th = 0;
            tr.measureText(txt, st, tw, th);
            float totalW = T.pxf(13) + T.pxf(4) + static_cast<float>(tw);
            float sx = contentCx - totalW * 0.5f;
            tr.drawIcon(gl, ico, sx + T.pxf(6.5f), cy, T.px(13), Theme::orange);
            tr.drawTextVCentered(gl, txt, sx + T.pxf(17), cy, st, Theme::orange);
        }
    } else if (kind == "timer") {
        float pulseAlpha = hub.timers.paused()
            ? (0.45f + 0.55f * (0.5f + 0.5f * std::sin(static_cast<float>(osdAnimPhaseMs_ / 750.0 * 3.14159))))
            : 1.0f;
        gl.pushOpacity(pulseAlpha);
        if (part == "left" || part == "compact") {
            float r = T.pxf(7.5f);
            float prog = static_cast<float>(hub.timers.progress());
            drawProgressRing(gl, contentCx, cy, r, T.pxf(1.8f), prog,
                             Theme::orange, Theme::orange.withAlpha(0.24f), false);
            float ang = (-90.0f + (hub.timers.mode() == "stopwatch"
                        ? static_cast<float>((hub.timers.elapsedSec() % 60) * 6)
                        : prog * 360.0f)) * 0.0174532925f;
            float hx = contentCx + std::cos(ang) * T.pxf(3.8f);
            float hy = cy + std::sin(ang) * T.pxf(3.8f);
            gl.drawLineSegment(contentCx, cy, hx, hy, T.pxf(1.4f), Theme::orange);
            float cd = T.pxf(2.4f);
            gl.drawRoundedRect(contentCx - cd * 0.5f, cy - cd * 0.5f, cd, cd, cd * 0.5f, Theme::orange);
        } else {
            TextStyle st{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
            tr.drawTextCentered(gl, hub.timers.compactDisplay(), contentCx, cy, st, Theme::orange);
        }
        gl.popTransform();
    } else if (kind == "thermal") {
        bool tempHot = hub.sysInfo.cpuTemp() >= T.thermalTempThreshold;
        Color tint = hub.sysInfo.thermalCritical() ? Theme::red : Theme::warn;
        std::string ico = tempHot ? "local_fire_department" : "memory";
        char vbuf[16];
        if (tempHot) {
            std::snprintf(vbuf, sizeof(vbuf), "%d°", hub.sysInfo.cpuTemp());
        } else if (hub.sysInfo.highLoadAlert()) {
            std::snprintf(vbuf, sizeof(vbuf), "%d%%", static_cast<int>(std::lround(hub.sysInfo.cpu() * 100.0)));
        } else {
            std::snprintf(vbuf, sizeof(vbuf), "%d%%", static_cast<int>(std::lround(hub.sysInfo.mem() * 100.0)));
        }
        TextStyle st{T.fontFamily, T.px(11), FontWeight::DemiBold, true};
        if (part == "left") {
            tr.drawIcon(gl, ico, contentCx, cy, T.px(13), tint);
        } else if (part == "right") {
            tr.drawTextCentered(gl, vbuf, contentCx, cy, st, tint);
        } else {
            int tw = 0, th = 0;
            tr.measureText(vbuf, st, tw, th);
            float totalW = T.pxf(13) + T.pxf(3) + static_cast<float>(tw);
            float sx = contentCx - totalW * 0.5f;
            tr.drawIcon(gl, ico, sx + T.pxf(6.5f), cy, T.px(13), tint);
            tr.drawTextVCentered(gl, vbuf, sx + T.pxf(16), cy, st, Theme::text);
        }
    } else if (kind == "modes") {
        std::string ico = hub.sysToggles.nightLight() ? "bedtime"
                        : (hub.sysToggles.gameMode() ? "sports_esports" : "coffee");
        std::string lbl = hub.sysToggles.nightLight() ? (std::to_string(hub.sysToggles.nightTemp()) + "K")
                        : (hub.sysToggles.gameMode() ? "GAME" : "AWAKE");
        Color col = hub.sysToggles.nightLight() ? Theme::orange
                  : (hub.sysToggles.gameMode() ? Theme::teal : Theme::yellow);
        if (part == "left" || part == "compact") {
            tr.drawIcon(gl, ico, contentCx, cy, T.px(13), col);
        } else {
            TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
            tr.drawTextCentered(gl, lbl, contentCx, cy, st, col);
        }
    } else if (kind == "mic") {
        bool muted = hub.audio.micMuted();
        bool inUse = hub.audio.micInUse();
        Color tint = muted ? Theme::red : Theme::orange;
        if (part == "left" || part == "compact") {
            float s = T.pxf(20);
            gl.drawRoundedRect(contentCx - s * 0.5f, cy - s * 0.5f, s, s, s * 0.5f,
                               tint.withAlpha(0.18f), 1.0f, tint.withAlpha(0.34f));
            tr.drawIcon(gl, muted ? "mic_off" : "mic", contentCx, cy, T.px(12), tint);
            if (inUse) {
                float dot = T.pxf(5);
                gl.drawRoundedRect(contentCx + s * 0.5f - dot + 1.0f, cy - s * 0.5f - 1.0f,
                                   dot, dot, dot * 0.5f, Theme::orange, 1.0f, Theme::bg);
            }
        } else {
            std::string txt = muted ? "MUTED" : "LIVE";
            TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
            float ph = T.pxf(18);
            float pw = contentRight - x - T.pxf(6);
            gl.drawRoundedRect(contentCx - pw * 0.5f, cy - ph * 0.5f, pw, ph, ph * 0.5f,
                               tint.withAlpha(0.16f));
            tr.drawTextCentered(gl, txt, contentCx, cy, st, tint);
        }
    } else if (kind == "muted") {
        if (part == "left" || part == "compact") {
            tr.drawIcon(gl, "volume_off", contentCx, cy, T.px(13), Theme::red);
        } else {
            TextStyle st{T.fontFamily, T.px(10), FontWeight::Bold};
            tr.drawTextCentered(gl, "MUTED", contentCx, cy, st, Theme::red);
        }
    } else if (kind == "ipc") {
        const auto& task = hub.live.ipcTask();
        if (task) {
            auto drawIpcIcon = [&](float icx) {
                if (!task->done) {
                    drawProgressRing(gl, icx, cy, T.pxf(7), T.pxf(1.8f),
                                     static_cast<float>(std::max(0.0, task->progress)),
                                     Theme::text, Color::rgba(1, 1, 1, 0.22f), task->progress < 0.0);
                } else {
                    tr.drawIcon(gl, task->ok ? "check_circle" : "error", icx, cy, T.px(14),
                                task->ok ? Theme::green : Theme::red);
                }
            };
            TextStyle st{T.fontFamily, T.px(11), FontWeight::DemiBold, false, 0, T.px(64)};
            if (part == "left") {
                drawIpcIcon(contentCx);
            } else if (part == "right") {
                tr.drawTextCentered(gl, task->label, contentCx, cy, st, Theme::text2);
            } else {
                int tw = 0, th = 0;
                tr.measureText(task->label, st, tw, th);
                float lw = std::min(T.pxf(64), static_cast<float>(tw));
                float totalW = T.pxf(14) + T.pxf(5) + lw;
                float sx = contentCx - totalW * 0.5f;
                drawIpcIcon(sx + T.pxf(7));
                tr.drawTextVCentered(gl, task->label, sx + T.pxf(19), cy, st, Theme::text2);
            }
        }
    }

    if (overflowCount > 0) {
        char ob[16];
        std::snprintf(ob, sizeof(ob), "+%d", overflowCount);
        TextStyle oSt{T.fontFamily, T.px(10), FontWeight::DemiBold, true};
        float ox = x + slotW - T.pxf(10);
        tr.drawTextCentered(gl, ob, ox, cy, oSt, Theme::text3);
    }
}

void IslandWindow::handleWingClick(const std::string& kind, int button) {
    if (kind.empty()) return;
    auto& hub = ServiceHub::instance();
    if (button == BTN_LEFT) {
        if (kind == "call") hub.calls.expandIla();
        else if (kind == "submap") hub.hyprland.resetSubmap();
        else if (kind == "recorder") openPanel("recorder");
        else if (kind == "timer") openPanel("timer");
        else if (kind == "media") openPanel("media");
        else if (kind == "mic" || kind == "muted") openPanel("mixer");
        else if (kind == "thermal" || kind == "ipc") openPanel("sysmon");
        else if (kind == "modes") openPanel("settings");
    } else if (button == BTN_RIGHT) {
        if (kind == "call") hub.calls.toggleMute();
        else if (kind == "submap") hub.hyprland.resetSubmap();
        else if (kind == "recorder") hub.recorder.stop();
        else if (kind == "timer") hub.timers.toggleStart();
        else if (kind == "media") hub.media.togglePlay();
        else if (kind == "mic") hub.audio.toggleMicMute();
        else if (kind == "muted") hub.audio.toggleMute();
        else if (kind == "modes") {
            if (hub.sysToggles.nightLight()) hub.sysToggles.toggleNightLight();
            else if (hub.sysToggles.gameMode()) hub.sysToggles.toggleGameMode();
            else if (hub.sysToggles.keepAwake()) hub.sysToggles.toggleKeepAwake();
        } else if (kind == "ipc") hub.live.clearTask("");
    } else if (button == BTN_MIDDLE) {
        if (kind == "call") hub.calls.focusApp();
        else if (kind == "media") hub.media.nextTrack();
        else if (kind == "timer") {
            if (hub.timers.mode() == "stopwatch") hub.timers.addLap();
            else hub.timers.reset();
        }
    }
}

} // namespace dn
