#include "IconCache.hpp"
#include "../core/EventLoop.hpp"

#include <algorithm>
#include <cairo/cairo.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <librsvg/rsvg.h>

namespace dn {

namespace fs = std::filesystem;

static std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], '\0'};
            char* end = nullptr;
            long v = std::strtol(hex, &end, 16);
            if (end == hex + 2) {
                out.push_back(static_cast<char>(v));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

static bool endsWithCI(const std::string& s, const char* suf) {
    size_t slen = std::strlen(suf);
    if (s.size() < slen) return false;
    for (size_t i = 0; i < slen; ++i) {
        char a = s[s.size() - slen + i];
        char b = suf[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

IconCache::~IconCache() {
    clear();
}

void IconCache::clear() {
    for (auto& [k, e] : texCache_) {
        if (e.texId) {
            glDeleteTextures(1, &e.texId);
        }
    }
    texCache_.clear();
    pathCache_.clear();
    accentCache_.clear();
}

void IconCache::init() {
    buildSearchRoots();
    frameMs_ = EventLoop::monotonicMs();
    lastPruneMs_ = frameMs_;
}

void IconCache::beginFrame() {
    frameCounter_++;
    frameMs_ = EventLoop::monotonicMs();
    if (texCache_.size() > 512 && frameMs_ >= lastPruneMs_ + 5000ULL) {
        lastPruneMs_ = frameMs_;
        pruneCache(frameMs_);
    }
}

void IconCache::buildSearchRoots() {
    iconSearchDirs_.clear();

    const char* homeEnv = std::getenv("HOME");
    std::string home = homeEnv ? homeEnv : "/tmp";
    const char* xdgDataHomeEnv = std::getenv("XDG_DATA_HOME");
    std::string xdgDataHome = (xdgDataHomeEnv && xdgDataHomeEnv[0]) ? xdgDataHomeEnv : (home + "/.local/share");

    // Detect active GTK icon theme name if configured
    std::vector<std::string> themes;
    auto readGtkTheme = [&](const std::string& iniPath) {
        std::ifstream f(iniPath);
        if (!f.is_open()) return;
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("gtk-icon-theme-name=", 0) == 0) {
                std::string th = line.substr(20);
                while (!th.empty() && (th.back() == '\r' || th.back() == '\n' || th.back() == ' ')) th.pop_back();
                if (!th.empty()) themes.push_back(th);
            }
        }
    };
    const char* xdgCfg = std::getenv("XDG_CONFIG_HOME");
    std::string cfg = (xdgCfg && xdgCfg[0]) ? xdgCfg : (home + "/.config");
    readGtkTheme(cfg + "/gtk-3.0/settings.ini");
    readGtkTheme(cfg + "/gtk-4.0/settings.ini");

    // Common fallback icon themes
    const char* fallbacks[] = {"Papirus-Dark", "Papirus", "breeze-dark", "breeze", "Adwaita", "hicolor"};
    for (const char* fb : fallbacks) {
        if (std::find(themes.begin(), themes.end(), fb) == themes.end()) {
            themes.emplace_back(fb);
        }
    }

    std::vector<std::string> baseDirs = {
        xdgDataHome + "/icons",
        home + "/.icons",
        "/usr/share/icons",
        "/var/lib/flatpak/exports/share/icons",
        xdgDataHome + "/flatpak/exports/share/icons",
    };

    const char* subPaths[] = {
        "scalable/apps",
        "48x48/apps",
        "64x64/apps",
        "128x128/apps",
        "256x256/apps",
        "32x32/apps",
        "24x24/apps",
        "22x22/apps",
        "symbolic/apps",
        "scalable/status",
        "symbolic/status",
        "24x24/status",
        "22x22/status",
        "32x32/status",
        "24x24/panel",
        "22x22/panel",
        "scalable/panel",
        "status/24",
        "status/22",
        "panel/24",
        "panel/22",
        "scalable/categories",
        "48x48/categories",
        "scalable/places",
        "48x48/places",
        "scalable/devices",
        "48x48/devices",
        "scalable/mimetypes",
        "48x48/mimetypes",
        "apps/scalable",
        "apps/48",
        "apps/64",
    };

    std::error_code ec;
    for (const auto& th : themes) {
        for (const auto& base : baseDirs) {
            std::string themeRoot = base + "/" + th;
            if (!fs::is_directory(themeRoot, ec)) continue;
            for (const char* sub : subPaths) {
                std::string full = themeRoot + "/" + sub;
                if (fs::is_directory(full, ec)) {
                    iconSearchDirs_.push_back(full);
                }
            }
        }
    }

    if (fs::is_directory("/usr/share/pixmaps", ec)) {
        iconSearchDirs_.push_back("/usr/share/pixmaps");
    }
    if (fs::is_directory(xdgDataHome + "/appimages/icons", ec)) {
        iconSearchDirs_.push_back(xdgDataHome + "/appimages/icons");
    }
}

std::string IconCache::resolveIconPath(const std::string& iconNameOrPath, int /*targetPx*/) {
    if (iconNameOrPath.empty()) return {};

    auto it = pathCache_.find(iconNameOrPath);
    if (it != pathCache_.end()) return it->second;

    std::string cleaned = iconNameOrPath;
    if (cleaned.rfind("file://", 0) == 0) {
        cleaned = urlDecode(cleaned.substr(7));
    }

    std::error_code ec;
    if (!cleaned.empty() && cleaned[0] == '/') {
        std::string found = fs::is_regular_file(cleaned, ec) ? cleaned : std::string();
        pathCache_[iconNameOrPath] = found;
        return found;
    }

    // Strip extension if someone passed "foo.png" as theme name
    std::string stem = cleaned;
    for (const char* ext : {".png", ".svg", ".xpm", ".ico"}) {
        if (endsWithCI(stem, ext)) {
            stem = stem.substr(0, stem.size() - std::strlen(ext));
            break;
        }
    }

    const char* exts[] = {".svg", ".png", ".xpm", ".ico"};
    for (const auto& dir : iconSearchDirs_) {
        for (const char* ext : exts) {
            std::string cand = dir + "/" + stem + ext;
            if (fs::is_regular_file(cand, ec)) {
                pathCache_[iconNameOrPath] = cand;
                return cand;
            }
        }
    }

    pathCache_[iconNameOrPath] = {};
    return {};
}

GLuint IconCache::getTexture(const std::string& iconNameOrPath, int targetPx) {
    if (iconNameOrPath.empty() || targetPx <= 0) return 0;

    uint64_t nowMs = frameMs_ ? frameMs_ : EventLoop::monotonicMs();
    std::string cacheKey = iconNameOrPath + "#" + std::to_string(targetPx);
    auto it = texCache_.find(cacheKey);
    if (it != texCache_.end()) {
        it->second.lastUsedMs = nowMs;
        return it->second.failed ? 0 : it->second.texId;
    }

    CachedImage entry;
    entry.lastUsedMs = nowMs;

    std::string path = resolveIconPath(iconNameOrPath, targetPx);
    if (path.empty()) {
        entry.failed = true;
        texCache_.emplace(std::move(cacheKey), entry);
        return 0;
    }

    entry.texId = loadFileToTexture(path, targetPx, entry.width, entry.height);
    entry.failed = (entry.texId == 0);
    texCache_.emplace(std::move(cacheKey), entry);
    return entry.texId;
}

GLuint IconCache::loadFileToTexture(const std::string& path, int targetPx, int& outW, int& outH) {
    if (endsWithCI(path, ".svg")) {
        return loadSvgToTexture(path, targetPx, outW, outH);
    }
    return loadRasterToTexture(path, targetPx, outW, outH);
}

GLuint IconCache::loadSvgToTexture(const std::string& path, int targetPx, int& outW, int& outH) {
    GError* err = nullptr;
    RsvgHandle* handle = rsvg_handle_new_from_file(path.c_str(), &err);
    if (!handle) {
        if (err) g_error_free(err);
        return 0;
    }

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, targetPx, targetPx);
    cairo_t* cr = cairo_create(surf);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    RsvgRectangle viewport{0.0, 0.0, static_cast<double>(targetPx), static_cast<double>(targetPx)};
    gboolean ok = rsvg_handle_render_document(handle, cr, &viewport, &err);
    if (err) g_error_free(err);

    cairo_destroy(cr);
    g_object_unref(handle);

    if (!ok) {
        cairo_surface_destroy(surf);
        return 0;
    }

    cairo_surface_flush(surf);
    int w = cairo_image_surface_get_width(surf);
    int h = cairo_image_surface_get_height(surf);
    int stride = cairo_image_surface_get_stride(surf);
    const uint8_t* src = cairo_image_surface_get_data(surf);

    // Cairo ARGB32 on little-endian is BGRA premultiplied -> convert to RGBA premultiplied
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = src + y * stride;
        uint8_t* dst = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = row[x * 4 + 2];
            dst[x * 4 + 1] = row[x * 4 + 1];
            dst[x * 4 + 2] = row[x * 4 + 0];
            dst[x * 4 + 3] = row[x * 4 + 3];
        }
    }
    cairo_surface_destroy(surf);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    outW = w;
    outH = h;
    return tex;
}

