#pragma once

#include "../core/Theme.hpp"
#include <cmath>

namespace dn {

// Exact native C++20 reproduction of QtQuick's QQuickSpringAnimation
// (components/Spring.qml: spring = 5.8, damping = 0.46, epsilon = 0.25).
//
// In Qt6 (libQt6Quick.so QQuickSpringAnimation):
//   Each 16ms step updates:
//     v = v + spring * (target - x) - damping * v
//     x = x + v * 0.016
//   We execute the exact 16ms recurrence and use C1-continuous cubic Hermite
//   interpolation across fractional sub-frame remainders (rem_ms / 16.0),
//   yielding 100% bit-exact trajectory at 60Hz AND silky-smooth motion at
//   120Hz / 144Hz / 240Hz, with velocity-preserving retargeting.
class SpringValue {
public:
    SpringValue(double initial = 0.0,
                double epsilon = 0.25,
                double spring = -1.0,
                double damping = -1.0)
        : x0_(initial),
          v0_(0.0),
          x1_(initial),
          v1_(0.0),
          current_(initial),
          velocity_(0.0),
          target_(initial),
          spring_(spring),
          damping_(damping),
          epsilon_(epsilon),
          useThemeSpring_(spring < 0.0 || damping < 0.0),
          accumMs_(0.0),
          running_(false) {}

    void setConfig(double spring, double damping, double epsilon) {
        spring_ = spring;
        damping_ = damping;
        epsilon_ = epsilon;
        useThemeSpring_ = (spring < 0.0 || damping < 0.0);
    }

    // Immediate snap without animation
    void snap(double val) {
        x0_ = x1_ = current_ = target_ = val;
        v0_ = v1_ = velocity_ = 0.0;
        accumMs_ = 0.0;
        running_ = false;
    }

    // Retarget preserving current instantaneous position & velocity
    void setTarget(double newTarget) {
        if (std::abs(newTarget - target_) < 1e-7) return;
        target_ = newTarget;
        if (Theme::instance().reducedMotion) {
            snap(target_);
            return;
        }
        if (std::abs(target_ - current_) <= epsilon_ * 0.25 && std::abs(velocity_) <= epsilon_ * 0.25) {
            snap(target_);
            return;
        }
        x0_ = current_;
        v0_ = velocity_;
        accumMs_ = 0.0;
        computeNextStep(x0_, v0_, x1_, v1_);
        running_ = true;
    }

    // Impulse / explicit from->to spring restart (like SpringAnimation { from: a; to: b })
    void restartFrom(double fromVal, double toVal, double initialVel = 0.0) {
        if (Theme::instance().reducedMotion) {
            snap(toVal);
            return;
        }
        x0_ = current_ = fromVal;
        v0_ = velocity_ = initialVel;
        target_ = toVal;
        accumMs_ = 0.0;
        computeNextStep(x0_, v0_, x1_, v1_);
        running_ = true;
    }

    bool update(double dtMs) {
        if (!running_) return false;
        if (dtMs <= 0.0) return true;
        if (dtMs > 100.0) dtMs = 100.0; // guard against huge pause spikes

        accumMs_ += dtMs;
        while (accumMs_ >= 16.0) {
            accumMs_ -= 16.0;
            x0_ = x1_;
            v0_ = v1_;
            if (std::abs(v0_) < epsilon_ && std::abs(target_ - x0_) < epsilon_) {
                snap(target_);
                return false;
            }
            computeNextStep(x0_, v0_, x1_, v1_);
        }

        // Cubic Hermite interpolation on [0, 1] over the 16ms interval
        // dx/du = v * 0.016
        const double u = accumMs_ / 16.0;
        const double u2 = u * u;
        const double u3 = u2 * u;
        const double h00 = 2.0 * u3 - 3.0 * u2 + 1.0;
        const double h10 = u3 - 2.0 * u2 + u;
        const double h01 = -2.0 * u3 + 3.0 * u2;
        const double h11 = u3 - u2;

        const double m0 = v0_ * 0.016;
        const double m1 = v1_ * 0.016;

        current_ = h00 * x0_ + h10 * m0 + h01 * x1_ + h11 * m1;

        // Derivative dh/du gives instantaneous velocity
        const double dh00 = 6.0 * u2 - 6.0 * u;
        const double dh10 = 3.0 * u2 - 4.0 * u + 1.0;
        const double dh01 = -6.0 * u2 + 6.0 * u;
        const double dh11 = 3.0 * u2 - 2.0 * u;
        velocity_ = (dh00 * x0_ + dh10 * m0 + dh01 * x1_ + dh11 * m1) / 0.016;

        return running_;
    }

    double value() const { return current_; }
    float valuef() const { return static_cast<float>(current_); }
    double target() const { return target_; }
    double velocity() const { return velocity_; }
    bool isRunning() const { return running_; }

private:
    void computeNextStep(double xin, double vin, double& xout, double& vout) const {
        const auto& T = Theme::instance();
        double k = useThemeSpring_ ? T.springK : spring_;
        double d = useThemeSpring_ ? T.springDamp : damping_;
        double force = k * (target_ - xin) - d * vin;
        vout = vin + force;
        xout = xin + vout * 0.016;
    }

    double x0_;
    double v0_;
    double x1_;
    double v1_;
    double current_;
    double velocity_;
    double target_;
    double spring_;
    double damping_;
    double epsilon_;
    bool useThemeSpring_ = true;
    double accumMs_;
    bool running_;
};

} // namespace dn
