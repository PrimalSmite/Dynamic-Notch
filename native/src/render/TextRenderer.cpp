#include "TextRenderer.hpp"
#include <pango/pangocairo.h>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <vector>

namespace dn {

static cairo_hint_style_t resolveHintStyle() {
    const auto& hs = Theme::instance().fontHintStyle;
    if (hs == "none") return CAIRO_HINT_STYLE_NONE;
    if (hs == "medium") return CAIRO_HINT_STYLE_MEDIUM;
    if (hs == "full") return CAIRO_HINT_STYLE_FULL;
    return CAIRO_HINT_STYLE_SLIGHT;
}

static void applyFontOptions(cairo_t* cr) {
    if (!cr) return;
    cairo_font_options_t* fopts = cairo_font_options_create();
    cairo_font_options_set_antialias(fopts, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(fopts, resolveHintStyle());
    cairo_font_options_set_hint_metrics(fopts, CAIRO_HINT_METRICS_ON);
    cairo_set_font_options(cr, fopts);
    cairo_font_options_destroy(fopts);
}

TextRenderer::~TextRenderer() {
    clearCache();
    if (measureCr_) cairo_destroy(measureCr_);
    if (measureSurf_) cairo_surface_destroy(measureSurf_);
}

void TextRenderer::clearCache() {
    for (auto& kv : cache_) {
        if (kv.second.texId) {
            glDeleteTextures(1, &kv.second.texId);
        }
    }
    cache_.clear();
    applyFontOptions(measureCr_);
}

bool TextRenderer::init() {
    measureSurf_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 8, 8);
    measureCr_ = cairo_create(measureSurf_);
    applyFontOptions(measureCr_);
    return true;
}

void TextRenderer::beginFrame() {
    frameCounter_++;
    if (frameCounter_ % 300 == 0 && cache_.size() > 512) {
        pruneCache();
    }
}

void TextRenderer::pruneCache() {
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (frameCounter_ - it->second.lastUsedFrame > 600) {
            if (it->second.texId) glDeleteTextures(1, &it->second.texId);
            it = cache_.erase(it);
        } else {
            ++it;
        }
    }
}

namespace {

void configurePangoLayout(PangoLayout* layout, const std::string& text, const TextStyle& style) {
    PangoFontDescription* desc = pango_font_description_new();
    std::string fam = style.family.empty() ? Theme::instance().fontFamily : style.family;
    // Provide clean fallback chain for SF Pro Rounded -> Inter -> sans-serif
    if (fam == "SF Pro Rounded") {
        fam = "SF Pro Rounded, Inter, Cantarell, Sans";
    }
    pango_font_description_set_family(desc, fam.c_str());
    pango_font_description_set_absolute_size(desc, std::max(1, style.pixelSize) * PANGO_SCALE);
    pango_font_description_set_weight(desc, static_cast<PangoWeight>(style.weight));
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);

    PangoAttrList* attrs = pango_attr_list_new();
    if (style.tabularNums) {
        PangoAttribute* tnum = pango_attr_font_features_new("tnum=1");
        pango_attr_list_insert(attrs, tnum);
    }
    if (style.letterSpacingPx != 0) {
        PangoAttribute* ls = pango_attr_letter_spacing_new(style.letterSpacingPx * PANGO_SCALE);
        pango_attr_list_insert(attrs, ls);
    }
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);

    if (style.maxWidthPx > 0) {
        pango_layout_set_width(layout, style.maxWidthPx * PANGO_SCALE);
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
        pango_layout_set_single_paragraph_mode(layout, TRUE);
    } else {
        pango_layout_set_width(layout, -1);
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);
    }

    pango_layout_set_text(layout, text.c_str(), static_cast<int>(text.size()));
}

std::string makeKey(const std::string& text, const TextStyle& s, int scale) {
    std::ostringstream oss;
    oss << scale << '|' << s.family << '|' << s.pixelSize << '|' << static_cast<int>(s.weight)
        << '|' << (s.tabularNums ? '1' : '0') << '|' << s.letterSpacingPx
        << '|' << s.maxWidthPx << '|' << text;
    return oss.str();
}

} // namespace

GLuint TextRenderer::uploadCairoSurface(cairo_surface_t* surf, GLuint existingTex) {
    cairo_surface_flush(surf);
    int w = cairo_image_surface_get_width(surf);
    int h = cairo_image_surface_get_height(surf);
    int stride = cairo_image_surface_get_stride(surf);
    const unsigned char* data = cairo_image_surface_get_data(surf);

    // Convert Cairo native endian ARGB32 (B, G, R, A on little-endian x86_64) to RGBA8
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(data + y * stride);
        uint8_t* dstRow = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x) {
            uint32_t px = srcRow[x];
            uint8_t a = static_cast<uint8_t>((px >> 24) & 0xFF);
            uint8_t r = static_cast<uint8_t>((px >> 16) & 0xFF);
            uint8_t g = static_cast<uint8_t>((px >> 8) & 0xFF);
            uint8_t b = static_cast<uint8_t>(px & 0xFF);
            dstRow[x * 4 + 0] = r;
            dstRow[x * 4 + 1] = g;
            dstRow[x * 4 + 2] = b;
            dstRow[x * 4 + 3] = a;
        }
    }

    GLuint tex = existingTex;
    if (!tex) glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return tex;
}

