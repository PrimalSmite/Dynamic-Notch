#include "Panels.hpp"
#include "../core/ProcessUtil.hpp"
#include "../services/ServiceHub.hpp"

#include <algorithm>
#include <cairo/cairo.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace dn {

namespace {

std::string popUtf8CharP1(const std::string& s) {
    if (s.empty()) return s;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return s.substr(0, i);
}

std::string baseName(const std::string& path) {
    auto slash = path.rfind('/');
    return (slash != std::string::npos && slash + 1 < path.size()) ? path.substr(slash + 1) : path;
}

std::string shortHomePath(const std::string& path) {
    const char* h = std::getenv("HOME");
    if (!h || !*h) return path;
    std::string home(h);
    if (path.rfind(home, 0) == 0) return "~" + path.substr(home.size());
    return path;
}

constexpr int kCountdownOptions[4] = {0, 3, 5, 10};
constexpr const char* kCountdownLabels[4] = {"Off", "3s", "5s", "10s"};

constexpr int kQualityBitrates[4] = {8000, 16000, 30000, 50000};
constexpr const char* kQualityLabels[4] = {"Low", "Med", "High", "Max"};

int nearestQualityIdx(int kbps) {
    int best = 2;
    int bestDiff = std::abs(kbps - kQualityBitrates[2]);
    for (int i = 0; i < 4; ++i) {
        int d = std::abs(kbps - kQualityBitrates[i]);
        if (d < bestDiff) { bestDiff = d; best = i; }
    }
    return best;
}

constexpr float kRecWaveProfile[17] = {
    0.36f, 0.62f, 0.48f, 0.78f, 0.52f, 0.68f, 0.54f, 0.96f,
    0.46f, 0.72f, 0.50f, 0.84f, 0.44f, 0.66f, 0.42f, 0.58f, 0.34f
};

void drawStatTile(GlRenderer& gl, TextRenderer& tr, float x, float y, float w, float h,
                  const std::string& icon, const std::string& label, const std::string& value,
                  double level, const Color& tint) {
    const auto& T = Theme::instance();
    gl.drawRoundedRect(x, y, w, h, T.pxf(18), Theme::card);

    float pad = T.pxf(12);
    float ix = x + pad;
    float iy = y + pad;
    float innerW = w - pad * 2.0f;

    // Header row: icon + label + value on right
    float rowCy = iy + T.pxf(10);
    tr.drawIcon(gl, icon, ix + T.pxf(9), rowCy, T.px(18), tint);

    TextStyle valSt{T.fontFamily, T.px(13), FontWeight::Bold, true};
    int vw = 0, vh = 0;
    tr.measureText(value, valSt, vw, vh);
    tr.drawTextVCentered(gl, value, x + w - pad - static_cast<float>(vw), rowCy, valSt, Theme::text);

    int lblMaxW = std::max(T.px(40), static_cast<int>(innerW - T.pxf(24) - static_cast<float>(vw) - T.pxf(6)));
    TextStyle lblSt{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, lblMaxW};
    tr.drawTextVCentered(gl, label, ix + T.pxf(24), rowCy, lblSt, Theme::text2);

    // Bottom progress bar (height 6, radius 3)
    float barH = T.pxf(6);
    float barY = y + h - pad - barH;
    gl.drawRoundedRect(ix, barY, innerW, barH, barH * 0.5f, Theme::controlTrack);
    float fillW = innerW * static_cast<float>(std::clamp(level, 0.0, 1.0));
    if (fillW > 1.0f) {
        gl.drawRoundedRect(ix, barY, std::max(barH, fillW), barH, barH * 0.5f, tint);
    }
}

} // namespace

void PanelManager::releaseSysmonSparkTex() {
    if (sysSparkTex_ != 0) {
        glDeleteTextures(1, &sysSparkTex_);
        sysSparkTex_ = 0;
    }
    sysSparkW_ = 0;
    sysSparkH_ = 0;
    sysSparkRev_ = 0;
    sysSparkTone_ = -1;
}

// ───────────────────────── Lifecycle & Dimensions ─────────────────────────

void PanelManager::wallSyncSelection() {
    const auto& wp = ServiceHub::instance().wallpapers;
    auto list = wp.filteredWalls(wallQuery_);
    if (list.empty()) {
        wallSelected_ = 0;
        wallScrollPos_.snap(0.0);
        return;
    }
    const std::string& cur = wp.currentWall();
    int found = -1;
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i] == cur) { found = static_cast<int>(i); break; }
    }
    if (found >= 0) {
        wallSelected_ = found;
    } else if (wallSelected_ >= static_cast<int>(list.size())) {
        wallSelected_ = static_cast<int>(list.size()) - 1;
    }
    wallScrollPos_.snap(static_cast<double>(wallSelected_));
}

void PanelManager::p1OnOpened(const std::string& panelName) {
    auto& hub = ServiceHub::instance();
    if (panelName == "sysmon") {
        hub.sysInfo.setPanelOpen(true);
    } else if (panelName == "wallpaper") {
        wallQuery_.clear();
        wallFolderHovered_ = false;
        wallPressedIdx_ = -1;
        caret_.resetBlink();
        if (hub.wallpapers.allWalls().empty() && !hub.wallpapers.scanning()) {
            hub.wallpapers.refresh();
        }
        wallSyncSelection();
    } else if (panelName == "recorder") {
        recBackHovered_ = false;
        recVfHovered_ = false;
        recTargetHovered_ = -1;
        recCdHovered_ = -1;
        recQualHovered_ = -1;
        recStartHovered_ = recStartPressed_ = false;
        recOpenHovered_ = false;
        recRecentHovered_ = -1;
        recDraggingMic_ = recDraggingDesk_ = false;
        recStartScale_.snap(1.0);
        hub.recorder.refreshRecent();
    }
}

void PanelManager::p1OnClosed(const std::string& panelName) {
    auto& hub = ServiceHub::instance();
    if (panelName == "sysmon") {
        hub.sysInfo.setPanelOpen(false);
    } else if (panelName == "recorder") {
        recDraggingMic_ = false;
        recDraggingDesk_ = false;
        recStartPressed_ = false;
    }
}

bool PanelManager::p1GetDimensions(const std::string& panelName, float& outW, float& outH) const {
    const auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();

    if (panelName == "sysmon") {
        // SysmonPanel.qml: width 420; Row1(74) + gap(8) + Row2(74) + gap(8) + Bottom(146) = 310
        outW = T.pxf(420);
        outH = T.pxf(74 + 8 + 74 + 8 + 146);
        return true;
    }

    if (panelName == "wallpaper") {
        // WallpaperPanel.qml: width 680; Top(24) + gap(12) + Carousel(124) + gap(12) + Bottom(18) = 190
        outW = T.pxf(680);
        outH = T.pxf(24 + 12 + 124 + 12 + 18);
        return true;
    }

    if (panelName == "recorder") {
        // RecorderPanel.qml + Quality row: width 380, compact 6px gaps to stay <= 460px
        outW = T.pxf(380);
        int rc = std::min<int>(2, static_cast<int>(hub.recorder.recentFiles().size()));
        float recListH = (rc == 0) ? T.pxf(24) : (rc * T.pxf(26) + (rc - 1) * T.pxf(4));
        float totalH = T.pxf(22 + 6 + 66 + 6 + 38 + 6 + 32 + 6 + 32 + 6 + 44 + 6 + 60 + 6 + 36 + 6 + 14 + 6) + recListH;
        outH = std::min(T.pxf(458), totalH);
        return true;
    }

    return false;
}

