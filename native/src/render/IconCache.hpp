#pragma once

#include "../core/Theme.hpp"
#include <GLES3/gl3.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

struct CachedImage {
    GLuint texId = 0;
    int width = 0;
    int height = 0;
    uint64_t lastUsedMs = 0;
    bool failed = false;
};

// Freedesktop icon theme + local image (PNG/JPG/WebP/ICO/SVG) loader and GPU texture cache.
// Uses gdk-pixbuf-2.0 for raster images and librsvg-2.0 for crisp vector SVGs.
class IconCache {
public:
    IconCache() = default;
    ~IconCache();

    void init();
    void beginFrame();

    // Returns GL texture id (or 0 if unavailable). `iconNameOrPath` can be a Freedesktop
    // icon name (e.g. "firefox"), an absolute file path, or a file:// URL.
    GLuint getTexture(const std::string& iconNameOrPath, int targetPx);

    // Uploads raw RGBA8888 pixels (e.g. StatusNotifierItem IconPixmap) and caches by key.
    GLuint getOrUploadRgba(const std::string& cacheKey, int width, int height, const uint8_t* rgbaPixels);

    // Returns vibrant sampled accent color for a cached/resolvable album-art image (fallback Theme::green).
    Color getAccentColor(const std::string& iconNameOrPath);

    // Resolve Freedesktop icon name to an existing file path (cached)
    std::string resolveIconPath(const std::string& iconNameOrPath, int targetPx);

    void clear();

private:
    void buildSearchRoots();
    GLuint loadFileToTexture(const std::string& path, int targetPx, int& outW, int& outH);
    GLuint loadSvgToTexture(const std::string& path, int targetPx, int& outW, int& outH);
    GLuint loadRasterToTexture(const std::string& path, int targetPx, int& outW, int& outH);
    void pruneCache(uint64_t nowMs);

    uint64_t frameCounter_ = 0;
    uint64_t frameMs_ = 0;
    uint64_t lastPruneMs_ = 0;
    std::vector<std::string> iconSearchDirs_;
    std::unordered_map<std::string, std::string> pathCache_;
    std::unordered_map<std::string, CachedImage> texCache_;
    std::unordered_map<std::string, Color> accentCache_;
};

} // namespace dn
