#pragma once

#include "../core/Theme.hpp"
#include <GLES3/gl3.h>
#include <vector>

namespace dn {

struct Transform2D {
    float tx = 0.0f;
    float ty = 0.0f;
    float sx = 1.0f;
    float sy = 1.0f;
    float alpha = 1.0f;

    void applyPoint(float x, float y, float& ox, float& oy) const {
        ox = tx + x * sx;
        oy = ty + y * sy;
    }
};

struct ClipBox {
    float x = 0.0f;
    float y = 0.0f;
    float w = 10000.0f;
    float h = 10000.0f;
    float bottomRadius = 0.0f; // optional bottom corner radius clip (for notch body)
};

class GlRenderer {
public:
    GlRenderer() = default;
    ~GlRenderer();

    bool init();
    void beginFrame(int logicalW, int logicalH, int bufferScale = 1);
    void endFrame();
    void setPixelSnap(bool snap) { pixelSnap_ = snap; }

    // Transform & opacity stack
    void pushTransform(float translateX, float translateY, float scaleX = 1.0f, float scaleY = 1.0f,
                       float pivotX = 0.0f, float pivotY = 0.0f, float opacity = 1.0f);
    void pushOpacity(float opacity);
    void popTransform();
    const Transform2D& currentTransform() const { return transformStack_.back(); }

    // Analytical clip stack (supports rounded bottom corners of Notch)
    void pushClip(float x, float y, float w, float h, float bottomRadius = 0.0f);
    void popClip();
    const ClipBox& currentClip() const { return clipStack_.back(); }

    // 1. Dynamic Notch shape (components/NotchShape.qml):
    //    Top edge attached to screen top, concave upper ears of radius `fillet`,
    //    and convex bottom corners of radius `radius`.
    void drawNotchShape(float x, float y, float bodyW, float bodyH,
                        float radius, float fillet, const Color& color,
                        const Color& glowColor = Color(0, 0, 0, 0),
                        float glowOpacity = 0.0f, bool glowFull = true);

    // 2. Rounded rectangle with optional 1px+ border and soft glow
    void drawRoundedRect(float x, float y, float w, float h,
                         float radius, const Color& fillColor,
                         float borderWidth = 0.0f, const Color& borderColor = Color(0, 0, 0, 0));

    // 2b. Anti-aliased upward isosceles triangle (for TimerPanel ruler pointer)
    void drawUpTriangle(float cx, float topY, float halfW, float h, const Color& fillColor);

    // 2c. Analytical SDF circular progress ring (smooth round-capped arc + track in 1 draw call)
    void drawProgressRing(float cx, float cy, float radius, float strokeW,
                          float startDeg, float sweepDeg,
                          const Color& fillColor, const Color& trackColor);

    // 2d. Analytical SDF anti-aliased rounded line segment (for clock/timer hands)
    void drawLineSegment(float x1, float y1, float x2, float y2,
                         float thickness, const Color& color);

    // 3. Textured quad (for PangoCairo text/icons and Cairo canvas surfaces)
    //    with optional rounded corner clipping mask, 1:1 screen-space pixel snapping,
    //    and light-on-dark gamma-corrected glyph coverage (`isGlyph = true`).
    void drawTexture(GLuint texId, float x, float y, float w, float h,
                     const Color& tint = Color(1, 1, 1, 1), float cornerRadius = 0.0f,
                     bool snap1to1 = false, bool isGlyph = false);

    // 4. Offscreen FBO + 2-pass separable Gaussian blur for MorphView transitions
    bool beginMorphLayer(int width, int height);
    void endMorphLayer(float x, float y, int width, int height,
                       float scale, float offsetY, float opacity, float blurRadius);

    int viewportWidth() const { return vpW_; }
    int viewportHeight() const { return vpH_; }

private:
    void ensureFboSize(int w, int h);
    void useProgram(GLuint prog);
    void bindQuadVao();

    struct NotchLocs {
        GLint uRect = -1, uViewport = -1, uRadii = -1, uColor = -1, uGlowColor = -1, uGlowWidth = -1, uGlowFull = -1;
    } notchLocs_;
    struct RectLocs {
        GLint uRect = -1, uBox = -1, uViewport = -1, uRadius = -1, uBorderW = -1, uFillColor = -1, uBorderColor = -1, uClipRect = -1, uClipBotRad = -1;
    } rectLocs_;
    struct RingLocs {
        GLint uRect = -1, uViewport = -1, uMode = -1, uGeom = -1, uArc = -1, uFillColor = -1, uTrackColor = -1, uClipRect = -1, uClipBotRad = -1;
    } ringLocs_;
    struct TexLocs {
        GLint uTex = -1, uRect = -1, uViewport = -1, uCornerRadius = -1, uTint = -1, uFlipY = -1, uGlyphGamma = -1, uClipRect = -1, uClipBotRad = -1;
    } texLocs_;
    struct BlurLocs {
        GLint uTex = -1, uRect = -1, uViewport = -1, uDirection = -1, uAlpha = -1, uClipRect = -1, uClipBotRad = -1;
    } blurLocs_;

    int vpW_ = 1920;
    int vpH_ = 1080;
    int activeTargetW_ = 1920;
    int activeTargetH_ = 1080;
    int bufferScale_ = 1;
    bool pixelSnap_ = true;

    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint nearestSampler_ = 0;
    GLuint linearSampler_ = 0;
    GLuint boundProg_ = 0;
    bool vaoBound_ = false;

    GLuint notchProg_ = 0;
    GLuint rectProg_ = 0;
    GLuint ringProg_ = 0;
    GLuint texProg_ = 0;
    GLuint blurProg_ = 0;

    // Offscreen FBOs for MorphView blur
    int fboW_ = 0;
    int fboH_ = 0;
    GLuint fboA_ = 0;
    GLuint texA_ = 0;
    GLuint fboB_ = 0;
    GLuint texB_ = 0;
    bool inMorphLayer_ = false;
    std::vector<Transform2D> savedTransformStack_;
    std::vector<ClipBox> savedClipStack_;

    std::vector<Transform2D> transformStack_;
    std::vector<ClipBox> clipStack_;
};

} // namespace dn
