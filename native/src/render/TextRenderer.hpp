#pragma once

#include "../core/Theme.hpp"
#include "GlRenderer.hpp"
#include <GLES3/gl3.h>
#include <cairo/cairo.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

enum class FontWeight {
    Regular  = 400,
    Medium   = 500,
    DemiBold = 600,
    Bold     = 700
};

struct TextStyle {
    std::string family;
    int pixelSize = 13;
    FontWeight weight = FontWeight::Regular;
    bool tabularNums = false; // font.features: { "tnum": 1 }
    int letterSpacingPx = 0;
    int maxWidthPx = 0;       // > 0 enables Pango ellipsize right
};

struct TextTextureEntry {
    GLuint texId = 0;
    int width = 0;
    int height = 0;
    uint64_t lastUsedMs = 0;
};

struct TextCacheKey {
    int scale = 1;
    int pixelSize = 13;
    int weight = 400;
    int letterSpacingPx = 0;
    int maxWidthPx = 0;
    bool tabularNums = false;
    std::string family;
    std::string text;

    bool operator==(const TextCacheKey& o) const {
        return scale == o.scale &&
               pixelSize == o.pixelSize &&
               weight == o.weight &&
               letterSpacingPx == o.letterSpacingPx &&
               maxWidthPx == o.maxWidthPx &&
               tabularNums == o.tabularNums &&
               family == o.family &&
               text == o.text;
    }
};

struct TextCacheKeyHash {
    size_t operator()(const TextCacheKey& k) const noexcept {
        size_t h = std::hash<int>{}(k.scale);
        auto mix = [&h](size_t v) {
            h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        };
        mix(std::hash<int>{}(k.pixelSize));
        mix(std::hash<int>{}(k.weight));
        mix(std::hash<int>{}(k.letterSpacingPx));
        mix(std::hash<int>{}(k.maxWidthPx));
        mix(std::hash<bool>{}(k.tabularNums));
        mix(std::hash<std::string>{}(k.family));
        mix(std::hash<std::string>{}(k.text));
        return h;
    }
};

// PangoCairo-backed GPU text, Material Symbols ligature icon, and custom Cairo canvas renderer.
// Renders white premultiplied-alpha glyphs into cached OpenGL textures and draws them with
// arbitrary tint, scale, and opacity via GlRenderer.
class TextRenderer {
public:
    TextRenderer() = default;
    ~TextRenderer();

    bool init();
    void beginFrame();
    void clearCache();
    void setPixelSnap(bool snap) { pixelSnap_ = snap; }
    void setRenderScale(int scale) { renderScale_ = std::max(1, scale); }

    // Measure text without drawing
    void measureText(const std::string& text, const TextStyle& style, int& outW, int& outH);

    // Draw text at (x, y) top-left, or aligned vertically/horizontally
    void drawText(GlRenderer& gl, const std::string& text, float x, float y,
                  const TextStyle& style, const Color& color);

    void drawTextCentered(GlRenderer& gl, const std::string& text, float centerX, float centerY,
                          const TextStyle& style, const Color& color);

    void drawTextVCentered(GlRenderer& gl, const std::string& text, float leftX, float centerY,
                           const TextStyle& style, const Color& color);

    void drawTextRightVCentered(GlRenderer& gl, const std::string& text, float rightX, float centerY,
                                const TextStyle& style, const Color& color);

    // Material Symbols Rounded ligature icon (matches components/Icon.qml)
    void drawIcon(GlRenderer& gl, const std::string& iconName, float centerX, float centerY,
                  int pixelSize, const Color& color);

    // Helper for custom 2D vector canvases (Timer tick ruler, CPU sparkline, etc.)
    // Renders via Cairo into a persistent GL texture when dirty
    static GLuint uploadCairoSurface(cairo_surface_t* surf, GLuint existingTex = 0);

private:
    const TextTextureEntry& getOrRender(const std::string& text, const TextStyle& style);
    GLuint uploadCairoSurfaceReuse(cairo_surface_t* surf, GLuint existingTex = 0);
    void refreshFontOptions();
    void pruneCache(uint64_t nowMs);

    cairo_surface_t* measureSurf_ = nullptr;
    cairo_t* measureCr_ = nullptr;
    cairo_font_options_t* fontOpts_ = nullptr;
    uint64_t frameCounter_ = 0;
    uint64_t frameMs_ = 0;
    uint64_t lastPruneMs_ = 0;
    bool pixelSnap_ = true;
    int renderScale_ = 1;

    std::vector<uint8_t> rgbaScratch_;
    std::unordered_map<TextCacheKey, TextTextureEntry, TextCacheKeyHash> cache_;
};

} // namespace dn