bool PanelManager::p1Update(const std::string& panelName, double dtMs) {
    bool anim = false;
    const auto& hub = ServiceHub::instance();
    const auto& T = Theme::instance();

    if (panelName == "wallpaper") {
        wallScrollPos_.setTarget(static_cast<double>(wallSelected_));
        anim |= wallScrollPos_.update(dtMs);
        anim |= caret_.update(dtMs, true);
        return anim;
    }

    if (panelName == "recorder") {
        bool rec = hub.recorder.recording();
        bool cnt = hub.recorder.counting();
        if (rec && (T.recAudioMic || T.recAudioDesktop)) {
            recWavePhase_ = std::fmod(recWavePhase_ + dtMs * 0.0038, 6.2831853);
            anim = true;
        }
        if (rec || cnt) {
            recDotPhase_ = std::fmod(recDotPhase_ + dtMs * 0.0048, 6.2831853);
            anim = true;
        }
        recStartScale_.setTarget(!hub.recorder.available() ? 1.0
                                 : (recStartPressed_ ? 0.96 : (recStartHovered_ ? 1.015 : 1.0)));
        anim |= recStartScale_.update(dtMs);
        return anim;
    }

    return false;
}

bool PanelManager::p1IsGeometryAnimating(const std::string& panelName) const {
    if (panelName == "wallpaper") return wallScrollPos_.isRunning();
    if (panelName == "recorder") return recStartScale_.isRunning();
    return false;
}

// ───────────────────────── 1. SysmonPanel ─────────────────────────

void PanelManager::drawSysmon(GlRenderer& gl, TextRenderer& tr, float w, float /*h*/) {
    const auto& T = Theme::instance();
    const auto& sys = ServiceHub::instance().sysInfo;

    float gap = T.pxf(8);
    float tileW = (w - gap) * 0.5f;
    float tileH = T.pxf(74);

    // Row 1: CPU & Memory
    {
        char cpuVal[16];
        std::snprintf(cpuVal, sizeof(cpuVal), "%d%%", static_cast<int>(std::lround(sys.cpu() * 100.0)));
        std::string cpuLbl = "CPU";
        if (sys.cpuTemp() >= 0) cpuLbl += " · " + std::to_string(sys.cpuTemp()) + "°C";
        Color cpuTint = (sys.cpu() > 0.85) ? Theme::alert : (sys.cpu() > 0.65 ? Theme::warn : Theme::controlFill);
        drawStatTile(gl, tr, 0, 0, tileW, tileH, "memory", cpuLbl, cpuVal, sys.cpu(), cpuTint);

        char memLbl[48], memVal[32];
        std::snprintf(memLbl, sizeof(memLbl), "Memory · %.0f GB", sys.memTotalGb());
        std::snprintf(memVal, sizeof(memVal), "%.1f GB", sys.memUsedGb());
        Color memTint = (sys.mem() > 0.85) ? Theme::alert : (sys.mem() > 0.75 ? Theme::warn : Theme::controlFill);
        drawStatTile(gl, tr, tileW + gap, 0, tileW, tileH, "memory_alt", memLbl, memVal, sys.mem(), memTint);
    }

    // Row 2: Disk & Network
    float row2Y = tileH + gap;
    {
        char dskVal[16];
        std::snprintf(dskVal, sizeof(dskVal), "%d%%", static_cast<int>(std::lround(sys.disk() * 100.0)));
        std::string dskLbl = "Disk / · " + (sys.diskText().empty() ? std::string("--") : sys.diskText());
        Color dskTint = (sys.disk() > 0.90) ? Theme::alert : (sys.disk() > 0.80 ? Theme::warn : Theme::controlFill);
        drawStatTile(gl, tr, 0, row2Y, tileW, tileH, "hard_drive", dskLbl, dskVal, sys.disk(), dskTint);

        // Network & Uptime card
        float nx = tileW + gap;
        gl.drawRoundedRect(nx, row2Y, tileW, tileH, T.pxf(18), Theme::card);
        float pad = T.pxf(12);
        tr.drawIcon(gl, "swap_vert", nx + pad + T.pxf(9), row2Y + pad + T.pxf(9), T.px(18), Theme::controlFill);
        std::string netHdr = "Network" + (sys.uptime().empty() ? "" : (" · " + sys.uptime()));
        TextStyle hdrSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0,
                        static_cast<int>(tileW - pad * 2.0f - T.pxf(24))};
        tr.drawTextVCentered(gl, netHdr, nx + pad + T.pxf(24), row2Y + pad + T.pxf(9), hdrSt, Theme::text2);

        TextStyle dnSt{T.fontFamily, T.px(12), FontWeight::DemiBold, true};
        TextStyle upSt{T.fontFamily, T.px(11), FontWeight::Regular, true};
        tr.drawTextVCentered(gl, "↓ " + sys.netDown(), nx + pad, row2Y + pad + T.pxf(31), dnSt, Theme::text);
        tr.drawTextVCentered(gl, "↑ " + sys.netUp(), nx + pad, row2Y + pad + T.pxf(47), upSt, Theme::text2);
    }

    // Row 3: CPU Load History (45%) + Active Processes (55%)
    float row3Y = row2Y + tileH + gap;
    float row3H = T.pxf(146);
    float colGap = T.pxf(10);
    float chartW = (w - colGap) * 0.45f;
    float procW = (w - colGap) * 0.55f;

    // Left: CPU Sparkline card
    {
        gl.drawRoundedRect(0, row3Y, chartW, row3H, T.pxf(18), Theme::card);
        float pad = T.pxf(12);
        TextStyle hdrSt{T.fontFamily, T.px(11), FontWeight::Bold};
        tr.drawTextVCentered(gl, "CPU Load History", pad, row3Y + pad + T.pxf(8), hdrSt, Theme::text2);

        const auto& hist = sys.cpuHistory();
        double yPeak = 0.0;
        for (float v : hist) yPeak = std::max(yPeak, static_cast<double>(v));
        // Auto-range Y ceiling (25% / 50% / 100%) so low-load fluctuations remain clearly visible
        double yCeil = (yPeak > 0.45) ? 1.0 : (yPeak > 0.22 ? 0.50 : 0.25);

        if (hist.size() >= 2) {
            char scBuf[16];
            std::snprintf(scBuf, sizeof(scBuf), "%d%%", static_cast<int>(std::lround(yCeil * 100.0)));
            TextStyle scSt{T.fontFamily, T.px(9), FontWeight::Bold, true};
            int sw = 0, sh = 0;
            tr.measureText(scBuf, scSt, sw, sh);
            tr.drawTextVCentered(gl, scBuf, chartW - pad - static_cast<float>(sw),
                                 row3Y + pad + T.pxf(8), scSt, Theme::text3);
        }

        float cx = pad;
        float cy = row3Y + pad + T.pxf(24);
        float cw = chartW - pad * 2.0f;
        float ch = row3H - pad * 2.0f - T.pxf(24);

        if (hist.size() < 2) {
            TextStyle sSt{T.fontFamily, T.px(11), FontWeight::Regular};
            tr.drawTextCentered(gl, "Sampling...", cx + cw * 0.5f, cy + ch * 0.5f, sSt, Theme::text3);
        } else {
            int tone = (sys.cpu() > 0.85) ? 2 : (sys.cpu() > 0.65 ? 1 : 0);
            int reqW = std::max(8, static_cast<int>(std::round(cw * 2.0f)));
            int reqH = std::max(8, static_cast<int>(std::round(ch * 2.0f)));

            if (!sysSparkTex_ || sysSparkW_ != reqW || sysSparkH_ != reqH ||
                sysSparkRev_ != sys.historyRevision() || sysSparkTone_ != tone) {
                cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, reqW, reqH);
                cairo_t* cr = cairo_create(surf);
                cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
                cairo_paint(cr);
                cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
                cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);

                double dw = static_cast<double>(reqW);
                double dh = static_cast<double>(reqH);
                double padY = 8.0;
                double usableH = std::max(4.0, dh - padY * 2.0);

                // Subtle horizontal reference grid lines (25%, 50%, 75%)
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.05);
                cairo_set_line_width(cr, 1.0);
                for (int g = 1; g <= 3; ++g) {
                    double gy = padY + usableH * (static_cast<double>(g) / 4.0);
                    cairo_move_to(cr, 0.0, gy);
                    cairo_line_to(cr, dw, gy);
                }
                cairo_stroke(cr);

                // Build smooth curve points (only genuine samples, auto-scaled to yCeil)
                auto ptX = [&](size_t i) {
                    return (static_cast<double>(i) / static_cast<double>(hist.size() - 1)) * dw;
                };
                auto ptY = [&](size_t i) {
                    double v = std::clamp(static_cast<double>(hist[i]) / yCeil, 0.03, 1.0);
                    return dh - padY - v * usableH;
                };

                // Area fill under curve
                cairo_new_path(cr);
                cairo_move_to(cr, ptX(0), ptY(0));
                for (size_t i = 1; i < hist.size(); ++i) {
                    double x0 = ptX(i - 1), y0 = ptY(i - 1);
                    double x1 = ptX(i), y1 = ptY(i);
                    double mx = (x0 + x1) * 0.5;
                    cairo_curve_to(cr, mx, y0, mx, y1, x1, y1);
                }
                cairo_line_to(cr, dw, dh);
                cairo_line_to(cr, 0.0, dh);
                cairo_close_path(cr);

                cairo_pattern_t* grad = cairo_pattern_create_linear(0, 0, 0, dh);
                if (tone == 2) {
                    cairo_pattern_add_color_stop_rgba(grad, 0.0, 1.0, 0.27, 0.23, 0.28);
                    cairo_pattern_add_color_stop_rgba(grad, 1.0, 1.0, 0.27, 0.23, 0.02);
                } else if (tone == 1) {
                    cairo_pattern_add_color_stop_rgba(grad, 0.0, 1.0, 0.62, 0.04, 0.24);
                    cairo_pattern_add_color_stop_rgba(grad, 1.0, 1.0, 0.62, 0.04, 0.02);
                } else {
                    cairo_pattern_add_color_stop_rgba(grad, 0.0, 1.0, 1.0, 1.0, 0.16);
                    cairo_pattern_add_color_stop_rgba(grad, 1.0, 1.0, 1.0, 1.0, 0.01);
                }
                cairo_set_source(cr, grad);
                cairo_fill(cr);
                cairo_pattern_destroy(grad);

                // Crisp 2px stroke (4px at 2x)
                cairo_new_path(cr);
                cairo_move_to(cr, ptX(0), ptY(0));
                for (size_t i = 1; i < hist.size(); ++i) {
                    double x0 = ptX(i - 1), y0 = ptY(i - 1);
                    double x1 = ptX(i), y1 = ptY(i);
                    double mx = (x0 + x1) * 0.5;
                    cairo_curve_to(cr, mx, y0, mx, y1, x1, y1);
                }
                if (tone == 2) cairo_set_source_rgba(cr, 1.0, 0.27, 0.23, 0.95);
                else if (tone == 1) cairo_set_source_rgba(cr, 1.0, 0.62, 0.04, 0.95);
                else cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.88);
                cairo_set_line_width(cr, 3.6);
                cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
                cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
                cairo_stroke(cr);

                cairo_destroy(cr);
                sysSparkTex_ = TextRenderer::uploadCairoSurface(surf, sysSparkTex_);
                cairo_surface_destroy(surf);
                sysSparkW_ = reqW;
                sysSparkH_ = reqH;
                sysSparkRev_ = sys.historyRevision();
                sysSparkTone_ = tone;
            }

            if (sysSparkTex_) {
                gl.drawTexture(sysSparkTex_, cx, cy, cw, ch, Color(1, 1, 1, 1), T.pxf(6));
            }
        }
    }

    // Right: Active Processes card
    {
        float px = chartW + colGap;
        gl.drawRoundedRect(px, row3Y, procW, row3H, T.pxf(18), Theme::card);
        float pad = T.pxf(12);
        float hdrCy = row3Y + pad + T.pxf(8);

        TextStyle hdrSt{T.fontFamily, T.px(11), FontWeight::Bold};
        tr.drawTextVCentered(gl, "Active Processes", px + pad, hdrCy, hdrSt, Theme::text2);

        TextStyle colSt{T.fontFamily, T.px(9), FontWeight::Bold};
        float cpuRight = px + procW - pad;
        float memRight = cpuRight - T.pxf(46);
        int cw = 0, ch = 0;
        tr.measureText("CPU%", colSt, cw, ch);
        tr.drawTextVCentered(gl, "CPU%", cpuRight - static_cast<float>(cw), hdrCy, colSt, Theme::text3);
        tr.measureText("MEM", colSt, cw, ch);
        tr.drawTextVCentered(gl, "MEM", memRight - static_cast<float>(cw), hdrCy, colSt, Theme::text3);

        const auto& procs = sys.topProcs();
        float rowY = row3Y + pad + T.pxf(21);
        float rowH = T.pxf(19);
        float rowGap = T.pxf(3);

        int nameMaxW = std::max(T.px(40), static_cast<int>(procW - pad * 2.0f - T.pxf(96)));
        TextStyle nameSt{T.fontFamily, T.px(11), FontWeight::Medium, false, 0, nameMaxW};
        TextStyle memSt{T.fontFamily, T.px(11), FontWeight::Regular, true};
        TextStyle cpuSt{T.fontFamily, T.px(11), FontWeight::DemiBold, true};

        for (size_t i = 0; i < procs.size() && i < 5; ++i) {
            const auto& pr = procs[i];
            float rcy = rowY + static_cast<float>(i) * (rowH + rowGap) + rowH * 0.5f;
            tr.drawTextVCentered(gl, pr.comm, px + pad, rcy, nameSt, Theme::text);

            int mw = 0, mh = 0, pw2 = 0, ph2 = 0;
            tr.measureText(pr.memText, memSt, mw, mh);
            tr.drawTextVCentered(gl, pr.memText, memRight - static_cast<float>(mw), rcy, memSt, Theme::text2);

            Color cCol = (pr.cpuPct > 25.0) ? Theme::alert : (pr.cpuPct > 10.0 ? Theme::warn : Theme::text);
            tr.measureText(pr.cpuText, cpuSt, pw2, ph2);
            tr.drawTextVCentered(gl, pr.cpuText, cpuRight - static_cast<float>(pw2), rcy, cpuSt, cCol);
        }
    }
}

