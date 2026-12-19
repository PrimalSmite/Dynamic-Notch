#include "GlRenderer.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dn {

namespace {

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[GlRenderer] Shader compile error:\n%s\n", log);
    }
    return s;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[GlRenderer] Program link error:\n%s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

const char* kQuadVS = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aUnit; // [0, 1]^2
uniform vec4 uRect;                 // x, y, w, h in pixels
uniform vec2 uViewport;             // viewportW, viewportH
out vec2 vUV;
out vec2 vScreenPos;

void main() {
    vUV = aUnit;
    vec2 px = uRect.xy + aUnit * uRect.zw;
    vScreenPos = px;
    vec2 ndc = vec2(
        (px.x / uViewport.x) * 2.0 - 1.0,
        1.0 - (px.y / uViewport.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

// Analytical SDF fragment shader for components/NotchShape.qml:
// Concave top-left & top-right ears of radius `f` + rounded bottom-left & bottom-right corners of radius `r`
const char* kNotchFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
in vec2 vScreenPos;
uniform vec4 uRect;      // x, y, totalW (bodyW + 2*f), bodyH
uniform vec2 uRadii;     // r (bottom radius), f (top concave fillet)
uniform vec4 uColor;
uniform vec4 uGlowColor; // rgb + alpha (glowOpacity)
uniform float uGlowWidth;
uniform int uGlowFull;
out vec4 fragColor;

float sdRoundBottomBox(vec2 p, vec2 b, float r) {
    // p is relative to center of body box of half-size b = (bodyW/2, bodyH/2)
    // Top corners have radius 0, bottom corners (p.y > 0) have radius r
    float cr = (p.y > 0.0) ? r : 0.0;
    vec2 q = abs(p) - b + vec2(cr);
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
}

void main() {
    float totalW = uRect.z;
    float bodyH  = uRect.w;
    float r = uRadii.x;
    float f = uRadii.y;
    float bodyW = max(1.0, totalW - 2.0 * f);

    vec2 local = vUV * vec2(totalW, bodyH);
    // Symmetry around horizontal center: mx is distance from left/right outer edge
    float cx = totalW * 0.5;
    float ax = abs(local.x - cx); // 0 at center, bodyW*0.5 at body edge, bodyW*0.5 + f at ear tip
    float halfBodyW = bodyW * 0.5;

    float d;
    if (ax <= halfBodyW) {
        // Inside main body columns
        vec2 p = vec2(local.x - cx, local.y - bodyH * 0.5);
        d = sdRoundBottomBox(p, vec2(halfBodyW, bodyH * 0.5), r);
    } else if (local.y <= f) {
        // Inside top concave ear region: circle center is at outer corner (ax = halfBodyW + f, y = f)
        vec2 earCenter = vec2(halfBodyW + f, f);
        float distToEarCircle = length(vec2(ax, local.y) - earCenter);
        // Filled where distToEarCircle >= f and local.y >= 0
        d = max(f - distToEarCircle, -local.y);
    } else {
        // Below the ear and outside the body
        vec2 p = vec2(local.x - cx, local.y - bodyH * 0.5);
        d = sdRoundBottomBox(p, vec2(halfBodyW, bodyH * 0.5), r);
    }

    float aa = smoothstep(0.65, -0.65, d);
    float alpha = uColor.a * aa;
    if (alpha <= 0.001) discard;

    vec3 rgb = uColor.rgb;
    if (uGlowColor.a > 0.004 && local.y > 0.75) {
        if (uGlowFull != 0 || ax <= halfBodyW + 0.5) {
            float innerMask = smoothstep(0.65, -0.65, d + uGlowWidth);
            float rim = clamp(aa - innerMask, 0.0, 1.0) / max(aa, 0.0001);
            rgb = mix(rgb, uGlowColor.rgb, rim * uGlowColor.a);
        }
    }
    fragColor = vec4(rgb * alpha, alpha);
}
)";

// Uber rounded rectangle shader with analytical clip (including rounded bottom notch clip)
const char* kRectFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
in vec2 vScreenPos;
uniform vec4 uBox;         // actual logical rect in screen px: x, y, w, h (quad is padded by 2px for AA)
uniform float uRadius;
uniform float uBorderW;
uniform vec4 uFillColor;
uniform vec4 uBorderColor;
uniform vec4 uClipRect;    // clip x, y, w, h
uniform float uClipBotRad; // clip bottom corner radius

out vec4 fragColor;

float sdRoundedBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

float sdIsoscelesUp(vec2 p, vec2 q) {
    p.x = abs(p.x);
    p.y += q.y * 0.5;
    vec2 a = p - q * clamp(dot(p, q) / dot(q, q), 0.0, 1.0);
    vec2 b = p - q * vec2(clamp(p.x / q.x, 0.0, 1.0), 1.0);
    float s = -sign(q.y);
    vec2 d = min(vec2(dot(a, a), s * (p.x * q.y - p.y * q.x)),
                 vec2(dot(b, b), s * (p.y - q.y)));
    return -sqrt(d.x) * sign(d.y);
}

float evalClipMask(vec2 sp) {
    vec2 halfC = uClipRect.zw * 0.5;
    vec2 cp = sp - (uClipRect.xy + halfC);
    float cr = (cp.y > 0.0) ? min(uClipBotRad, min(halfC.x, halfC.y)) : 0.0;
    vec2 q = abs(cp) - halfC + vec2(cr);
    float cd = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
    return smoothstep(0.5, -0.5, cd);
}

void main() {
    float clipA = evalClipMask(vScreenPos);
    if (clipA <= 0.001) discard;

    vec2 halfSize = uBox.zw * 0.5;
    vec2 p = vScreenPos - (uBox.xy + halfSize);
    float d;
    if (uRadius < -0.5) {
        d = sdIsoscelesUp(p, vec2(halfSize.x, uBox.w));
    } else {
        float r = min(uRadius, min(halfSize.x, halfSize.y));
        d = sdRoundedBox(p, halfSize, r);
    }

    float outerMask = smoothstep(0.5, -0.5, d);
    if (outerMask <= 0.001) discard;

    // Premultiplied fill
    float fillA = uFillColor.a * outerMask;
    vec3 outRgb = uFillColor.rgb * fillA;
    float outA = fillA;

    // Premultiplied Porter-Duff source-over border on top of fill
    if (uBorderW > 0.01 && uBorderColor.a > 0.001) {
        float innerMask = smoothstep(0.5, -0.5, d + uBorderW);
        float borderMask = clamp(outerMask - innerMask, 0.0, 1.0);
        float bA = uBorderColor.a * borderMask;
        outRgb = uBorderColor.rgb * bA + outRgb * (1.0 - bA);
        outA = bA + outA * (1.0 - bA);
    }

    outRgb *= clipA;
    outA *= clipA;
    if (outA <= 0.001) discard;
    fragColor = vec4(outRgb, outA);
}
)";

// Textured quad shader (Cairo surfaces are premultiplied BGRA -> uploaded as RGBA)
const char* kTexFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
in vec2 vScreenPos;
uniform sampler2D uTex;
uniform vec4 uRect;
uniform float uCornerRadius;
uniform vec4 uTint;
uniform int uFlipY;
uniform float uGlyphGamma;
uniform vec4 uClipRect;
uniform float uClipBotRad;
out vec4 fragColor;

float evalClipMask(vec2 sp) {
    vec2 halfC = uClipRect.zw * 0.5;
    vec2 cp = sp - (uClipRect.xy + halfC);
    float cr = (cp.y > 0.0) ? min(uClipBotRad, min(halfC.x, halfC.y)) : 0.0;
    vec2 q = abs(cp) - halfC + vec2(cr);
    float cd = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
    return smoothstep(0.6, -0.6, cd);
}

void main() {
    float clipA = evalClipMask(vScreenPos);
    if (clipA <= 0.001) discard;

    float mask = 1.0;
    if (uCornerRadius > 0.1) {
        vec2 halfSize = uRect.zw * 0.5;
        vec2 p = (vUV - 0.5) * uRect.zw;
        float r = min(uCornerRadius, min(halfSize.x, halfSize.y));
        vec2 q = abs(p) - halfSize + vec2(r);
        float d = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
        mask = smoothstep(0.65, -0.65, d);
        if (mask <= 0.001) discard;
    }

    vec2 uv = (uFlipY != 0) ? vec2(vUV.x, 1.0 - vUV.y) : vUV;
    vec4 texel = texture(uTex, uv); // premultiplied RGBA
    if (uGlyphGamma > 1.001 || uGlyphGamma < 0.999) {
        float cov = pow(clamp(texel.a, 0.0, 1.0), 1.0 / uGlyphGamma);
        float finalA = cov * uTint.a * mask * clipA;
        if (finalA <= 0.001) discard;
        fragColor = vec4(uTint.rgb * finalA, finalA);
        return;
    }
    float mult = uTint.a * mask * clipA;
    vec4 outCol = vec4(texel.rgb * uTint.rgb * mult, texel.a * mult);
    if (outCol.a <= 0.001) discard;
    fragColor = outCol;
}
)";

