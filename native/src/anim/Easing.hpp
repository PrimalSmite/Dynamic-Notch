#pragma once

#include "../core/Theme.hpp"
#include "Spring.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace dn {

enum class EasingType {
    Linear,
    OutCubic,
    InQuad,
    InOutSine
};

inline double evalEasing(EasingType type, double t) {
    t = std::clamp(t, 0.0, 1.0);
    switch (type) {
    case EasingType::Linear:
        return t;
    case EasingType::OutCubic: {
        double inv = 1.0 - t;
        return 1.0 - inv * inv * inv;
    }
    case EasingType::InQuad:
        return t * t;
    case EasingType::InOutSine:
        return 0.5 * (1.0 - std::cos(std::numbers::pi * t));
    }
    return t;
}

// Equivalent to QtQuick NumberAnimation with optional initial PauseAnimation delay
class TweenValue {
public:
    TweenValue(double initial = 0.0)
        : start_(initial), current_(initial), target_(initial) {}

    void snap(double val) {
        start_ = current_ = target_ = val;
        elapsedMs_ = 0.0;
        delayMs_ = 0.0;
        durationMs_ = 0.0;
        running_ = false;
    }

    void animateTo(double newTarget, double durationMs, EasingType easing = EasingType::OutCubic, double delayMs = 0.0) {
        if (Theme::instance().reducedMotion) {
            snap(newTarget);
            return;
        }
        if (std::abs(newTarget - target_) < 1e-6 && running_) return;
        if (std::abs(newTarget - current_) < 1e-6 && delayMs <= 0.0) {
            snap(newTarget);
            return;
        }
        start_ = current_;
        target_ = newTarget;
        durationMs_ = std::max(1.0, durationMs);
        delayMs_ = std::max(0.0, delayMs);
        elapsedMs_ = 0.0;
        easing_ = easing;
        running_ = true;
    }

    void restart(double fromVal, double toVal, double durationMs, EasingType easing = EasingType::OutCubic, double delayMs = 0.0) {
        if (Theme::instance().reducedMotion) {
            snap(toVal);
            return;
        }
        start_ = current_ = fromVal;
        target_ = toVal;
        durationMs_ = std::max(1.0, durationMs);
        delayMs_ = std::max(0.0, delayMs);
        elapsedMs_ = 0.0;
        easing_ = easing;
        running_ = true;
    }

    bool update(double dtMs) {
        if (!running_) return false;
        elapsedMs_ += dtMs;
        if (elapsedMs_ < delayMs_) {
            return true;
        }
        double activeMs = elapsedMs_ - delayMs_;
        if (activeMs >= durationMs_) {
            current_ = target_;
            running_ = false;
            return false;
        }
        double p = evalEasing(easing_, activeMs / durationMs_);
        current_ = start_ + (target_ - start_) * p;
        return true;
    }

    double value() const { return current_; }
    float valuef() const { return static_cast<float>(current_); }
    double target() const { return target_; }
    bool isRunning() const { return running_; }

private:
    double start_ = 0.0;
    double current_ = 0.0;
    double target_ = 0.0;
    double elapsedMs_ = 0.0;
    double delayMs_ = 0.0;
    double durationMs_ = 180.0;
    EasingType easing_ = EasingType::OutCubic;
    bool running_ = false;
};

// Equivalent to QtQuick ColorAnimation
class ColorTween {
public:
    ColorTween(Color initial = Theme::bg)
        : start_(initial), current_(initial), target_(initial) {}

    void snap(Color c) {
        start_ = current_ = target_ = c;
        elapsedMs_ = 0.0;
        running_ = false;
    }

    void animateTo(Color newTarget, double durationMs = 160.0, EasingType easing = EasingType::OutCubic) {
        if (newTarget == target_) return;
        start_ = current_;
        target_ = newTarget;
        durationMs_ = std::max(1.0, durationMs);
        elapsedMs_ = 0.0;
        easing_ = easing;
        running_ = true;
    }

    bool update(double dtMs) {
        if (!running_) return false;
        elapsedMs_ += dtMs;
        if (elapsedMs_ >= durationMs_) {
            current_ = target_;
            running_ = false;
            return false;
        }
        float p = static_cast<float>(evalEasing(easing_, elapsedMs_ / durationMs_));
        current_ = Color::lerp(start_, target_, p);
        return true;
    }

    Color value() const { return current_; }
    Color target() const { return target_; }
    bool isRunning() const { return running_; }

private:
    Color start_;
    Color current_;
    Color target_;
    double elapsedMs_ = 0.0;
    double durationMs_ = 160.0;
    EasingType easing_ = EasingType::OutCubic;
    bool running_ = false;
};

// Exact reproduction of components/MorphView.qml:
// - shown: bool
// - opacity: PauseAnimation(shown ? fadeDelay : 0) -> NumberAnimation(shown ? fadeIn : fadeOut, OutCubic / InQuad)
// - scale: Spring { epsilon: 0.01 } between hiddenScale and 1.0
// - offsetY: Spring { epsilon: 0.05 } between hiddenY and 0.0
// - blur: (1.0 - opacity) * 8.0 px when 0.001 < opacity < 0.999
class MorphViewState {
public:
    MorphViewState(double hiddenScale = 0.86, double hiddenY = -10.0)
        : hiddenScale_(hiddenScale),
          hiddenY_(hiddenY),
          opacity_(0.0),
          scale_(hiddenScale, 0.0005),
          offsetY_(hiddenY, 0.02) {}

    void setHiddenParams(double hiddenScale, double hiddenY) {
        hiddenScale_ = hiddenScale;
        hiddenY_ = hiddenY;
        if (!shown_ && !scale_.isRunning() && opacity_.value() < 0.001) {
            scale_.snap(hiddenScale_);
            offsetY_.snap(hiddenY_);
        }
    }

    void setShown(bool s) {
        if (s == shown_) return;
        shown_ = s;
        const auto& T = Theme::instance();
        if (shown_) {
            opacity_.animateTo(1.0, T.fadeInMs, EasingType::OutCubic, T.fadeDelayMs);
            scale_.setTarget(1.0);
            offsetY_.setTarget(0.0);
        } else {
            opacity_.animateTo(0.0, T.fadeOutMs, EasingType::InQuad, 0.0);
            scale_.setTarget(hiddenScale_);
            offsetY_.setTarget(hiddenY_);
        }
    }

    bool update(double dtMs) {
        bool a = opacity_.update(dtMs);
        bool b = scale_.update(dtMs);
        bool c = offsetY_.update(dtMs);
        return a || b || c;
    }

    bool isShown() const { return shown_; }
    bool isVisible() const { return shown_ || opacity_.value() > 0.001; }
    float opacity() const { return opacity_.valuef(); }
    float scale() const { return scale_.valuef(); }
    float offsetY() const { return offsetY_.valuef(); }
    bool blurEnabled() const { return opacity_.value() > 0.001 && opacity_.value() < 0.999; }
    float blurRadius() const {
        if (!blurEnabled()) return 0.0f;
        return static_cast<float>((1.0 - opacity_.value()) * 8.0);
    }
    bool isAnimating() const {
        return opacity_.isRunning() || scale_.isRunning() || offsetY_.isRunning();
    }
    bool isGeomAnimating() const {
        return scale_.isRunning() || offsetY_.isRunning();
    }

private:
    bool shown_ = false;
    double hiddenScale_;
    double hiddenY_;
    TweenValue opacity_;
    SpringValue scale_;
    SpringValue offsetY_;
};

} // namespace dn