// ───────────────────────── 2. WallpaperPanel ─────────────────────────

void PanelManager::drawWallpaper(GlRenderer& gl, TextRenderer& tr, IconCache& icons, float w, float /*h*/) {
    const auto& T = Theme::instance();
    auto& wp = ServiceHub::instance().wallpapers;
    auto list = wp.filteredWalls(wallQuery_);

    if (list.empty()) {
        wallSelected_ = 0;
    } else if (wallSelected_ >= static_cast<int>(list.size())) {
        wallSelected_ = static_cast<int>(list.size()) - 1;
    }

    std::string selPath = (!list.empty() && wallSelected_ >= 0) ? list[static_cast<size_t>(wallSelected_)] : "";
    std::string selName = selPath.empty() ? "" : baseName(selPath);

    std::string folderLbl = "all";
    if (!wp.selectedFolder().empty()) {
        folderLbl = baseName(wp.selectedFolder());
    } else if (!selPath.empty()) {
        auto slash = selPath.rfind('/');
        if (slash != std::string::npos && slash > 0) {
            folderLbl = baseName(selPath.substr(0, slash));
        }
    }

    // 1. Top Bar (height 24)
    float topH = T.pxf(24);
    float topCy = topH * 0.5f;
    tr.drawIcon(gl, "search", T.pxf(11), topCy, T.px(14), Theme::text3);

    float inpX = T.pxf(26);
    float inpMaxW = T.pxf(320);
    TextStyle inpSt{T.fontFamily, T.px(11), FontWeight::Regular, false, 0, static_cast<int>(inpMaxW)};
    if (wallQuery_.empty()) {
        tr.drawTextVCentered(gl, "Search wallpapers...", inpX, topCy, inpSt, Theme::text3);
        caret_.draw(gl, inpX, topCy, T.pxf(13));
    } else {
        tr.drawTextVCentered(gl, wallQuery_, inpX, topCy, inpSt, Theme::text);
        int tw = 0, th = 0;
        tr.measureText(wallQuery_, inpSt, tw, th);
        caret_.draw(gl, std::min(inpX + inpMaxW, inpX + static_cast<float>(tw) + 1.0f), topCy, T.pxf(13));
    }

    // Folder label on right
    TextStyle fldSt{T.fontFamily, T.px(10), FontWeight::Regular};
    int fw = 0, fh = 0;
    tr.measureText(folderLbl, fldSt, fw, fh);
    float fldX = w - T.pxf(4) - static_cast<float>(fw);
    wallFolderHit_ = Rect{fldX - T.pxf(8), 0, static_cast<float>(fw) + T.pxf(16), topH};
    tr.drawTextVCentered(gl, folderLbl, fldX, topCy, fldSt, wallFolderHovered_ ? Theme::text2 : Theme::text3);

    // 2. Centered Focus Carousel (height 124)
    float carY = topH + T.pxf(12);
    float carH = T.pxf(124);
    wallCardHits_.clear();

    gl.pushClip(0, carY, w, carH);

    if (list.empty()) {
        tr.drawIcon(gl, wp.scanning() ? "hourglass_top" : "image_not_supported",
                    w * 0.5f, carY + carH * 0.5f - T.pxf(10), T.px(18), Theme::text3);
        TextStyle eSt{T.fontFamily, T.px(11), FontWeight::Regular};
        tr.drawTextCentered(gl, wp.scanning() ? "Scanning wallpapers..." : "No matching wallpapers",
                            w * 0.5f, carY + carH * 0.5f + T.pxf(12), eSt, Theme::text3);
    } else {
        float scrollPos = wallScrollPos_.valuef();
        float slotStep = T.pxf(146 + 8);
        float cardW = T.pxf(176);
        float cardH = T.pxf(110);
        float viewCx = w * 0.5f;
        float viewCy = carY + carH * 0.5f;

        int minI = std::max(0, static_cast<int>(std::floor(scrollPos)) - 3);
        int maxI = std::min(static_cast<int>(list.size()) - 1, static_cast<int>(std::ceil(scrollPos)) + 3);

        // Sort visible indices from outermost to center (proper z-order)
        std::vector<int> order;
        for (int i = minI; i <= maxI; ++i) order.push_back(i);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return std::abs(static_cast<float>(a) - scrollPos) > std::abs(static_cast<float>(b) - scrollPos);
        });

        for (int idx : order) {
            float signedDist = static_cast<float>(idx) - scrollPos;
            float absDist = std::abs(signedDist);

            float cardScale = std::max(0.58f, 1.0f - std::min(absDist, 1.0f) * 0.28f -
                                              std::max(0.0f, absDist - 1.0f) * 0.10f);
            float cardOp = std::max(0.18f, 1.0f - std::min(absDist, 1.0f) * 0.28f -
                                           std::max(0.0f, absDist - 1.0f) * 0.32f);
            float xShift = 0.0f;
            if (absDist > 1.0f) {
                float sign = (signedDist > 0.0f) ? -1.0f : 1.0f;
                xShift = sign * std::min(absDist - 1.0f, 1.5f) * T.pxf(22);
            }

            float pressSc = (wallPressedIdx_ == idx) ? 0.96f : 1.0f;
            float finalSc = cardScale * pressSc;

            float cx = viewCx + signedDist * slotStep + xShift;
            float left = cx - cardW * 0.5f;
            float top = viewCy - cardH * 0.5f;

            bool focused = (absDist < 0.35f);
            float borderW = focused ? 1.2f : 0.0f;

            gl.pushTransform(left, top, finalSc, finalSc, cardW * 0.5f, cardH * 0.5f, cardOp);
            gl.drawRoundedRect(0, 0, cardW, cardH, T.pxf(14), Color::hex(0x0A0C0C),
                               borderW, Color::rgba(1, 1, 1, 0.45f));

            std::string thumbPath = wp.getOrRequestThumb(list[static_cast<size_t>(idx)]);
            GLuint tex = thumbPath.empty() ? 0 : icons.getTexture(thumbPath, T.px(320));
            float inset = focused ? 1.5f : 0.0f;
            if (tex != 0) {
                gl.drawTexture(tex, inset, inset, cardW - inset * 2.0f, cardH - inset * 2.0f,
                               Color(1, 1, 1, 1), T.pxf(13));
            } else {
                gl.drawRoundedRect(inset, inset, cardW - inset * 2.0f, cardH - inset * 2.0f,
                                   T.pxf(13), Color::hex(0x080A0A));
                tr.drawIcon(gl, "image", cardW * 0.5f, cardH * 0.5f, T.px(22), Theme::text3);
            }
            gl.popTransform();

            // Store scaled screen hit rect (center card last -> checked in reverse order!)
            float hw = cardW * finalSc;
            float hh = cardH * finalSc;
            wallCardHits_.push_back(WallCardHit{
                idx, list[static_cast<size_t>(idx)],
                Rect{cx - hw * 0.5f, viewCy - hh * 0.5f, hw, hh}
            });
        }

        // Subtle left/right fade-to-black edge vignette bands
        const float vigW = T.pxf(66);
        const float bandW = vigW / 3.0f;
        const float alphas[3] = {0.88f, 0.52f, 0.20f};
        for (int b = 0; b < 3; ++b) {
            gl.drawRoundedRect(b * bandW, carY, bandW + 1.0f, carH, 0.0f, Theme::bg.mulAlpha(alphas[b]));
            gl.drawRoundedRect(w - (b + 1) * bandW, carY, bandW + 1.0f, carH, 0.0f, Theme::bg.mulAlpha(alphas[b]));
        }
    }

    gl.popClip();

    // 3. Bottom Bar (height 18)
    float botY = carY + carH + T.pxf(12);
    float botCy = botY + T.pxf(9);

    char cntBuf[32];
    if (!list.empty()) std::snprintf(cntBuf, sizeof(cntBuf), "%d/%zu", wallSelected_ + 1, list.size());
    else std::snprintf(cntBuf, sizeof(cntBuf), "0/0");

    TextStyle cntSt{T.fontFamily, T.px(10), FontWeight::Regular, true};
    int cw = 0, ch = 0;
    tr.measureText(cntBuf, cntSt, cw, ch);
    tr.drawTextVCentered(gl, cntBuf, w - T.pxf(4) - static_cast<float>(cw), botCy, cntSt, Theme::text3);

    bool hasHint = !wp.pickerHint().empty();
    int maxNameW = std::max(T.px(60), static_cast<int>(w - T.pxf(20) - static_cast<float>(cw)));
    TextStyle nameSt{T.fontFamily, T.px(10), FontWeight::Regular, false, 0, maxNameW};
    tr.drawTextVCentered(gl, hasHint ? wp.pickerHint() : selName, T.pxf(4), botCy, nameSt,
                         hasHint ? Theme::warn : Theme::text3);
}