GLuint IconCache::loadRasterToTexture(const std::string& path, int targetPx, int& outW, int& outH) {
    GError* err = nullptr;
    GdkPixbuf* pb = gdk_pixbuf_new_from_file_at_scale(path.c_str(), targetPx, targetPx, TRUE, &err);
    if (!pb) {
        if (err) g_error_free(err);
        return 0;
    }

    int w = gdk_pixbuf_get_width(pb);
    int h = gdk_pixbuf_get_height(pb);
    int channels = gdk_pixbuf_get_n_channels(pb);
    int stride = gdk_pixbuf_get_rowstride(pb);
    const uint8_t* pixels = gdk_pixbuf_get_pixels(pb);

    // Sample vibrant accent color while pixels are in memory (matches Island.qml art sampler)
    double sumR = 0.0, sumG = 0.0, sumB = 0.0, sumW = 0.0;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = pixels + y * stride;
        for (int x = 0; x < w; ++x) {
            float r = row[x * channels + 0] / 255.0f;
            float g = row[x * channels + 1] / 255.0f;
            float b = row[x * channels + 2] / 255.0f;
            float mx = std::max({r, g, b});
            float mn = std::min({r, g, b});
            float sat = (mx > 1e-4f) ? (mx - mn) / mx : 0.0f;
            float lum = 0.299f * r + 0.587f * g + 0.114f * b;
            if (lum < 0.12f || lum > 0.94f) continue;
            double wt = (0.15 + sat * sat * 2.5) * (0.4 + lum);
            sumR += r * wt;
            sumG += g * wt;
            sumB += b * wt;
            sumW += wt;
        }
    }
    if (sumW > 1e-3) {
        float ar = static_cast<float>(sumR / sumW);
        float ag = static_cast<float>(sumG / sumW);
        float ab = static_cast<float>(sumB / sumW);
        // Lift brightness slightly so dark covers still read clearly on black notch
        float mx = std::max({ar, ag, ab, 0.01f});
        if (mx < 0.72f) {
            float boost = 0.72f / mx;
            ar = std::min(1.0f, ar * boost);
            ag = std::min(1.0f, ag * boost);
            ab = std::min(1.0f, ab * boost);
        }
        accentCache_[path] = Color(ar, ag, ab, 1.0f);
    }

    // Convert straight RGB/RGBA to premultiplied RGBA to match GlRenderer's blend mode (GL_ONE, GL_ONE_MINUS_SRC_ALPHA)
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = pixels + y * stride;
        uint8_t* dst = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x) {
            uint8_t r = row[x * channels + 0];
            uint8_t g = row[x * channels + 1];
            uint8_t b = row[x * channels + 2];
            uint8_t a = (channels >= 4) ? row[x * channels + 3] : 255;
            dst[x * 4 + 0] = static_cast<uint8_t>((static_cast<uint16_t>(r) * a + 127) / 255);
            dst[x * 4 + 1] = static_cast<uint8_t>((static_cast<uint16_t>(g) * a + 127) / 255);
            dst[x * 4 + 2] = static_cast<uint8_t>((static_cast<uint16_t>(b) * a + 127) / 255);
            dst[x * 4 + 3] = a;
        }
    }
    g_object_unref(pb);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    outW = w;
    outH = h;
    return tex;
}