// 9-tap separable Gaussian blur shader for MorphView (blurMax = 8)
const char* kBlurFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
in vec2 vScreenPos;
uniform sampler2D uTex;
uniform vec2 uDirection; // (dx/w, 0) or (0, dy/h)
uniform float uAlpha;
uniform vec4 uClipRect;
uniform float uClipBotRad;
out vec4 fragColor;

float evalClipMask(vec2 sp) {
    vec2 halfC = uClipRect.zw * 0.5;
    vec2 cp = sp - (uClipRect.xy + halfC);
    float cr = (cp.y > 0.0) ? min(uClipBotRad, min(halfC.x, halfC.y)) : 0.0;
    vec2 q = abs(cp) - halfC + vec2(cr);
    float cd = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
    return smoothstep(0.6, -0.6, cd);
}

void main() {
    float clipA = evalClipMask(vScreenPos);
    if (clipA <= 0.001) discard;

    vec2 uv = vec2(vUV.x, 1.0 - vUV.y);
    vec4 sum = texture(uTex, uv) * 0.2270270270;
    sum += texture(uTex, uv + uDirection * 1.3846153846) * 0.3162162162;
    sum += texture(uTex, uv - uDirection * 1.3846153846) * 0.3162162162;
    sum += texture(uTex, uv + uDirection * 3.2307692308) * 0.0702702703;
    sum += texture(uTex, uv - uDirection * 3.2307692308) * 0.0702702703;
    fragColor = sum * (uAlpha * clipA);
}
)";