// ───────────────────────── 3. RecorderPanel ─────────────────────────

void PanelManager::recToggle() {
    auto& rec = ServiceHub::instance().recorder;
    if (rec.recording() || rec.counting()) {
        if (onRequestCollapse) onRequestCollapse();
        rec.stop();
    } else {
        std::string mon = getMonitorName ? getMonitorName() : "screen";
        if (onRequestCollapse) onRequestCollapse();
        rec.start(mon);
    }
}

void PanelManager::drawRecorder(GlRenderer& gl, TextRenderer& tr, float w, float /*h*/) {
    auto& T = Theme::instance();
    const auto& hub = ServiceHub::instance();
    const auto& rec = hub.recorder;

    const Color warmAccent = Color::hex(0xDFC496);
    const Color slateFill = Color::hex(0x2A2B33);
    const Color slateHover = Color::hex(0x343640);
    const Color dimBarColor = Color::hex(0x3D3E4A);
    const Color recRed = Color::hex(0xDE5454);
    const Color idleGreen = Color::hex(0x4ADE80);

    bool busy = rec.recording() || rec.counting();
    float y = 0.0f;
    float gap = T.pxf(6);

    // 1. Top Header: < RECORD on left, ● IDLE / REC on right (height 22)
    {
        float hdrH = T.pxf(22);
        float cy = y + hdrH * 0.5f;
        recBackHit_ = Rect{0, y, T.pxf(104), hdrH};

        tr.drawIcon(gl, "chevron_left", T.pxf(8), cy, T.px(16), recBackHovered_ ? Theme::text : Theme::text2);
        TextStyle rLbl{T.fontFamily, T.px(11), FontWeight::Medium, false, T.px(3)};
        tr.drawTextVCentered(gl, "RECORD", T.pxf(22), cy, rLbl, Theme::text2);

        std::string statusTxt = !rec.available() ? "NOT INSTALLED"
                              : rec.recording() ? ("REC · " + rec.elapsedText())
                              : rec.counting() ? ("STARTING · " + std::to_string(rec.countdownLeft()))
                              : "IDLE";
        Color statusCol = !rec.available() ? recRed
                        : rec.recording() ? recRed
                        : rec.counting() ? warmAccent : Theme::text2;
        Color dotCol = !rec.available() ? recRed
                     : rec.recording() ? recRed
                     : rec.counting() ? warmAccent : idleGreen;

        TextStyle stSt{T.fontFamily, T.px(11), FontWeight::Medium, true, T.px(1)};
        int sw = 0, sh = 0;
        tr.measureText(statusTxt, stSt, sw, sh);
        tr.drawTextVCentered(gl, statusTxt, w - static_cast<float>(sw), cy, stSt, statusCol);

        float dotS = T.pxf(8);
        float dotOp = busy ? (0.675f + 0.325f * static_cast<float>(std::sin(recDotPhase_))) : 1.0f;
        gl.drawRoundedRect(w - static_cast<float>(sw) - T.pxf(7) - dotS, cy - dotS * 0.5f,
                           dotS, dotS, dotS * 0.5f, dotCol.mulAlpha(dotOp));
        y += hdrH + gap;
    }

    // 2. Viewfinder Frame Box (height 66)
    {
        float vfH = T.pxf(66);
        recVfHit_ = Rect{0, y, w, vfH};
        float bLen = T.pxf(14);
        float bThk = std::max(1.5f, T.pxf(1.5f));
        Color bCol = Color::rgba(1, 1, 1, recVfHovered_ ? 0.55f : 0.32f);

        // 4 corner brackets ┌ ┐ └ ┘
        gl.drawRoundedRect(0, y, bLen, bThk, 0.5f, bCol);
        gl.drawRoundedRect(0, y, bThk, bLen, 0.5f, bCol);
        gl.drawRoundedRect(w - bLen, y, bLen, bThk, 0.5f, bCol);
        gl.drawRoundedRect(w - bThk, y, bThk, bLen, 0.5f, bCol);
        gl.drawRoundedRect(0, y + vfH - bThk, bLen, bThk, 0.5f, bCol);
        gl.drawRoundedRect(0, y + vfH - bLen, bThk, bLen, 0.5f, bCol);
        gl.drawRoundedRect(w - bLen, y + vfH - bThk, bLen, bThk, 0.5f, bCol);
        gl.drawRoundedRect(w - bThk, y + vfH - bLen, bThk, bLen, 0.5f, bCol);

        TextStyle titleSt{T.fontFamily, T.px(18), FontWeight::Bold};
        tr.drawTextVCentered(gl, "Screen recorder", T.pxf(18), y + T.pxf(22), titleSt, Theme::text);

        std::string sub;
        if (!rec.available()) {
            sub = "gpu-screen-recorder not installed";
        } else {
            int mbps = std::max(1, static_cast<int>(std::lround(T.recBitrateKbps / 1000.0)));
            sub = std::to_string(T.recFps) + " fps · " + std::to_string(mbps) + " Mbps · " +
                  (T.recShowCursor ? "Cursor" : "No cursor") + " · " +
                  (rec.target() == "screen" ? "Fullscreen" : "Region");
            if (T.recCountdown > 0) sub += " · " + std::to_string(T.recCountdown) + "s";
        }
        TextStyle subSt{T.fontFamily, T.fpx(12), FontWeight::Regular, false, 0, static_cast<int>(w - T.pxf(36))};
        tr.drawTextVCentered(gl, sub, T.pxf(18), y + T.pxf(45), subSt, rec.available() ? Theme::text2 : recRed);

        y += vfH + gap;
    }

    // 3. Target Selection Row: [ Fullscreen ]  [ Region ] (height 38)
    {
        float btnH = T.pxf(38);
        float btnGap = T.pxf(10);
        float btnW = (w - btnGap) * 0.5f;
        const char* keys[2] = {"screen", "region"};
        const char* labels[2] = {"Fullscreen", "Region"};
        const char* iconsN[2] = {"desktop_windows", "crop"};

        for (int i = 0; i < 2; ++i) {
            float bx = i * (btnW + btnGap);
            recTargetHits_[static_cast<size_t>(i)] = Rect{bx, y, btnW, btnH};
            bool active = (rec.target() == keys[i]);
            bool hov = (!busy && recTargetHovered_ == i);
            Color bg = active ? (hov ? slateHover : slateFill)
                              : (hov ? Color::rgba(1, 1, 1, 0.05f) : Color::rgba(0, 0, 0, 0));
            Color brd = active ? Color::rgba(1, 1, 1, 0.08f) : Color::rgba(1, 1, 1, 0.14f);
            gl.drawRoundedRect(bx, y, btnW, btnH, T.pxf(12), bg, 1.0f, brd);

            TextStyle lSt{T.fontFamily, T.px(13), active ? FontWeight::DemiBold : FontWeight::Medium};
            int tw = 0, th = 0;
            tr.measureText(labels[i], lSt, tw, th);
            float tot = T.pxf(16 + 8) + static_cast<float>(tw);
            float sx = bx + (btnW - tot) * 0.5f;
            float cy = y + btnH * 0.5f;
            tr.drawIcon(gl, iconsN[i], sx + T.pxf(8), cy, T.px(16), active ? warmAccent : Theme::text2);
            tr.drawTextVCentered(gl, labels[i], sx + T.pxf(24), cy, lSt, active ? warmAccent : Theme::text2);
        }
        y += btnH + gap;
    }

    // 4. Countdown Selector: ⏱ Countdown   [ Off ][ 3s ][ 5s ][ 10s ] (height 32)
    {
        float rowH = T.pxf(32);
        float cy = y + rowH * 0.5f;
        gl.pushOpacity(busy ? 0.45f : 1.0f);
        tr.drawIcon(gl, "timer", T.pxf(8), cy, T.px(15), T.recCountdown > 0 ? warmAccent : Theme::text3);
        TextStyle cLbl{T.fontFamily, T.px(12), FontWeight::Medium};
        tr.drawTextVCentered(gl, "Countdown", T.pxf(22), cy, cLbl, Theme::text2);

        float segW = T.pxf(46);
        float segH = T.pxf(28);
        float segGap = T.pxf(6);
        float totalSegW = 4.0f * segW + 3.0f * segGap;
        float sx = w - totalSegW;

        for (int i = 0; i < 4; ++i) {
            float bx = sx + i * (segW + segGap);
            float by = cy - segH * 0.5f;
            recCdHits_[static_cast<size_t>(i)] = Rect{bx, by, segW, segH};
            bool active = (T.recCountdown == kCountdownOptions[i]);
            bool hov = (!busy && recCdHovered_ == i);
            Color bg = active ? (hov ? slateHover : slateFill)
                              : (hov ? Color::rgba(1, 1, 1, 0.05f) : Color::rgba(0, 0, 0, 0));
            Color brd = active ? Color::rgba(1, 1, 1, 0.08f) : Color::rgba(1, 1, 1, 0.14f);
            gl.drawRoundedRect(bx, by, segW, segH, T.pxf(9), bg, 1.0f, brd);
            TextStyle sSt{T.fontFamily, T.px(12), active ? FontWeight::DemiBold : FontWeight::Medium};
            tr.drawTextCentered(gl, kCountdownLabels[i], bx + segW * 0.5f, cy, sSt,
                                active ? warmAccent : Theme::text2);
        }
        gl.popTransform();
        y += rowH + gap;
    }

    // 4b. Quality Selector: HD Quality   [ Low ][ Med ][ High ][ Max ] (height 32)
    {
        float rowH = T.pxf(32);
        float cy = y + rowH * 0.5f;
        int curQ = nearestQualityIdx(T.recBitrateKbps);
        gl.pushOpacity(busy ? 0.45f : 1.0f);
        tr.drawIcon(gl, "high_quality", T.pxf(8), cy, T.px(15), warmAccent);
        TextStyle qLbl{T.fontFamily, T.px(12), FontWeight::Medium};
        tr.drawTextVCentered(gl, "Quality", T.pxf(22), cy, qLbl, Theme::text2);

        float segW = T.pxf(46);
        float segH = T.pxf(28);
        float segGap = T.pxf(6);
        float totalSegW = 4.0f * segW + 3.0f * segGap;
        float sx = w - totalSegW;

        for (int i = 0; i < 4; ++i) {
            float bx = sx + i * (segW + segGap);
            float by = cy - segH * 0.5f;
            recQualHits_[static_cast<size_t>(i)] = Rect{bx, by, segW, segH};
            bool active = (curQ == i);
            bool hov = (!busy && recQualHovered_ == i);
            Color bg = active ? (hov ? slateHover : slateFill)
                              : (hov ? Color::rgba(1, 1, 1, 0.05f) : Color::rgba(0, 0, 0, 0));
            Color brd = active ? Color::rgba(1, 1, 1, 0.08f) : Color::rgba(1, 1, 1, 0.14f);
            gl.drawRoundedRect(bx, by, segW, segH, T.pxf(9), bg, 1.0f, brd);
            TextStyle sSt{T.fontFamily, T.px(12), active ? FontWeight::DemiBold : FontWeight::Medium};
            tr.drawTextCentered(gl, kQualityLabels[i], bx + segW * 0.5f, cy, sSt,
                                active ? warmAccent : Theme::text2);
        }
        gl.popTransform();
        y += rowH + gap;
    }

    // 5. Main Start / Stop Recording Pill (height 44)
    {
        float pillH = T.pxf(44);
        recStartHit_ = Rect{0, y, w, pillH};
        float sc = recStartScale_.valuef();
        float op = rec.available() ? 1.0f : 0.45f;

        gl.pushTransform(0, y, sc, sc, w * 0.5f, pillH * 0.5f, op);
        Color bg = rec.recording()
                       ? Color::rgba(0.87f, 0.33f, 0.33f, recStartHovered_ ? 0.32f : 0.22f)
                       : (recStartHovered_ ? slateHover : slateFill);
        gl.drawRoundedRect(0, 0, w, pillH, pillH * 0.5f, bg, rec.recording() ? 1.0f : 0.0f, recRed);

        std::string btnTxt = !rec.available() ? "gpu-screen-recorder not installed"
                           : rec.recording() ? ("Stop recording · " + rec.elapsedText())
                           : rec.counting() ? ("Cancel · " + std::to_string(rec.countdownLeft()))
                           : "Start recording";
        TextStyle bSt{T.fontFamily, T.fpx(14), FontWeight::Medium, true};
        int tw = 0, th = 0;
        tr.measureText(btnTxt, bSt, tw, th);
        float dotS = T.pxf(12);
        float tot = dotS + T.pxf(10) + static_cast<float>(tw);
        float sx = (w - tot) * 0.5f;
        float cy = pillH * 0.5f;
        gl.drawRoundedRect(sx, cy - dotS * 0.5f, dotS, dotS,
                           rec.recording() ? T.pxf(3) : dotS * 0.5f, recRed);
        tr.drawTextVCentered(gl, btnTxt, sx + dotS + T.pxf(10), cy, bSt, Theme::text);
        gl.popTransform();

        y += pillH + gap;
    }

    // 6. Audio Controls with 17 Interactive Waveform Bars (Mic + Desktop)
    auto drawAudioRow = [&](bool enabled, bool muted, double vol, const std::string& iconOn,
                            const std::string& iconOff, const std::string& name,
                            int phaseOff, Rect& toggleHitOut, Rect& waveHitOut) {
        float rowH = T.pxf(28);
        float cy = y + rowH * 0.5f;
        float leftW = T.pxf(148);
        toggleHitOut = Rect{0, y, leftW, rowH};

        bool liveOn = enabled && !muted;
        tr.drawIcon(gl, liveOn ? iconOn : iconOff, T.pxf(8), cy, T.px(16), liveOn ? warmAccent : Theme::text3);
        TextStyle nSt{T.fontFamily, T.fpx(12), FontWeight::Regular, false, 0, T.px(120)};
        tr.drawTextVCentered(gl, name, T.pxf(23), cy, nSt, enabled ? Theme::text : Theme::text3);

        float pctW = T.pxf(38);
        float waveX = leftW + T.pxf(10);
        float waveW = w - waveX - pctW - T.pxf(10);
        waveHitOut = Rect{waveX, y + T.pxf(3), waveW, T.pxf(22)};

        float barW = T.pxf(2.8f);
        float barGap = T.pxf(3.5f);
        float barsTotalW = 17.0f * barW + 16.0f * barGap;
        float bx0 = waveX + (waveW - barsTotalW) * 0.5f;

        for (int i = 0; i < 17; ++i) {
            float normPos = (static_cast<float>(i) + 0.5f) / 17.0f;
            bool isLit = liveOn && (normPos <= static_cast<float>(vol) + 0.02f);
            float baseH = kRecWaveProfile[(i + phaseOff) % 17];
            float animMod = (rec.recording() && isLit)
                                ? (1.0f + 0.18f * static_cast<float>(std::sin(recWavePhase_ + i * 0.65)))
                                : 1.0f;
            float bh = std::max(T.pxf(4), T.pxf(18) * baseH * animMod);
            float bx = bx0 + static_cast<float>(i) * (barW + barGap);
            gl.drawRoundedRect(bx, cy - bh * 0.5f, barW, bh, barW * 0.5f,
                               isLit ? warmAccent : dimBarColor);
        }

        char pBuf[16];
        if (liveOn) std::snprintf(pBuf, sizeof(pBuf), "%d%%", static_cast<int>(std::lround(vol * 100.0)));
        else std::snprintf(pBuf, sizeof(pBuf), "Off");
        TextStyle pSt{T.fontFamily, T.px(12), FontWeight::Regular, true};
        int pw = 0, ph = 0;
        tr.measureText(pBuf, pSt, pw, ph);
        tr.drawTextVCentered(gl, pBuf, w - static_cast<float>(pw), cy, pSt, enabled ? Theme::text2 : Theme::text3);

        y += rowH;
    };

    drawAudioRow(T.recAudioMic, hub.audio.micMuted(), hub.audio.micVolume(),
                 "mic", "mic_off", "Microphone", 0, recMicToggleHit_, recMicWaveHit_);
    y += T.pxf(6);
    drawAudioRow(T.recAudioDesktop, hub.audio.muted(), hub.audio.volume(),
                 "volume_up", "volume_off", "Desktop Audio", 4, recDeskToggleHit_, recDeskWaveHit_);
    y += gap;

    // 7. Output Folder Bar (height 36)
    {
        float barH = T.pxf(36);
        float cy = y + barH * 0.5f;
        gl.drawRoundedRect(0, y, w, barH, T.pxf(12), Color::hex(0x0C0D10), 1.0f, Color::rgba(1, 1, 1, 0.12f));

        TextStyle oSt{T.fontFamily, T.px(10), FontWeight::Bold, false, T.px(1)};
        int ow = 0, oh = 0;
        tr.measureText("OPEN FOLDER", oSt, ow, oh);
        float obW = static_cast<float>(ow) + T.pxf(18);
        float obH = T.pxf(24);
        recOpenHit_ = Rect{w - T.pxf(8) - obW, cy - obH * 0.5f, obW, obH};
        gl.drawRoundedRect(recOpenHit_.x, recOpenHit_.y, obW, obH, obH * 0.5f,
                           recOpenHovered_ ? warmAccent.mulAlpha(0.16f) : Color::rgba(0, 0, 0, 0),
                           1.0f, warmAccent.mulAlpha(0.45f));
        tr.drawTextCentered(gl, "OPEN FOLDER", recOpenHit_.x + obW * 0.5f, cy, oSt, warmAccent);

        tr.drawIcon(gl, "folder", T.pxf(20), cy, T.px(15), Theme::text3);
        int dirMaxW = std::max(T.px(60), static_cast<int>(recOpenHit_.x - T.pxf(40)));
        TextStyle dSt{T.fontFamily, T.px(12), FontWeight::Regular, false, 0, dirMaxW};
        tr.drawTextVCentered(gl, shortHomePath(rec.outDir()), T.pxf(35), cy, dSt, Theme::text2);

        y += barH + gap;
    }

    // 8. Recent Recordings Section
    {
        const auto& recent = rec.recentFiles();
        char hdrBuf[48];
        std::snprintf(hdrBuf, sizeof(hdrBuf), "RECENT RECORDINGS · %zu", recent.size());
        TextStyle rhSt{T.fontFamily, T.px(10), FontWeight::DemiBold, false, T.px(2)};
        tr.drawTextVCentered(gl, hdrBuf, 0, y + T.pxf(7), rhSt, Theme::text3);
        y += T.pxf(14) + gap;

        recRecentHits_.clear();
        if (recent.empty()) {
            TextStyle eSt{T.fontFamily, T.fpx(12), FontWeight::Regular};
            tr.drawTextCentered(gl, "No recent recordings", w * 0.5f, y + T.pxf(14), eSt, Theme::text3);
        } else {
            float rowH = T.pxf(28);
            float rowGap = T.pxf(4);
            int maxShow = std::min<int>(2, static_cast<int>(recent.size()));
            TextStyle fSt{T.fontFamily, T.fpx(11), FontWeight::Regular, false, 0, static_cast<int>(w - T.pxf(42))};
            for (int i = 0; i < maxShow; ++i) {
                float ry = y + i * (rowH + rowGap);
                float rcy = ry + rowH * 0.5f;
                bool hov = (recRecentHovered_ == i);
                gl.drawRoundedRect(0, ry, w, rowH, T.pxf(8),
                                   Color::rgba(1, 1, 1, hov ? 0.08f : 0.03f));
                tr.drawIcon(gl, "play_circle", T.pxf(17), rcy, T.px(14), warmAccent);
                tr.drawTextVCentered(gl, baseName(recent[static_cast<size_t>(i)]), T.pxf(32), rcy, fSt, Theme::text2);
                recRecentHits_.push_back({recent[static_cast<size_t>(i)], Rect{0, ry, w, rowH}});
            }
        }
    }
}