GLuint IconCache::getOrUploadRgba(const std::string& cacheKey, int width, int height, const uint8_t* rgbaPixels) {
    if (cacheKey.empty() || width <= 0 || height <= 0 || !rgbaPixels) return 0;
    uint64_t nowMs = frameMs_ ? frameMs_ : EventLoop::monotonicMs();
    auto it = texCache_.find(cacheKey);
    if (it != texCache_.end()) {
        it->second.lastUsedMs = nowMs;
        return it->second.texId;
    }

    // Premultiply straight RGBA to match GlRenderer's (GL_ONE, GL_ONE_MINUS_SRC_ALPHA)
    size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint8_t> premul(count * 4);
    for (size_t i = 0; i < count; ++i) {
        uint8_t r = rgbaPixels[i * 4 + 0];
        uint8_t g = rgbaPixels[i * 4 + 1];
        uint8_t b = rgbaPixels[i * 4 + 2];
        uint8_t a = rgbaPixels[i * 4 + 3];
        premul[i * 4 + 0] = static_cast<uint8_t>((static_cast<uint16_t>(r) * a + 127) / 255);
        premul[i * 4 + 1] = static_cast<uint8_t>((static_cast<uint16_t>(g) * a + 127) / 255);
        premul[i * 4 + 2] = static_cast<uint8_t>((static_cast<uint16_t>(b) * a + 127) / 255);
        premul[i * 4 + 3] = a;
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, premul.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    CachedImage img;
    img.texId = tex;
    img.width = width;
    img.height = height;
    img.lastUsedMs = nowMs;
    texCache_[cacheKey] = img;
    return tex;
}

Color IconCache::getAccentColor(const std::string& iconNameOrPath) {
    if (iconNameOrPath.empty()) return Theme::text;
    std::string resolved = resolveIconPath(iconNameOrPath, 36);
    if (resolved.empty()) return Theme::text;
    auto it = accentCache_.find(resolved);
    if (it != accentCache_.end()) return it->second;
    // Trigger raster load once to populate accentCache_
    getTexture(iconNameOrPath, 36);
    it = accentCache_.find(resolved);
    if (it != accentCache_.end()) return it->second;
    accentCache_[resolved] = Theme::text;
    return Theme::text;
}

void IconCache::pruneCache(uint64_t nowMs) {
    for (auto it = texCache_.begin(); it != texCache_.end();) {
        if (nowMs > it->second.lastUsedMs + 120000ULL) {
            if (it->second.texId) {
                glDeleteTextures(1, &it->second.texId);
            }
            it = texCache_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace dn