// Analytical SDF shader for smooth progress rings (with round caps) and line segments
const char* kRingFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
in vec2 vScreenPos;
uniform int uMode;          // 0 = ring, 1 = line segment
uniform vec4 uGeom;         // mode 0: (cx, cy, midR, halfStroke); mode 1: (x1, y1, x2, y2)
uniform vec2 uArc;          // mode 0: (startRad, sweepRad); mode 1: (halfThick, 0)
uniform vec4 uFillColor;
uniform vec4 uTrackColor;
uniform vec4 uClipRect;
uniform float uClipBotRad;

out vec4 fragColor;

float evalClipMask(vec2 sp) {
    vec2 halfC = uClipRect.zw * 0.5;
    vec2 cp = sp - (uClipRect.xy + halfC);
    float cr = (cp.y > 0.0) ? min(uClipBotRad, min(halfC.x, halfC.y)) : 0.0;
    vec2 q = abs(cp) - halfC + vec2(cr);
    float cd = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
    return smoothstep(0.6, -0.6, cd);
}

void main() {
    float clipA = evalClipMask(vScreenPos);
    if (clipA <= 0.001) discard;

    if (uMode == 1) {
        vec2 a = uGeom.xy;
        vec2 b = uGeom.zw;
        vec2 pa = vScreenPos - a;
        vec2 ba = b - a;
        float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
        float d = length(pa - ba * h) - uArc.x;
        float m = smoothstep(0.65, -0.65, d);
        float alpha = uFillColor.a * m * clipA;
        if (alpha <= 0.001) discard;
        fragColor = vec4(uFillColor.rgb * alpha, alpha);
        return;
    }

    vec2 p = vScreenPos - uGeom.xy;
    float R = uGeom.z;
    float hw = uGeom.w;
    float dRing = abs(length(p) - R) - hw;
    float trackM = smoothstep(0.65, -0.65, dRing);

    float arcM = 0.0;
    float sweep = uArc.y;
    if (sweep >= 6.280) {
        arcM = trackM;
    } else if (sweep > 0.002) {
        float startR = uArc.x;
        float ang = mod(atan(p.y, p.x) - startR, 6.283185307);
        float dArc;
        if (ang <= sweep) {
            dArc = dRing;
        } else {
            vec2 p0 = R * vec2(cos(startR), sin(startR));
            vec2 p1 = R * vec2(cos(startR + sweep), sin(startR + sweep));
            dArc = min(length(p - p0), length(p - p1)) - hw;
        }
        arcM = smoothstep(0.65, -0.65, dArc);
    }

    float tA = uTrackColor.a * trackM;
    float fA = uFillColor.a * arcM;
    vec3 outRgb = uFillColor.rgb * fA + uTrackColor.rgb * tA * (1.0 - fA);
    float outA = fA + tA * (1.0 - fA);
    outRgb *= clipA;
    outA *= clipA;
    if (outA <= 0.001) discard;
    fragColor = vec4(outRgb, outA);
}
)";

} // namespace

GlRenderer::~GlRenderer() {
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (nearestSampler_) glDeleteSamplers(1, &nearestSampler_);
    if (linearSampler_) glDeleteSamplers(1, &linearSampler_);
    if (notchProg_) glDeleteProgram(notchProg_);
    if (rectProg_) glDeleteProgram(rectProg_);
    if (ringProg_) glDeleteProgram(ringProg_);
    if (texProg_) glDeleteProgram(texProg_);
    if (blurProg_) glDeleteProgram(blurProg_);
    if (fboA_) glDeleteFramebuffers(1, &fboA_);
    if (texA_) glDeleteTextures(1, &texA_);
    if (fboB_) glDeleteFramebuffers(1, &fboB_);
    if (texB_) glDeleteTextures(1, &texB_);
}