// ───────────────────────── Pointer / Wheel / Key Handling ─────────────────────────

bool PanelManager::p1PointerMove(const std::string& panelName, float lx, float ly, float /*w*/, float /*h*/) {
    auto& hub = ServiceHub::instance();

    if (panelName == "wallpaper") {
        bool fh = wallFolderHit_.contains(lx, ly);
        bool changed = (fh != wallFolderHovered_);
        wallFolderHovered_ = fh;
        return changed;
    }

    if (panelName == "recorder") {
        if (recDraggingMic_ && recMicWaveHit_.w > 1.0f) {
            double v = std::clamp(static_cast<double>((lx - recMicWaveHit_.x) / recMicWaveHit_.w), 0.0, 1.0);
            Theme::instance().recAudioMic = true;
            hub.audio.setMicVolume(v);
            return true;
        }
        if (recDraggingDesk_ && recDeskWaveHit_.w > 1.0f) {
            double v = std::clamp(static_cast<double>((lx - recDeskWaveHit_.x) / recDeskWaveHit_.w), 0.0, 1.0);
            Theme::instance().recAudioDesktop = true;
            hub.audio.setVolume(v);
            return true;
        }

        bool backH = recBackHit_.contains(lx, ly);
        bool vfH = recVfHit_.contains(lx, ly);
        int tH = -1;
        for (int i = 0; i < 2; ++i) {
            if (recTargetHits_[static_cast<size_t>(i)].contains(lx, ly)) { tH = i; break; }
        }
        int cH = -1;
        for (int i = 0; i < 4; ++i) {
            if (recCdHits_[static_cast<size_t>(i)].contains(lx, ly)) { cH = i; break; }
        }
        int qH = -1;
        for (int i = 0; i < 4; ++i) {
            if (recQualHits_[static_cast<size_t>(i)].contains(lx, ly)) { qH = i; break; }
        }
        bool sH = recStartHit_.contains(lx, ly);
        bool oH = recOpenHit_.contains(lx, ly);
        int rH = -1;
        for (size_t i = 0; i < recRecentHits_.size(); ++i) {
            if (recRecentHits_[i].second.contains(lx, ly)) { rH = static_cast<int>(i); break; }
        }

        bool changed = (backH != recBackHovered_ || vfH != recVfHovered_ || tH != recTargetHovered_ ||
                        cH != recCdHovered_ || qH != recQualHovered_ || sH != recStartHovered_ ||
                        oH != recOpenHovered_ || rH != recRecentHovered_);
        recBackHovered_ = backH;
        recVfHovered_ = vfH;
        recTargetHovered_ = tH;
        recCdHovered_ = cH;
        recQualHovered_ = qH;
        recStartHovered_ = sH;
        recOpenHovered_ = oH;
        recRecentHovered_ = rH;
        return changed;
    }

    return false;
}

