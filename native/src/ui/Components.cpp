#include "Components.hpp"
#include "../services/ServiceHub.hpp"
#include <algorithm>
#include <cmath>

namespace dn {

// ───────────────────────── RollingClockWidget ─────────────────────────

void RollingClockWidget::setTimeString(const std::string& str, int slotHeight, bool animated) {
    if (str == timeStr_ && !slots_.empty()) return;
    timeStr_ = str;

    if (slots_.size() != str.size()) {
        slots_.clear();
        slots_.resize(str.size());
        for (size_t i = 0; i < str.size(); ++i) {
            std::string ch(1, str[i]);
            slots_[i].currentCh = ch;
            slots_[i].prevCh = ch;
            slots_[i].oldOpacity.snap(0.0);
            slots_[i].newY.snap(0.0);
            slots_[i].newOpacity.snap(1.0);
            slots_[i].newScale.snap(1.0);
        }
        return;
    }

    double h = std::max(12, slotHeight);
    for (size_t i = 0; i < str.size(); ++i) {
        std::string ch(1, str[i]);
        Slot& s = slots_[i];
        if (ch != s.currentCh) {
            s.prevCh = s.currentCh;
            s.currentCh = ch;
            if (animated) {
                s.oldY.restart(0.0, -h * 0.55, 220.0, EasingType::OutCubic);
                s.oldOpacity.restart(0.9, 0.0, 190.0, EasingType::OutCubic);
                s.oldScale.restart(1.0, 0.78, 200.0, EasingType::OutCubic);

                s.newY.restartFrom(h * 0.6, 0.0);
                s.newOpacity.restart(0.0, 1.0, 170.0, EasingType::OutCubic);
                s.newScale.restartFrom(0.8, 1.0);
            } else {
                s.oldOpacity.snap(0.0);
                s.newY.snap(0.0);
                s.newOpacity.snap(1.0);
                s.newScale.snap(1.0);
            }
        }
    }
}

bool RollingClockWidget::update(double dtMs) {
    bool anim = false;
    for (auto& s : slots_) {
        anim |= s.oldY.update(dtMs);
        anim |= s.oldOpacity.update(dtMs);
        anim |= s.oldScale.update(dtMs);
        anim |= s.newY.update(dtMs);
        anim |= s.newOpacity.update(dtMs);
        anim |= s.newScale.update(dtMs);
    }
    return anim;
}

void RollingClockWidget::measure(TextRenderer& tr, int fontSize, FontWeight weight, float& outW, float& outH) {
    TextStyle st;
    st.family = Theme::instance().fontFamily;
    st.pixelSize = fontSize;
    st.weight = weight;
    st.tabularNums = true;

    int dw = 0, dh = 0, cw = 0, ch = 0;
    tr.measureText("0", st, dw, dh);
    tr.measureText(":", st, cw, ch);

    float totalW = 0.0f;
    for (char c : timeStr_) {
        totalW += (c == ':') ? static_cast<float>(cw) : static_cast<float>(dw);
    }
    outW = totalW;
    outH = static_cast<float>(std::max(dh, fontSize));
}

void RollingClockWidget::draw(GlRenderer& gl, TextRenderer& tr, float x, float centerY,
                              int fontSize, FontWeight weight, const Color& color, float scale) {
    TextStyle st;
    st.family = Theme::instance().fontFamily;
    st.pixelSize = fontSize;
    st.weight = weight;
    st.tabularNums = true;

    int dw = 0, dh = 0, cw = 0, ch = 0;
    tr.measureText("0", st, dw, dh);
    tr.measureText(":", st, cw, ch);

    gl.pushTransform(x, centerY - (dh * 0.5f), scale, scale, 0.0f, dh * 0.5f, 1.0f);

    float curX = 0.0f;
    for (const auto& s : slots_) {
        bool isColon = (s.currentCh == ":");
        float slotW = isColon ? static_cast<float>(cw) : static_cast<float>(dw);
        float slotH = static_cast<float>(dh);

        if (s.oldOpacity.valuef() > 0.01f) {
            float sc = s.oldScale.valuef();
            gl.pushTransform(curX, s.oldY.valuef(), sc, sc, slotW * 0.5f, slotH * 0.5f, s.oldOpacity.valuef());
            tr.drawTextCentered(gl, s.prevCh, slotW * 0.5f, slotH * 0.5f, st, color);
            gl.popTransform();
        }

        if (s.newOpacity.valuef() > 0.01f) {
            float sc = s.newScale.valuef();
            gl.pushTransform(curX, s.newY.valuef(), sc, sc, slotW * 0.5f, slotH * 0.5f, s.newOpacity.valuef());
            tr.drawTextCentered(gl, s.currentCh, slotW * 0.5f, slotH * 0.5f, st, color);
            gl.popTransform();
        }

        curX += slotW;
    }

    gl.popTransform();
}

// ───────────────────────── WorkspacesWidget ─────────────────────────

WorkspacesWidget::WorkspacesWidget() {
    const auto& th = Theme::instance();
    int count = th.minWorkspaces();
    capsules_.resize(count);
    for (int i = 0; i < count; ++i) {
        capsules_[i].wsId = i + 1;
        capsules_[i].width.snap(th.px(5));
        capsules_[i].height.snap(th.px(10));
    }
}

void WorkspacesWidget::syncState(int activeWorkspaceId) {
    const auto& th = Theme::instance();
    const auto& hypr = ServiceHub::instance().hyprland;
    int count = th.minWorkspaces();
    bool resized = (static_cast<int>(capsules_.size()) != count);
    if (resized) {
        capsules_.resize(static_cast<size_t>(count));
    }
    int startId = std::max(1, activeWorkspaceId - count + 1);
    bool scaleChanged = resized || std::abs(th.uiScale - lastScale_) > 1e-4;
    lastScale_ = th.uiScale;
    lastActiveId_ = activeWorkspaceId;

    for (int i = 0; i < count; ++i) {
        auto& c = capsules_[i];
        c.wsId = startId + i;
        bool active = (c.wsId == activeWorkspaceId);
        bool busy = hypr.isWorkspaceOccupied(c.wsId);

        double targetW = active ? th.px(6) : th.px(5);
        double targetH = active ? th.px(14) : th.px(10);
        if (scaleChanged) {
            c.width.snap(targetW);
            c.height.snap(targetH);
        } else {
            c.width.setTarget(targetW);
            c.height.setTarget(targetH);
        }
        c.scale.setTarget((c.hovered && !active) ? 1.18 : 1.0);
        c.outerGlow.animateTo(active ? 0.14 : 0.0, 160.0);
        c.innerGlow.animateTo(active ? 0.26 : 0.0, 160.0);
        c.opacity.animateTo(active ? 1.0 : (busy ? 0.45 : 0.24), 160.0);
    }
}

bool WorkspacesWidget::update(double dtMs) {
    bool anim = false;
    for (auto& c : capsules_) {
        anim |= c.width.update(dtMs);
        anim |= c.height.update(dtMs);
        anim |= c.scale.update(dtMs);
        anim |= c.outerGlow.update(dtMs);
        anim |= c.innerGlow.update(dtMs);
        anim |= c.opacity.update(dtMs);
    }
    return anim;
}

float WorkspacesWidget::implicitWidth() const {
    const auto& th = Theme::instance();
    float spacing = static_cast<float>(th.px(5));
    float total = 0.0f;
    for (size_t i = 0; i < capsules_.size(); ++i) {
        total += capsules_[i].width.valuef();
        if (i + 1 < capsules_.size()) total += spacing;
    }
    return total;
}

void WorkspacesWidget::draw(GlRenderer& gl, float x, float centerY) {
    const auto& th = Theme::instance();
    float spacing = static_cast<float>(th.px(5));
    float curX = x;

    for (auto& c : capsules_) {
        float w = c.width.valuef();
        float h = c.height.valuef();
        float cy = centerY;
        float cx = curX + w * 0.5f;

        c.hitBox = Rect{curX - th.px(3), cy - h * 0.5f - th.px(3), w + th.px(6), h + th.px(6)};

        // Outer soft glow halo (active capsule only)
        if (c.outerGlow.valuef() > 0.002f) {
            float gw = w + th.px(6);
            float gh = h + th.px(6);
            gl.drawRoundedRect(cx - gw * 0.5f, cy - gh * 0.5f, gw, gh, gw * 0.5f,
                               Theme::text.withAlpha(c.outerGlow.valuef()));
        }

        // Inner glow halo
        if (c.innerGlow.valuef() > 0.002f) {
            float gw = w + th.px(3);
            float gh = h + th.px(3);
            gl.drawRoundedRect(cx - gw * 0.5f, cy - gh * 0.5f, gw, gh, gw * 0.5f,
                               Theme::text.withAlpha(c.innerGlow.valuef()));
        }

        // Vertical capsule with hover scale
        float sc = c.scale.valuef();
        float sw = w * sc;
        float sh = h * sc;
        gl.drawRoundedRect(cx - sw * 0.5f, cy - sh * 0.5f, sw, sh, sw * 0.5f,
                           Theme::text.withAlpha(c.opacity.valuef()));

        curX += w + spacing;
    }
}

bool WorkspacesWidget::onPointerMove(float mx, float my) {
    bool changed = false;
    for (auto& c : capsules_) {
        bool h = c.hitBox.contains(mx, my);
        if (h != c.hovered) {
            c.hovered = h;
            changed = true;
        }
    }
    if (changed) syncState(lastActiveId_);
    return changed;
}

int WorkspacesWidget::onClick(float mx, float my) const {
    for (const auto& c : capsules_) {
        if (c.hitBox.contains(mx, my)) return c.wsId;
    }
    return 0;
}

// ───────────────────────── StripButtonWidget ─────────────────────────

void StripButtonWidget::syncTargets() {
    const auto& th = Theme::instance();
    scale.setTarget(pressed ? 0.90 : (hovered ? 1.05 : 1.0));
    iconScale.setTarget(pressed ? 0.88 : (hovered ? 1.06 : 1.0));
    iconOpacity.animateTo((active || hovered) ? 1.0 : 0.76, 140.0);

    Color targetBg = active ? Color::rgba(1, 1, 1, 0.16f)
                   : hovered ? Color::rgba(1, 1, 1, 0.09f)
                   : Color::rgba(1, 1, 1, 0.0f);
    bgColor.animateTo(targetBg, 130.0);

    indicatorW.setTarget(active ? th.px(12) : th.px(4));
    indicatorOpacity.animateTo(active ? 1.0 : 0.0, 140.0);
}

bool StripButtonWidget::update(double dtMs) {
    bool anim = false;
    anim |= scale.update(dtMs);
    anim |= iconScale.update(dtMs);
    anim |= iconOpacity.update(dtMs);
    anim |= bgColor.update(dtMs);
    anim |= indicatorW.update(dtMs);
    anim |= indicatorOpacity.update(dtMs);
    return anim;
}

void StripButtonWidget::draw(GlRenderer& gl, TextRenderer& tr, float x, float centerY) {
    const auto& th = Theme::instance();
    float w = static_cast<float>(th.px(34));
    float h = static_cast<float>(th.px(30));
    float y = centerY - h * 0.5f;

    hitBox = Rect{x - th.px(2), y - th.px(2), w + th.px(4), h + th.px(4)};

    float sc = scale.valuef();
    gl.pushTransform(x, y, sc, sc, w * 0.5f, h * 0.5f, 1.0f);

    // Background pill
    if (bgColor.value().a > 0.002f) {
        gl.drawRoundedRect(0.0f, 0.0f, w, h, static_cast<float>(th.px(9)), bgColor.value());
    }

    // Icon with independent spring scale
    float isc = iconScale.valuef();
    Color icCol = (active ? Theme::text : tint).mulAlpha(iconOpacity.valuef());
    gl.pushTransform(0.0f, 0.0f, isc, isc, w * 0.5f, h * 0.5f, 1.0f);
    tr.drawIcon(gl, icon, w * 0.5f, h * 0.5f, th.iconSize(), icCol);
    gl.popTransform();

    // Unread notification badge dot
    if (badge) {
        float bw = static_cast<float>(th.px(6));
        gl.drawRoundedRect(w - th.px(4) - bw, static_cast<float>(th.px(4)), bw, bw, bw * 0.5f, Theme::accent);
    }

    // Active tab bottom indicator pill
    if (indicatorOpacity.valuef() > 0.002f) {
        float iw = indicatorW.valuef();
        float ih = static_cast<float>(th.px(3));
        gl.drawRoundedRect((w - iw) * 0.5f, h - th.px(2) - ih, iw, ih, ih * 0.5f,
                           Theme::accent.withAlpha(indicatorOpacity.valuef()));
    }

    gl.popTransform();
}

// ───────────────────────── BarWidget ─────────────────────────

void BarWidget::setValue(double v, bool dragging) {
    v = std::clamp(v, 0.0, 1.0);
    targetVal_ = v;
    if (dragging) {
        animVal_.snap(v);
    } else {
        animVal_.animateTo(v, 220.0, EasingType::OutCubic);
    }
}

bool BarWidget::update(double dtMs) {
    return animVal_.update(dtMs);
}

void BarWidget::draw(GlRenderer& gl, float x, float y, float w, float h, const Color& tint) {
    const auto& th = Theme::instance();
    hitBox = Rect{x - th.px(6), y - th.px(6), w + th.px(12), h + th.px(12)};

    float r = h * 0.5f;
    gl.drawRoundedRect(x, y, w, h, r, Theme::track);

    float clamped = std::clamp(animVal_.valuef(), 0.0f, 1.0f);
    if (clamped > 0.001f) {
        float fillW = std::max(h, w * clamped);
        gl.drawRoundedRect(x, y, fillW, h, r, tint);
    }
}

} // namespace dn