bool GlRenderer::init() {
    notchProg_ = linkProgram(kQuadVS, kNotchFS);
    rectProg_  = linkProgram(kQuadVS, kRectFS);
    ringProg_  = linkProgram(kQuadVS, kRingFS);
    texProg_   = linkProgram(kQuadVS, kTexFS);
    blurProg_  = linkProgram(kQuadVS, kBlurFS);

    notchLocs_.uRect      = glGetUniformLocation(notchProg_, "uRect");
    notchLocs_.uViewport  = glGetUniformLocation(notchProg_, "uViewport");
    notchLocs_.uRadii     = glGetUniformLocation(notchProg_, "uRadii");
    notchLocs_.uColor     = glGetUniformLocation(notchProg_, "uColor");
    notchLocs_.uGlowColor = glGetUniformLocation(notchProg_, "uGlowColor");
    notchLocs_.uGlowWidth = glGetUniformLocation(notchProg_, "uGlowWidth");
    notchLocs_.uGlowFull  = glGetUniformLocation(notchProg_, "uGlowFull");

    rectLocs_.uRect        = glGetUniformLocation(rectProg_, "uRect");
    rectLocs_.uBox         = glGetUniformLocation(rectProg_, "uBox");
    rectLocs_.uViewport    = glGetUniformLocation(rectProg_, "uViewport");
    rectLocs_.uRadius      = glGetUniformLocation(rectProg_, "uRadius");
    rectLocs_.uBorderW     = glGetUniformLocation(rectProg_, "uBorderW");
    rectLocs_.uFillColor   = glGetUniformLocation(rectProg_, "uFillColor");
    rectLocs_.uBorderColor = glGetUniformLocation(rectProg_, "uBorderColor");
    rectLocs_.uClipRect    = glGetUniformLocation(rectProg_, "uClipRect");
    rectLocs_.uClipBotRad  = glGetUniformLocation(rectProg_, "uClipBotRad");

    ringLocs_.uRect       = glGetUniformLocation(ringProg_, "uRect");
    ringLocs_.uViewport   = glGetUniformLocation(ringProg_, "uViewport");
    ringLocs_.uMode       = glGetUniformLocation(ringProg_, "uMode");
    ringLocs_.uGeom       = glGetUniformLocation(ringProg_, "uGeom");
    ringLocs_.uArc        = glGetUniformLocation(ringProg_, "uArc");
    ringLocs_.uFillColor  = glGetUniformLocation(ringProg_, "uFillColor");
    ringLocs_.uTrackColor = glGetUniformLocation(ringProg_, "uTrackColor");
    ringLocs_.uClipRect   = glGetUniformLocation(ringProg_, "uClipRect");
    ringLocs_.uClipBotRad = glGetUniformLocation(ringProg_, "uClipBotRad");

    texLocs_.uTex          = glGetUniformLocation(texProg_, "uTex");
    texLocs_.uRect         = glGetUniformLocation(texProg_, "uRect");
    texLocs_.uViewport     = glGetUniformLocation(texProg_, "uViewport");
    texLocs_.uCornerRadius = glGetUniformLocation(texProg_, "uCornerRadius");
    texLocs_.uTint         = glGetUniformLocation(texProg_, "uTint");
    texLocs_.uFlipY        = glGetUniformLocation(texProg_, "uFlipY");
    texLocs_.uGlyphGamma   = glGetUniformLocation(texProg_, "uGlyphGamma");
    texLocs_.uClipRect     = glGetUniformLocation(texProg_, "uClipRect");
    texLocs_.uClipBotRad   = glGetUniformLocation(texProg_, "uClipBotRad");

    blurLocs_.uTex        = glGetUniformLocation(blurProg_, "uTex");
    blurLocs_.uRect       = glGetUniformLocation(blurProg_, "uRect");
    blurLocs_.uViewport   = glGetUniformLocation(blurProg_, "uViewport");
    blurLocs_.uDirection  = glGetUniformLocation(blurProg_, "uDirection");
    blurLocs_.uAlpha      = glGetUniformLocation(blurProg_, "uAlpha");
    blurLocs_.uClipRect   = glGetUniformLocation(blurProg_, "uClipRect");
    blurLocs_.uClipBotRad = glGetUniformLocation(blurProg_, "uClipBotRad");

    glUseProgram(texProg_);
    glUniform1i(texLocs_.uTex, 0);
    glUseProgram(blurProg_);
    glUniform1i(blurLocs_.uTex, 0);
    glUseProgram(0);
    boundProg_ = 0;

    const float unitQuad[] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 0.0f,
        1.0f, 1.0f,
        0.0f, 1.0f
    };

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(unitQuad), unitQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);

    // GLES 3.0 sampler objects: exact GL_NEAREST for 1:1 screen-snapped text/icons,
    // GL_LINEAR for scaled/animated transforms and raster images.
    glGenSamplers(1, &nearestSampler_);
    glSamplerParameteri(nearestSampler_, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(nearestSampler_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(nearestSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(nearestSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenSamplers(1, &linearSampler_);
    glSamplerParameteri(linearSampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(linearSampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(linearSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(linearSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    ensureFboSize(1024, 640);
    return true;
}

void GlRenderer::ensureFboSize(int w, int h) {
    w = std::max(16, w);
    h = std::max(16, h);
    if (w == fboW_ && h == fboH_ && fboA_ != 0 && fboB_ != 0) return;
    fboW_ = w;
    fboH_ = h;

    auto setupFbo = [&](GLuint& fbo, GLuint& tex) {
        if (!fbo) glGenFramebuffers(1, &fbo);
        if (!tex) glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fboW_, fboH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    };

    setupFbo(fboA_, texA_);
    setupFbo(fboB_, texB_);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GlRenderer::useProgram(GLuint prog) {
    if (boundProg_ != prog) {
        glUseProgram(prog);
        boundProg_ = prog;
    }
}

void GlRenderer::bindQuadVao() {
    if (!vaoBound_) {
        glBindVertexArray(vao_);
        vaoBound_ = true;
    }
}

void GlRenderer::beginFrame(int logicalW, int logicalH, int bufferScale) {
    int sc = std::max(1, bufferScale);
    bufferScale_ = sc;
    vpW_ = logicalW * sc;
    vpH_ = logicalH * sc;
    activeTargetW_ = vpW_;
    activeTargetH_ = vpH_;
    boundProg_ = 0;
    vaoBound_ = false;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, vpW_, vpH_);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    // Premultiplied alpha blending
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    transformStack_.clear();
    transformStack_.push_back(Transform2D{0.0f, 0.0f, static_cast<float>(sc), static_cast<float>(sc), 1.0f});

    clipStack_.clear();
    clipStack_.push_back(ClipBox{0.0f, 0.0f, static_cast<float>(vpW_), static_cast<float>(vpH_), 0.0f});
}

void GlRenderer::endFrame() {
    if (vaoBound_) {
        glBindVertexArray(0);
        vaoBound_ = false;
    }
    if (boundProg_ != 0) {
        glUseProgram(0);
        boundProg_ = 0;
    }
}

void GlRenderer::pushTransform(float translateX, float translateY, float scaleX, float scaleY,
                               float pivotX, float pivotY, float opacity) {
    const Transform2D& cur = transformStack_.back();
    Transform2D next;
    next.sx = cur.sx * scaleX;
    next.sy = cur.sy * scaleY;
    // Transform around local pivot (pivotX, pivotY) after translation (translateX, translateY)
    float localOriginX = translateX + pivotX * (1.0f - scaleX);
    float localOriginY = translateY + pivotY * (1.0f - scaleY);
    next.tx = cur.tx + localOriginX * cur.sx;
    next.ty = cur.ty + localOriginY * cur.sy;
    next.alpha = cur.alpha * std::clamp(opacity, 0.0f, 1.0f);
    transformStack_.push_back(next);
}

void GlRenderer::pushOpacity(float opacity) {
    Transform2D next = transformStack_.back();
    next.alpha *= std::clamp(opacity, 0.0f, 1.0f);
    transformStack_.push_back(next);
}

void GlRenderer::popTransform() {
    if (transformStack_.size() > 1) {
        transformStack_.pop_back();
    }
}

void GlRenderer::pushClip(float x, float y, float w, float h, float bottomRadius) {
    const Transform2D& tr = transformStack_.back();
    float sx, sy;
    tr.applyPoint(x, y, sx, sy);
    float sw = w * tr.sx;
    float sh = h * tr.sy;

    const ClipBox& prev = clipStack_.back();
    float nx0 = std::max(prev.x, sx);
    float ny0 = std::max(prev.y, sy);
    float nx1 = std::min(prev.x + prev.w, sx + sw);
    float ny1 = std::min(prev.y + prev.h, sy + sh);

    ClipBox next;
    next.x = nx0;
    next.y = ny0;
    next.w = std::max(0.0f, nx1 - nx0);
    next.h = std::max(0.0f, ny1 - ny0);
    next.bottomRadius = (bottomRadius > 0.0f) ? (bottomRadius * tr.sx) : prev.bottomRadius;
    clipStack_.push_back(next);
}

void GlRenderer::popClip() {
    if (clipStack_.size() > 1) {
        clipStack_.pop_back();
    }
}

void GlRenderer::drawNotchShape(float x, float y, float bodyW, float bodyH,
                                float radius, float fillet, const Color& color,
                                const Color& glowColor, float glowOpacity, bool glowFull) {
    const Transform2D& tr = transformStack_.back();
    float finalAlpha = color.a * tr.alpha;
    if (finalAlpha <= 0.001f || bodyW <= 0.5f || bodyH <= 0.5f) return;

    float sx, sy;
    tr.applyPoint(x, y, sx, sy);
    float totalW = (bodyW + 2.0f * fillet) * tr.sx;
    float sh = bodyH * tr.sy;
    float sr = std::clamp(radius * tr.sx, 0.0f, std::min(bodyW * tr.sx * 0.5f, sh * 0.5f));
    float sf = fillet * tr.sx;

    useProgram(notchProg_);
    glUniform4f(notchLocs_.uRect, sx, sy, totalW, sh);
    glUniform2f(notchLocs_.uViewport,
                static_cast<float>(activeTargetW_), static_cast<float>(activeTargetH_));
    glUniform2f(notchLocs_.uRadii, sr, sf);
    glUniform4f(notchLocs_.uColor, color.r, color.g, color.b, finalAlpha);
    glUniform4f(notchLocs_.uGlowColor,
                glowColor.r, glowColor.g, glowColor.b, std::clamp(glowOpacity * tr.alpha, 0.0f, 1.0f));
    glUniform1f(notchLocs_.uGlowWidth, Theme::instance().glowWidthPx * tr.sx);
    glUniform1i(notchLocs_.uGlowFull, glowFull ? 1 : 0);

    bindQuadVao();
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void GlRenderer::drawRoundedRect(float x, float y, float w, float h,
                                 float radius, const Color& fillColor,
                                 float borderWidth, const Color& borderColor) {
    const Transform2D& tr = transformStack_.back();
    if (tr.alpha <= 0.001f || w <= 0.2f || h <= 0.2f) return;
    if (fillColor.a <= 0.001f && (borderWidth <= 0.01f || borderColor.a <= 0.001f)) return;

    float sx, sy;
    tr.applyPoint(x, y, sx, sy);
    float sw = w * tr.sx;
    float sh = h * tr.sy;
    float sr = radius * tr.sx;
    float sbw = borderWidth * tr.sx;

    const ClipBox& clip = clipStack_.back();
    constexpr float kAaPad = 2.0f;
    if (sx + sw + kAaPad < clip.x || sx - kAaPad > clip.x + clip.w ||
        sy + sh + kAaPad < clip.y || sy - kAaPad > clip.y + clip.h) return;

    useProgram(rectProg_);
    glUniform4f(rectLocs_.uRect,
                sx - kAaPad, sy - kAaPad, sw + kAaPad * 2.0f, sh + kAaPad * 2.0f);
    glUniform4f(rectLocs_.uBox, sx, sy, sw, sh);
    glUniform2f(rectLocs_.uViewport,
                static_cast<float>(activeTargetW_), static_cast<float>(activeTargetH_));
    glUniform1f(rectLocs_.uRadius, sr);
    glUniform1f(rectLocs_.uBorderW, sbw);
    glUniform4f(rectLocs_.uFillColor,
                fillColor.r, fillColor.g, fillColor.b, fillColor.a * tr.alpha);
    glUniform4f(rectLocs_.uBorderColor,
                borderColor.r, borderColor.g, borderColor.b, borderColor.a * tr.alpha);
    glUniform4f(rectLocs_.uClipRect, clip.x, clip.y, clip.w, clip.h);
    glUniform1f(rectLocs_.uClipBotRad, clip.bottomRadius);

    bindQuadVao();
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void GlRenderer::drawUpTriangle(float cx, float topY, float halfW, float h, const Color& fillColor) {
    if (halfW <= 0.0f || h <= 0.0f) return;
    drawRoundedRect(cx - halfW, topY, halfW * 2.0f, h, -1.0f, fillColor);
}

void GlRenderer::drawProgressRing(float cx, float cy, float radius, float strokeW,
                                  float startDeg, float sweepDeg,
                                  const Color& fillColor, const Color& trackColor) {
    const Transform2D& tr = transformStack_.back();
    if (tr.alpha <= 0.001f || radius <= 0.5f || strokeW <= 0.2f) return;

    float scx, scy;
    tr.applyPoint(cx, cy, scx, scy);
    float sr = radius * tr.sx;
    float ssw = strokeW * tr.sx;
    float midR = std::max(0.5f, sr - ssw * 0.5f);
    float pad = sr + 2.0f;

    const ClipBox& clip = clipStack_.back();
    if (scx + pad < clip.x || scx - pad > clip.x + clip.w ||
        scy + pad < clip.y || scy - pad > clip.y + clip.h) return;

    constexpr float kDegToRad = 0.017453292519943295f;
    float startRad = startDeg * kDegToRad;
    float sweepRad = std::clamp(sweepDeg, 0.0f, 360.0f) * kDegToRad;

    useProgram(ringProg_);
    glUniform4f(ringLocs_.uRect, scx - pad, scy - pad, pad * 2.0f, pad * 2.0f);
    glUniform2f(ringLocs_.uViewport,
                static_cast<float>(activeTargetW_), static_cast<float>(activeTargetH_));
    glUniform1i(ringLocs_.uMode, 0);
    glUniform4f(ringLocs_.uGeom, scx, scy, midR, ssw * 0.5f);
    glUniform2f(ringLocs_.uArc, startRad, sweepRad);
    glUniform4f(ringLocs_.uFillColor,
                fillColor.r, fillColor.g, fillColor.b, fillColor.a * tr.alpha);
    glUniform4f(ringLocs_.uTrackColor,
                trackColor.r, trackColor.g, trackColor.b, trackColor.a * tr.alpha);
    glUniform4f(ringLocs_.uClipRect, clip.x, clip.y, clip.w, clip.h);
    glUniform1f(ringLocs_.uClipBotRad, clip.bottomRadius);

    bindQuadVao();
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void GlRenderer::drawLineSegment(float x1, float y1, float x2, float y2,
                                 float thickness, const Color& color) {
    const Transform2D& tr = transformStack_.back();
    if (tr.alpha <= 0.001f || color.a <= 0.001f || thickness <= 0.2f) return;

    float sx1, sy1, sx2, sy2;
    tr.applyPoint(x1, y1, sx1, sy1);
    tr.applyPoint(x2, y2, sx2, sy2);
    float halfT = thickness * 0.5f * tr.sx;
    float pad = halfT + 2.0f;
    float minX = std::min(sx1, sx2) - pad;
    float minY = std::min(sy1, sy2) - pad;
    float maxX = std::max(sx1, sx2) + pad;
    float maxY = std::max(sy1, sy2) + pad;

    const ClipBox& clip = clipStack_.back();
    if (maxX < clip.x || minX > clip.x + clip.w || maxY < clip.y || minY > clip.y + clip.h) return;

    useProgram(ringProg_);
    glUniform4f(ringLocs_.uRect, minX, minY, maxX - minX, maxY - minY);
    glUniform2f(ringLocs_.uViewport,
                static_cast<float>(activeTargetW_), static_cast<float>(activeTargetH_));
    glUniform1i(ringLocs_.uMode, 1);
    glUniform4f(ringLocs_.uGeom, sx1, sy1, sx2, sy2);
    glUniform2f(ringLocs_.uArc, halfT, 0.0f);
    glUniform4f(ringLocs_.uFillColor,
                color.r, color.g, color.b, color.a * tr.alpha);
    glUniform4f(ringLocs_.uTrackColor, 0.0f, 0.0f, 0.0f, 0.0f);
    glUniform4f(ringLocs_.uClipRect, clip.x, clip.y, clip.w, clip.h);
    glUniform1f(ringLocs_.uClipBotRad, clip.bottomRadius);

    bindQuadVao();
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void GlRenderer::drawTexture(GLuint texId, float x, float y, float w, float h,
                             const Color& tint, float cornerRadius, bool snap1to1, bool isGlyph) {
    const Transform2D& tr = transformStack_.back();
    float finalAlpha = tint.a * tr.alpha;
    if (!texId || finalAlpha <= 0.001f || w <= 0.2f || h <= 0.2f) return;

    float sx, sy;
    tr.applyPoint(x, y, sx, sy);
    float sw = w * tr.sx;
    float sh = h * tr.sy;
    float sr = cornerRadius * tr.sx;

    // Screen-space 1:1 pixel snapping:
    // - When textSupersample >= 2 (2x SSAA), glyph textures already have 2x resolution, so
    //   GL_LINEAR acts as an exact hardware 2x2 supersampled filter at both rest AND motion —
    //   zero jitter, zero motion blur, and zero NEAREST/LINEAR popping when animations settle.
    // - When textSupersample == 1, snap 1:1 textures at rest and yield to GL_LINEAR in flight.
    float bs = static_cast<float>(std::max(1, bufferScale_));
    bool useSSAA = isGlyph && (bufferScale_ <= 1) && (Theme::instance().textSupersample >= 2);
    bool is1to1 = !useSSAA && pixelSnap_ && snap1to1 && Theme::instance().textPixelSnap &&
                  std::abs(tr.sx - bs) < 0.0005f && std::abs(tr.sy - bs) < 0.0005f;
    if (is1to1) {
        sx = std::round(sx);
        sy = std::round(sy);
        sw = std::round(sw);
        sh = std::round(sh);
    }

    const ClipBox& clip = clipStack_.back();
    if (sx + sw < clip.x || sx > clip.x + clip.w || sy + sh < clip.y || sy > clip.y + clip.h) return;

    useProgram(texProg_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texId);
    glBindSampler(0, is1to1 ? nearestSampler_ : linearSampler_);
    glUniform4f(texLocs_.uRect, sx, sy, sw, sh);
    glUniform2f(texLocs_.uViewport,
                static_cast<float>(activeTargetW_), static_cast<float>(activeTargetH_));
    glUniform1f(texLocs_.uCornerRadius, sr);
    glUniform4f(texLocs_.uTint, tint.r, tint.g, tint.b, finalAlpha);
    glUniform1i(texLocs_.uFlipY, 0);
    glUniform1f(texLocs_.uGlyphGamma, isGlyph ? Theme::instance().textGamma : 1.0f);
    glUniform4f(texLocs_.uClipRect, clip.x, clip.y, clip.w, clip.h);
    glUniform1f(texLocs_.uClipBotRad, clip.bottomRadius);

    bindQuadVao();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindSampler(0, 0);
}

bool GlRenderer::beginMorphLayer(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    ensureFboSize(width, height);

    savedTransformStack_ = transformStack_;
    savedClipStack_ = clipStack_;
    inMorphLayer_ = true;

    activeTargetW_ = width;
    activeTargetH_ = height;

    glBindFramebuffer(GL_FRAMEBUFFER, fboA_);
    glViewport(0, 0, width, height);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    transformStack_.clear();
    transformStack_.push_back(Transform2D{0.0f, 0.0f, 1.0f, 1.0f, 1.0f});
    clipStack_.clear();
    clipStack_.push_back(ClipBox{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f});
    return true;
}

void GlRenderer::endMorphLayer(float x, float y, int width, int height,
                               float scale, float offsetY, float opacity, float blurRadius) {
    if (!inMorphLayer_) return;
    inMorphLayer_ = false;

    transformStack_ = savedTransformStack_;
    clipStack_ = savedClipStack_;

    const Transform2D& tr = transformStack_.back();
    const ClipBox& clip = clipStack_.back();
    float finalAlpha = std::clamp(opacity * tr.alpha, 0.0f, 1.0f);

    float uMax = static_cast<float>(width) / static_cast<float>(fboW_);
    float vMax = static_cast<float>(height) / static_cast<float>(fboH_);
    (void)uMax;
    (void)vMax;

    // Note: since fboA_ viewport was (0, 0, width, height) inside a texture of (fboW_, fboH_),
    // let's render with target FBO sized or normalized UV. Even simpler: bind fboB_ with same fboW_, fboH_
    // so vUV maps 1:1 when drawing a quad of (fboW_, fboH_)!
    // Wait: in beginMorphLayer we set activeTargetW_ = width, activeTargetH_ = height and glViewport(0, 0, width, height).
    // If instead in beginMorphLayer we set glViewport(0, 0, fboW_, fboH_) and activeTargetW_ = width, activeTargetH_ = height,
    // then the rendered content fills the full [0, 1] UV of texA_!
    // Let's do the horizontal pass into fboB_ and vertical pass to screen:
    if (blurRadius > 0.15f) {
        glBindFramebuffer(GL_FRAMEBUFFER, fboB_);
        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        useProgram(blurProg_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texA_);
        glUniform4f(blurLocs_.uRect, 0.0f, 0.0f,
                    static_cast<float>(width), static_cast<float>(height));
        glUniform2f(blurLocs_.uViewport,
                    static_cast<float>(width), static_cast<float>(height));
        glUniform2f(blurLocs_.uDirection,
                    blurRadius / static_cast<float>(fboW_), 0.0f);
        glUniform1f(blurLocs_.uAlpha, 1.0f);
        glUniform4f(blurLocs_.uClipRect, 0.0f, 0.0f,
                    static_cast<float>(width), static_cast<float>(height));
        glUniform1f(blurLocs_.uClipBotRad, 0.0f);

        bindQuadVao();
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    // Bind main screen framebuffer
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, vpW_, vpH_);
    activeTargetW_ = vpW_;
    activeTargetH_ = vpH_;

    // Compute scaled top-center position matching MorphView.qml (transformOrigin: Item.Top)
    float localX = x + (static_cast<float>(width) * (1.0f - scale)) * 0.5f;
    float localY = y + offsetY;
    float sx, sy;
    tr.applyPoint(localX, localY, sx, sy);
    float sw = static_cast<float>(width) * scale * tr.sx;
    float sh = static_cast<float>(height) * scale * tr.sy;

    useProgram(blurProg_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (blurRadius > 0.15f) ? texB_ : texA_);
    glUniform4f(blurLocs_.uRect, sx, sy, sw, sh);
    glUniform2f(blurLocs_.uViewport,
                static_cast<float>(vpW_), static_cast<float>(vpH_));
    glUniform2f(blurLocs_.uDirection,
                0.0f, (blurRadius > 0.15f) ? (blurRadius / static_cast<float>(fboH_)) : 0.0f);
    glUniform1f(blurLocs_.uAlpha, finalAlpha);
    glUniform4f(blurLocs_.uClipRect, clip.x, clip.y, clip.w, clip.h);
    glUniform1f(blurLocs_.uClipBotRad, clip.bottomRadius);

    bindQuadVao();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    boundProg_ = 0;
    vaoBound_ = false;
}

} // namespace dn