bool PanelManager::p1PointerButton(const std::string& panelName, float lx, float ly,
                                   float /*w*/, float /*h*/, int button, bool pressed) {
    if (button != BTN_LEFT) return false;
    auto& hub = ServiceHub::instance();
    auto& T = Theme::instance();

    if (panelName == "wallpaper") {
        if (pressed) {
            if (wallFolderHit_.contains(lx, ly)) {
                hub.wallpapers.cycleFolder();
                wallSelected_ = 0;
                wallScrollPos_.snap(0.0);
                return true;
            }
            // Check cards from frontmost (end of vector) to back
            for (auto it = wallCardHits_.rbegin(); it != wallCardHits_.rend(); ++it) {
                if (it->rect.contains(lx, ly)) {
                    wallPressedIdx_ = it->index;
                    return true;
                }
            }
            return false;
        } else {
            int p = wallPressedIdx_;
            wallPressedIdx_ = -1;
            if (p >= 0) {
                for (auto it = wallCardHits_.rbegin(); it != wallCardHits_.rend(); ++it) {
                    if (it->index == p && it->rect.contains(lx, ly)) {
                        wallSelected_ = it->index;
                        hub.wallpapers.apply(it->path);
                        return true;
                    }
                }
                return true;
            }
            return false;
        }
    }

    if (panelName == "recorder") {
        bool busy = hub.recorder.recording() || hub.recorder.counting();
        if (pressed) {
            if (recBackHit_.contains(lx, ly)) {
                if (onRequestBackToDashboard) onRequestBackToDashboard();
                return true;
            }
            if (!busy && recVfHit_.contains(lx, ly)) {
                T.recFps = (T.recFps == 60 ? 30 : 60);
                return true;
            }
            if (!busy) {
                if (recTargetHits_[0].contains(lx, ly)) { hub.recorder.setTarget("screen"); return true; }
                if (recTargetHits_[1].contains(lx, ly)) { hub.recorder.setTarget("region"); return true; }
                for (int i = 0; i < 4; ++i) {
                    if (recCdHits_[static_cast<size_t>(i)].contains(lx, ly)) {
                        T.recCountdown = kCountdownOptions[i];
                        return true;
                    }
                }
                for (int i = 0; i < 4; ++i) {
                    if (recQualHits_[static_cast<size_t>(i)].contains(lx, ly)) {
                        T.recBitrateKbps = kQualityBitrates[i];
                        return true;
                    }
                }
            }
            if (hub.recorder.available() && recStartHit_.contains(lx, ly)) {
                recStartPressed_ = true;
                return true;
            }
            if (recMicToggleHit_.contains(lx, ly)) {
                T.recAudioMic = !T.recAudioMic;
                return true;
            }
            if (recMicWaveHit_.contains(lx, ly) && recMicWaveHit_.w > 1.0f) {
                recDraggingMic_ = true;
                T.recAudioMic = true;
                double v = std::clamp(static_cast<double>((lx - recMicWaveHit_.x) / recMicWaveHit_.w), 0.0, 1.0);
                hub.audio.setMicVolume(v);
                return true;
            }
            if (recDeskToggleHit_.contains(lx, ly)) {
                T.recAudioDesktop = !T.recAudioDesktop;
                return true;
            }
            if (recDeskWaveHit_.contains(lx, ly) && recDeskWaveHit_.w > 1.0f) {
                recDraggingDesk_ = true;
                T.recAudioDesktop = true;
                double v = std::clamp(static_cast<double>((lx - recDeskWaveHit_.x) / recDeskWaveHit_.w), 0.0, 1.0);
                hub.audio.setVolume(v);
                return true;
            }
            if (recOpenHit_.contains(lx, ly)) {
                if (onRequestCollapse) onRequestCollapse();
                hub.recorder.openOutDir();
                return true;
            }
            for (const auto& item : recRecentHits_) {
                if (item.second.contains(lx, ly)) {
                    if (onRequestCollapse) onRequestCollapse();
                    hub.recorder.openFile(item.first);
                    return true;
                }
            }
            return false;
        } else {
            bool handled = recDraggingMic_ || recDraggingDesk_;
            recDraggingMic_ = false;
            recDraggingDesk_ = false;
            if (recStartPressed_) {
                recStartPressed_ = false;
                if (hub.recorder.available() && recStartHit_.contains(lx, ly)) {
                    recToggle();
                }
                handled = true;
            }
            return handled;
        }
    }

    return false;
}

