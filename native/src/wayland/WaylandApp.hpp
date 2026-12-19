#pragma once

#include "../core/EventLoop.hpp"
#include "../render/GlRenderer.hpp"
#include "../render/IconCache.hpp"
#include "../render/TextRenderer.hpp"
#include "../ui/IslandWindow.hpp"

#include <EGL/egl.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wayland-egl.h>
#include <xkbcommon/xkbcommon.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace dn {

struct AppOptions {
    std::string initialPanel;
    std::string initialOsd;
    bool startExpanded = false;
    bool selfTest = false;
};

class WaylandApp;

struct OutputSurface {
    WaylandApp* app = nullptr;
    uint32_t registryName = 0;
    wl_output* output = nullptr;
    std::string name;
    int outputW = 1920;
    int outputH = 1080;
    int refreshMHz = 60000;
    int scale = 1;

    double refreshIntervalMs() const {
        return refreshMHz > 0 ? (1000000.0 / static_cast<double>(refreshMHz)) : 16.6667;
    }

    // Main overlay notch surface
    wl_surface* surface = nullptr;
    zwlr_layer_surface_v1* layerSurface = nullptr;
    wl_egl_window* eglWindow = nullptr;
    EGLSurface eglSurface = EGL_NO_SURFACE;
    wl_callback* frameCallback = nullptr;

    // Lazy click-outside fullscreen backdrop surface (WlrLayer.Top, transparent SHM 1x1 buffer)
    wl_surface* backdropSurface = nullptr;
    zwlr_layer_surface_v1* backdropLayerSurface = nullptr;
    bool backdropActive = false;

    int surfaceW = 1920;
    int surfaceH = 660;
    bool configured = false;
    bool needsRedraw = true;
    bool animating = true;
    bool wasAnimating = false;
    uint64_t frameCallbackSentNs = 0;

    // Cached layer-surface state
    int lastInputX = -1;
    int lastInputY = -1;
    int lastInputW = -1;
    int lastInputH = -1;
    bool lastExclusiveKb = false;
    int lastExclusiveZone = -999;
    int lastBufferScale = 1;

    IslandWindow island;
    uint64_t lastFrameNs = 0;
};

class WaylandApp {
public:
    WaylandApp();
    ~WaylandApp();

    bool init(const AppOptions& opts);
    int run();
    void stop() noexcept {
        running_ = false;
        loop_.wakeSignalSafe();
    }

    static std::string socketPath();
    static int sendIpcCommand(const std::string& cmd);

private:
    bool initWayland();
    bool initEglContext();
    bool initShmBackdropBuffer();
    bool initIpcSocket();
    void setupOutputSurface(OutputSurface& out);
    void destroyOutputSurface(OutputSurface& out);
    void setBackdropActive(OutputSurface& out, bool active);
    void cleanup();

    void handleIpcAccept();
    void executeCommand(const std::string& line, std::string& outReply);
    void markAllDirty(bool animate = true);
    void updateSurfaceState(OutputSurface& out);
    void requestFrame(OutputSurface& out);
    void renderOutput(OutputSurface& out);
    void setCursorShape(uint32_t serial);
    void ensureDataDevice();
    void destroyOffer(wl_data_offer* offer);
    void handleDndRead(short revents);
    void finishDndRead();

    OutputSurface* findOutputBySurface(wl_surface* surf);
    OutputSurface* findOutputByBackdrop(wl_surface* surf);
    OutputSurface* targetFocusedOutput();
    void dispatchKeyboardKey(uint32_t key);
    void scheduleKeyRepeat(uint32_t key, bool initial);
    void stopKeyRepeat();

public:
    // ── Wayland Static Listeners ──
    static void onRegistryGlobal(void* data, wl_registry* reg, uint32_t name, const char* iface, uint32_t version);
    static void onRegistryRemove(void* data, wl_registry* reg, uint32_t name);

    static void onOutputGeometry(void* data, wl_output* out, int32_t x, int32_t y, int32_t pw, int32_t ph,
                                 int32_t subpixel, const char* make, const char* model, int32_t transform);
    static void onOutputMode(void* data, wl_output* out, uint32_t flags, int32_t w, int32_t h, int32_t refresh);
    static void onOutputDone(void* data, wl_output* out);
    static void onOutputScale(void* data, wl_output* out, int32_t factor);
    static void onOutputName(void* data, wl_output* out, const char* name);
    static void onOutputDescription(void* data, wl_output* out, const char* desc);

    static void onLayerConfigure(void* data, zwlr_layer_surface_v1* surface, uint32_t serial, uint32_t w, uint32_t h);
    static void onLayerClosed(void* data, zwlr_layer_surface_v1* surface);
    static void onBackdropConfigure(void* data, zwlr_layer_surface_v1* surface, uint32_t serial, uint32_t w, uint32_t h);
    static void onBackdropClosed(void* data, zwlr_layer_surface_v1* surface);

    static void onFrameDone(void* data, wl_callback* cb, uint32_t time);

    static void onSeatCapabilities(void* data, wl_seat* seat, uint32_t caps);
    static void onSeatName(void* data, wl_seat* seat, const char* name);