const TextTextureEntry& TextRenderer::getOrRender(const std::string& text, const TextStyle& style) {
    int baseSc = std::max(1, renderScale_);
    int ss = (baseSc == 1) ? std::clamp(Theme::instance().textSupersample, 1, 2) : 1;
    int sc = baseSc * ss;
    std::string key = makeKey(text, style, sc);
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        it->second.lastUsedFrame = frameCounter_;
        return it->second;
    }

    TextTextureEntry entry;
    entry.lastUsedFrame = frameCounter_;

    if (text.empty()) {
        auto [ins, _] = cache_.emplace(std::move(key), entry);
        return ins->second;
    }

    TextStyle scaledStyle = style;
    scaledStyle.pixelSize = std::max(1, style.pixelSize * sc);
    scaledStyle.letterSpacingPx = style.letterSpacingPx * sc;
    scaledStyle.maxWidthPx = style.maxWidthPx * sc;

    PangoLayout* measureLayout = pango_cairo_create_layout(measureCr_);
    configurePangoLayout(measureLayout, text, scaledStyle);

    PangoRectangle inkRect, logicalRect;
    pango_layout_get_pixel_extents(measureLayout, &inkRect, &logicalRect);
    g_object_unref(measureLayout);

    int w = std::max(1, logicalRect.width);
    int h = std::max(1, logicalRect.height);
    if (style.family == Theme::instance().iconFamily) {
        w = std::max(w, scaledStyle.pixelSize + 2 * sc);
        h = std::max(h, scaledStyle.pixelSize + 2 * sc);
    }
    // Round texture dimensions to exact multiples of renderScale_ so logical (entry.width * sc)
    // ALWAYS equals physical texture dimensions (bit-exact 1:1 texel mapping at any HiDPI scale).
    // Keep logical height (and icon width) even so centered draws (cx - w*0.5, cy - h*0.5)
    // land on exact integer pixels at rest with zero half-pixel jump when animations settle.
    int logicalW = (w + sc - 1) / sc;
    int logicalH = (h + sc - 1) / sc;
    if (style.family == Theme::instance().iconFamily && (logicalW & 1)) ++logicalW;
    if (logicalH & 1) ++logicalH;
    w = logicalW * sc;
    h = logicalH * sc;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);

    cairo_font_options_t* fopts = cairo_font_options_create();
    cairo_font_options_set_antialias(fopts, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(fopts, resolveHintStyle());
    cairo_font_options_set_hint_metrics(fopts, CAIRO_HINT_METRICS_ON);
    cairo_set_font_options(cr, fopts);

    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);

    PangoLayout* layout = pango_cairo_create_layout(cr);
    pango_cairo_context_set_font_options(pango_layout_get_context(layout), fopts);
    cairo_font_options_destroy(fopts);
    configurePangoLayout(layout, text, scaledStyle);

    if (style.family == Theme::instance().iconFamily) {
        int lw = 0, lh = 0;
        pango_layout_get_pixel_size(layout, &lw, &lh);
        cairo_move_to(cr, std::floor((w - lw) * 0.5), std::floor((h - lh) * 0.5));
    } else {
        cairo_move_to(cr, 0.0, 0.0);
    }

    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_destroy(cr);

    entry.texId = uploadCairoSurface(surf);
    entry.width = logicalW;
    entry.height = logicalH;
    cairo_surface_destroy(surf);

    auto [ins, _] = cache_.emplace(std::move(key), entry);
    return ins->second;
}

void TextRenderer::measureText(const std::string& text, const TextStyle& style, int& outW, int& outH) {
    if (text.empty()) {
        outW = 0;
        outH = style.pixelSize;
        return;
    }
    const auto& e = getOrRender(text, style);
    outW = e.width;
    outH = e.height;
}

void TextRenderer::drawText(GlRenderer& gl, const std::string& text, float x, float y,
                            const TextStyle& style, const Color& color) {
    if (text.empty() || color.a <= 0.001f) return;
    const auto& e = getOrRender(text, style);
    if (!e.texId) return;
    gl.drawTexture(e.texId, x, y,
                   static_cast<float>(e.width), static_cast<float>(e.height), color, 0.0f, true, true);
}

void TextRenderer::drawTextCentered(GlRenderer& gl, const std::string& text, float centerX, float centerY,
                                    const TextStyle& style, const Color& color) {
    if (text.empty() || color.a <= 0.001f) return;
    const auto& e = getOrRender(text, style);
    if (!e.texId) return;
    gl.drawTexture(e.texId, centerX - e.width * 0.5f, centerY - e.height * 0.5f,
                   static_cast<float>(e.width), static_cast<float>(e.height), color, 0.0f, true, true);
}

void TextRenderer::drawTextVCentered(GlRenderer& gl, const std::string& text, float leftX, float centerY,
                                     const TextStyle& style, const Color& color) {
    if (text.empty() || color.a <= 0.001f) return;
    const auto& e = getOrRender(text, style);
    if (!e.texId) return;
    gl.drawTexture(e.texId, leftX, centerY - e.height * 0.5f,
                   static_cast<float>(e.width), static_cast<float>(e.height), color, 0.0f, true, true);
}

void TextRenderer::drawTextRightVCentered(GlRenderer& gl, const std::string& text, float rightX, float centerY,
                                          const TextStyle& style, const Color& color) {
    if (text.empty() || color.a <= 0.001f) return;
    const auto& e = getOrRender(text, style);
    if (!e.texId) return;
    gl.drawTexture(e.texId, rightX - static_cast<float>(e.width), centerY - e.height * 0.5f,
                   static_cast<float>(e.width), static_cast<float>(e.height), color, 0.0f, true, true);
}

void TextRenderer::drawIcon(GlRenderer& gl, const std::string& iconName, float centerX, float centerY,
                            int pixelSize, const Color& color) {
    if (iconName.empty() || color.a <= 0.001f) return;
    TextStyle st;
    st.family = Theme::instance().iconFamily;
    st.pixelSize = pixelSize;
    st.weight = FontWeight::Regular;
    drawTextCentered(gl, iconName, centerX, centerY, st, color);
}

} // namespace dn