bool PanelManager::p1Wheel(const std::string& panelName, float deltaY) {
    auto& hub = ServiceHub::instance();
    if (panelName == "wallpaper") {
        auto list = hub.wallpapers.filteredWalls(wallQuery_);
        if (list.empty()) return false;
        if (deltaY < 0.0f) wallSelected_ = std::min<int>(static_cast<int>(list.size()) - 1, wallSelected_ + 1);
        else if (deltaY > 0.0f) wallSelected_ = std::max(0, wallSelected_ - 1);
        return true;
    }
    return false;
}

bool PanelManager::p1KeyPress(const std::string& panelName, uint32_t keysym, uint32_t modifiers,
                              const std::string& utf8) {
    auto& hub = ServiceHub::instance();
    auto& T = Theme::instance();
    bool ctrl = (modifiers & 4u) != 0; // Wayland xkb Control modifier (1 << 2)

    if (panelName == "wallpaper") {
        auto list = hub.wallpapers.filteredWalls(wallQuery_);
        if (ctrl && (keysym == XKB_KEY_r || keysym == XKB_KEY_R || utf8 == "r" || utf8 == "к")) {
            std::string picked = hub.wallpapers.pickRandom();
            for (size_t i = 0; i < list.size(); ++i) {
                if (list[i] == picked) { wallSelected_ = static_cast<int>(i); break; }
            }
            return true;
        }
        if (ctrl && (keysym == XKB_KEY_o || keysym == XKB_KEY_O || utf8 == "o" || utf8 == "щ")) {
            hub.wallpapers.pickFolderDialog();
            return true;
        }
        if (ctrl && (keysym == XKB_KEY_f || keysym == XKB_KEY_F || utf8 == "f" || utf8 == "а")) {
            hub.wallpapers.pickFileDialog();
            return true;
        }
        if (keysym == XKB_KEY_Left && !list.empty()) {
            wallSelected_ = std::max(0, wallSelected_ - 1);
            return true;
        }
        if (keysym == XKB_KEY_Right && !list.empty()) {
            wallSelected_ = std::min<int>(static_cast<int>(list.size()) - 1, wallSelected_ + 1);
            return true;
        }
        if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
            if (!list.empty() && wallSelected_ >= 0 && wallSelected_ < static_cast<int>(list.size())) {
                hub.wallpapers.apply(list[static_cast<size_t>(wallSelected_)]);
            }
            return true;
        }
        if (keysym == XKB_KEY_BackSpace) {
            if (!wallQuery_.empty()) {
                wallQuery_ = popUtf8CharP1(wallQuery_);
                wallSelected_ = 0;
                caret_.resetBlink();
            }
            return true;
        }
        if (!ctrl && !utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20) {
            wallQuery_ += utf8;
            wallSelected_ = 0;
            caret_.resetBlink();
            return true;
        }
        return false;
    }

    if (panelName == "recorder") {
        bool busy = hub.recorder.recording() || hub.recorder.counting();
        if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter || keysym == XKB_KEY_space) {
            recToggle();
            return true;
        }
        if (keysym == XKB_KEY_o || keysym == XKB_KEY_O || utf8 == "o" || utf8 == "щ") {
            if (onRequestCollapse) onRequestCollapse();
            hub.recorder.openOutDir();
            return true;
        }
        if (!busy) {
            if (keysym == XKB_KEY_s || keysym == XKB_KEY_S || utf8 == "s" || utf8 == "ы") {
                hub.recorder.setTarget("screen"); return true;
            }
            if (keysym == XKB_KEY_g || keysym == XKB_KEY_G || utf8 == "g" || utf8 == "п") {
                hub.recorder.setTarget("region"); return true;
            }
            if (keysym == XKB_KEY_a || keysym == XKB_KEY_A || utf8 == "a" || utf8 == "ф") {
                T.recAudioDesktop = !T.recAudioDesktop; return true;
            }
            if (keysym == XKB_KEY_m || keysym == XKB_KEY_M || utf8 == "m" || utf8 == "ь") {
                T.recAudioMic = !T.recAudioMic; return true;
            }
            if (keysym == XKB_KEY_c || keysym == XKB_KEY_C || utf8 == "c" || utf8 == "с") {
                T.recShowCursor = !T.recShowCursor; return true;
            }
            if (keysym == XKB_KEY_f || keysym == XKB_KEY_F || utf8 == "f" || utf8 == "а") {
                T.recFps = (T.recFps == 60 ? 30 : 60); return true;
            }
            if (keysym == XKB_KEY_t || keysym == XKB_KEY_T || utf8 == "t" || utf8 == "е") {
                int nextIdx = 0;
                for (int i = 0; i < 4; ++i) {
                    if (kCountdownOptions[i] == T.recCountdown) { nextIdx = (i + 1) % 4; break; }
                }
                T.recCountdown = kCountdownOptions[nextIdx];
                return true;
            }
            if (keysym == XKB_KEY_q || keysym == XKB_KEY_Q || utf8 == "q" || utf8 == "й") {
                int nextIdx = (nearestQualityIdx(T.recBitrateKbps) + 1) % 4;
                T.recBitrateKbps = kQualityBitrates[nextIdx];
                return true;
            }
        }
        return false;
    }

    return false;
}

} // namespace dn