    static void onPointerEnter(void* data, wl_pointer* ptr, uint32_t serial, wl_surface* surface, wl_fixed_t sx, wl_fixed_t sy);
    static void onPointerLeave(void* data, wl_pointer* ptr, uint32_t serial, wl_surface* surface);
    static void onPointerMotion(void* data, wl_pointer* ptr, uint32_t time, wl_fixed_t sx, wl_fixed_t sy);
    static void onPointerButton(void* data, wl_pointer* ptr, uint32_t serial, uint32_t time, uint32_t button, uint32_t state);
    static void onPointerAxis(void* data, wl_pointer* ptr, uint32_t time, uint32_t axis, wl_fixed_t value);
    static void onPointerFrame(void* data, wl_pointer* ptr);
    static void onPointerAxisSource(void* data, wl_pointer* ptr, uint32_t source);
    static void onPointerAxisStop(void* data, wl_pointer* ptr, uint32_t time, uint32_t axis);
    static void onPointerAxisDiscrete(void* data, wl_pointer* ptr, uint32_t axis, int32_t discrete);

    static void onKeyboardKeymap(void* data, wl_keyboard* kb, uint32_t format, int32_t fd, uint32_t size);
    static void onKeyboardEnter(void* data, wl_keyboard* kb, uint32_t serial, wl_surface* surface, wl_array* keys);
    static void onKeyboardLeave(void* data, wl_keyboard* kb, uint32_t serial, wl_surface* surface);
    static void onKeyboardKey(void* data, wl_keyboard* kb, uint32_t serial, uint32_t time, uint32_t key, uint32_t state);
    static void onKeyboardModifiers(void* data, wl_keyboard* kb, uint32_t serial, uint32_t modsDepressed,
                                    uint32_t modsLatched, uint32_t modsLocked, uint32_t group);
    static void onKeyboardRepeatInfo(void* data, wl_keyboard* kb, int32_t rate, int32_t delay);

    static void onDataOfferMime(void* data, wl_data_offer* offer, const char* mimeType);
    static void onDataOfferSourceActions(void* data, wl_data_offer* offer, uint32_t sourceActions);
    static void onDataOfferAction(void* data, wl_data_offer* offer, uint32_t dndAction);

    static void onDataDeviceOffer(void* data, wl_data_device* dev, wl_data_offer* offer);
    static void onDataDeviceEnter(void* data, wl_data_device* dev, uint32_t serial, wl_surface* surface,
                                  wl_fixed_t x, wl_fixed_t y, wl_data_offer* offer);
    static void onDataDeviceLeave(void* data, wl_data_device* dev);
    static void onDataDeviceMotion(void* data, wl_data_device* dev, uint32_t time, wl_fixed_t x, wl_fixed_t y);
    static void onDataDeviceDrop(void* data, wl_data_device* dev);
    static void onDataDeviceSelection(void* data, wl_data_device* dev, wl_data_offer* offer);

    // ── Event Loop ──
    EventLoop loop_;
    volatile bool running_ = false;
    bool wlReadConsumed_ = false;
    bool eglReady_ = false;
    bool glReady_ = false;

    // ── Wayland Globals ──
    wl_display* display_ = nullptr;
    wl_registry* registry_ = nullptr;
    wl_compositor* compositor_ = nullptr;
    wl_shm* shm_ = nullptr;
    wl_seat* seat_ = nullptr;
    zwlr_layer_shell_v1* layerShell_ = nullptr;
    wl_data_device_manager* dataDeviceManager_ = nullptr;
    uint32_t dataDeviceManagerVersion_ = 0;
    wl_data_device* dataDevice_ = nullptr;

    struct DataOfferState {
        WaylandApp* app = nullptr;
        wl_data_offer* offer = nullptr;
        bool hasUriList = false;
    };
    std::unordered_map<wl_data_offer*, std::unique_ptr<DataOfferState>> offers_;
    wl_data_offer* activeDndOffer_ = nullptr;
    uint32_t activeDndSerial_ = 0;
    OutputSurface* dndOutput_ = nullptr;
    wl_data_offer* dndFinishingOffer_ = nullptr;
    OutputSurface* dndDropTarget_ = nullptr;
    int dndReadFd_ = -1;
    std::string dndReadBuf_;

    wl_pointer* pointer_ = nullptr;
    wl_keyboard* keyboard_ = nullptr;
    wl_cursor_theme* cursorTheme_ = nullptr;
    wl_surface* cursorSurface_ = nullptr;

    // 1x1 transparent SHM buffer shared by click-outside backdrop surfaces
    wl_buffer* transparentBuf_ = nullptr;

    // ── XKB ──
    xkb_context* xkbContext_ = nullptr;
    xkb_keymap* xkbKeymap_ = nullptr;
    xkb_state* xkbState_ = nullptr;
    uint32_t modifiers_ = 0;
    int32_t kbRepeatRate_ = 25;
    int32_t kbRepeatDelay_ = 400;
    uint64_t kbRepeatTimerId_ = 0;
    uint32_t kbRepeatKey_ = 0;
    bool kbRepeatActive_ = false;

    // ── Shared EGL Context ──
    EGLDisplay eglDisplay_ = EGL_NO_DISPLAY;
    EGLContext eglContext_ = EGL_NO_CONTEXT;
    EGLConfig eglConfig_ = nullptr;
    EGLSurface currentEglSurface_ = EGL_NO_SURFACE;

    bool makeCurrent(EGLSurface surf);

    // ── Per-Monitor Outputs ──
    std::vector<std::unique_ptr<OutputSurface>> outputs_;
    OutputSurface* pointerOutput_ = nullptr;
    bool pointerOnBackdrop_ = false;
    OutputSurface* keyboardOutput_ = nullptr;
    float pointerX_ = 0.0f;
    float pointerY_ = 0.0f;

    // ── IPC Socket ──
    int ipcServerFd_ = -1;

    // ── Shared GPU Renderers ──
    GlRenderer glRenderer_;
    TextRenderer textRenderer_;
    IconCache iconCache_;
    bool textCacheDirty_ = false;
};

} // namespace dn
