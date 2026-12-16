#pragma once

#include "../anim/Easing.hpp"
#include "../anim/Spring.hpp"
#include "../core/Theme.hpp"
#include "../render/GlRenderer.hpp"
#include "../render/TextRenderer.hpp"
#include <string>
#include <vector>

namespace dn {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(float px, float py) const {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

// Matches components/RollingClock.qml:
// Character-by-character smooth iOS-style digit flip animation on time change.
class RollingClockWidget {
public:
    struct Slot {
        std::string currentCh;
        std::string prevCh;
        TweenValue oldY{0.0};
        TweenValue oldOpacity{0.0};
        TweenValue oldScale{1.0};
        SpringValue newY{0.0, 0.02};
        TweenValue newOpacity{1.0};
        SpringValue newScale{1.0, 0.0005};
    };

    void setTimeString(const std::string& str, int slotHeight, bool animated = true);
    bool update(double dtMs);
    bool isAnimating() const {
        for (const auto& s : slots_) {
            if (s.oldY.isRunning() || s.oldScale.isRunning() ||
                s.newY.isRunning() || s.newScale.isRunning()) return true;
        }
        return false;
    }

    void measure(TextRenderer& tr, int fontSize, FontWeight weight, float& outW, float& outH);
    void draw(GlRenderer& gl, TextRenderer& tr, float x, float centerY,
              int fontSize, FontWeight weight, const Color& color, float scale = 1.0f);

private:
    std::string timeStr_;
    std::vector<Slot> slots_;
};

// Matches components/Workspaces.qml:
// 5 vertical capsules with soft outer & inner glow halos on the active workspace.
class WorkspacesWidget {
public:
    struct Capsule {
        int wsId = 1;
        SpringValue width{5.0, 0.02};
        SpringValue height{10.0, 0.02};
        SpringValue scale{1.0, 0.0005};
        TweenValue outerGlow{0.0};
        TweenValue innerGlow{0.0};
        TweenValue opacity{0.24};
        Rect hitBox;
        bool hovered = false;
    };

    WorkspacesWidget();
    void syncState(int activeWorkspaceId);
    bool update(double dtMs);

    float implicitWidth() const;
    void draw(GlRenderer& gl, float x, float centerY);

    bool onPointerMove(float mx, float my);
    int onClick(float mx, float my) const; // returns clicked wsId or 0

private:
    std::vector<Capsule> capsules_;
    int lastActiveId_ = -1;
    double lastScale_ = 0.0;
};

// Matches components/StripButton.qml:
// Icon button for the dashboard dock bar.
class StripButtonWidget {
public:
    std::string key;
    std::string icon;
    bool active = false;
    bool badge = false;
    Color tint = Theme::text;

    bool hovered = false;
    bool pressed = false;
    Rect hitBox;

    SpringValue scale{1.0, 0.0005};
    SpringValue iconScale{1.0, 0.0005};
    TweenValue iconOpacity{0.76};
    ColorTween bgColor{Color(1, 1, 1, 0)};
    SpringValue indicatorW{4.0, 0.02};
    TweenValue indicatorOpacity{0.0};

    void syncTargets();
    bool update(double dtMs);
    void draw(GlRenderer& gl, TextRenderer& tr, float x, float centerY);
    bool isGeomAnimating() const {
        return scale.isRunning() || iconScale.isRunning() || indicatorW.isRunning();
    }
};

// Matches components/Bar.qml:
// Progress bar / interactive slider.
class BarWidget {
public:
    void setValue(double v, bool dragging = false);
    bool update(double dtMs);
    void draw(GlRenderer& gl, float x, float y, float w, float h, const Color& tint);

    double value() const { return targetVal_; }
    float animatedFraction() const { return static_cast<float>(animVal_.value()); }
    Rect hitBox;

private:
    double targetVal_ = 0.0;
    TweenValue animVal_{0.0};
};

// Matches components/Caret.qml:
// Smooth text input caret in iOS / macOS style with asymmetric InOutSine fade.
class CaretWidget {
public:
    void resetBlink() { phaseMs_ = 0.0; }
    bool update(double dtMs, bool active) {
        if (!active) return false;
        phaseMs_ = std::fmod(phaseMs_ + dtMs, 1240.0);
        return true;
    }

    float opacity() const {
        if (phaseMs_ < 600.0) return 1.0f;
        if (phaseMs_ < 950.0) {
            double t = (phaseMs_ - 600.0) / 350.0;
            return static_cast<float>(1.0 - evalEasing(EasingType::InOutSine, t));
        }
        if (phaseMs_ < 1020.0) return 0.0f;
        double t = (phaseMs_ - 1020.0) / 220.0;
        return static_cast<float>(evalEasing(EasingType::InOutSine, t));
    }

    void draw(GlRenderer& gl, float x, float centerY, float height, const Color& color = Theme::blue) const {
        float w = static_cast<float>(Theme::instance().px(2));
        float a = opacity();
        if (a <= 0.001f) return;
        gl.drawRoundedRect(x, centerY - height * 0.5f, w, height, w * 0.5f, color.mulAlpha(a));
    }

private:
    double phaseMs_ = 0.0;
};

} // namespace dn
