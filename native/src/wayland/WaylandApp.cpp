#include "WaylandApp.hpp"
#include "../core/ProcessUtil.hpp"
#include "../services/ServiceHub.hpp"

#include <GLES3/gl3.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace dn {

// ── Listener Tables ──

static const wl_registry_listener kRegistryListener = {
    .global = WaylandApp::onRegistryGlobal,
    .global_remove = WaylandApp::onRegistryRemove,
};

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
static const wl_output_listener kOutputListener = {
    .geometry = WaylandApp::onOutputGeometry,
    .mode = WaylandApp::onOutputMode,
    .done = WaylandApp::onOutputDone,
    .scale = WaylandApp::onOutputScale,
    .name = WaylandApp::onOutputName,
    .description = WaylandApp::onOutputDescription,
};

static const zwlr_layer_surface_v1_listener kLayerSurfaceListener = {
    .configure = WaylandApp::onLayerConfigure,
    .closed = WaylandApp::onLayerClosed,
};

static const zwlr_layer_surface_v1_listener kBackdropListener = {
    .configure = WaylandApp::onBackdropConfigure,
    .closed = WaylandApp::onBackdropClosed,
};

static const wl_callback_listener kFrameListener = {
    .done = WaylandApp::onFrameDone,
};

static const wl_seat_listener kSeatListener = {
    .capabilities = WaylandApp::onSeatCapabilities,
    .name = WaylandApp::onSeatName,
};

static const wl_pointer_listener kPointerListener = {
    .enter = WaylandApp::onPointerEnter,
    .leave = WaylandApp::onPointerLeave,
    .motion = WaylandApp::onPointerMotion,
    .button = WaylandApp::onPointerButton,
    .axis = WaylandApp::onPointerAxis,
    .frame = WaylandApp::onPointerFrame,
    .axis_source = WaylandApp::onPointerAxisSource,
    .axis_stop = WaylandApp::onPointerAxisStop,
    .axis_discrete = WaylandApp::onPointerAxisDiscrete,
};
#pragma GCC diagnostic pop

static const wl_keyboard_listener kKeyboardListener = {
    .keymap = WaylandApp::onKeyboardKeymap,
    .enter = WaylandApp::onKeyboardEnter,
    .leave = WaylandApp::onKeyboardLeave,
    .key = WaylandApp::onKeyboardKey,
    .modifiers = WaylandApp::onKeyboardModifiers,
    .repeat_info = WaylandApp::onKeyboardRepeatInfo,
};

static const wl_data_offer_listener kDataOfferListener = {
    .offer = WaylandApp::onDataOfferMime,
    .source_actions = WaylandApp::onDataOfferSourceActions,
    .action = WaylandApp::onDataOfferAction,
};

static const wl_data_device_listener kDataDeviceListener = {
    .data_offer = WaylandApp::onDataDeviceOffer,
    .enter = WaylandApp::onDataDeviceEnter,
    .leave = WaylandApp::onDataDeviceLeave,
    .motion = WaylandApp::onDataDeviceMotion,
    .drop = WaylandApp::onDataDeviceDrop,
    .selection = WaylandApp::onDataDeviceSelection,
};

WaylandApp::WaylandApp() = default;

WaylandApp::~WaylandApp() {
    stopKeyRepeat();
    cleanup();
}

std::string WaylandApp::socketPath() {
    const char* runtimeDir = std::getenv("XDG_RUNTIME_DIR");
    if (runtimeDir && runtimeDir[0] != '\0') {
        return std::string(runtimeDir) + "/dynamic-notch-native.sock";
    }
    return "/tmp/dynamic-notch-native.sock";
}

int WaylandApp::sendIpcCommand(const std::string& cmd) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        std::perror("socket");
        return 1;
    }

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::string path = socketPath();
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        std::fprintf(stderr, "Failed to connect to %s (is dynamic-notch running?)\n", path.c_str());
        close(fd);
        return 1;
    }

    std::string payload = cmd + "\n";
    ssize_t written = write(fd, payload.data(), payload.size());
    (void)written;
    shutdown(fd, SHUT_WR);

    struct timeval tv {0, 500000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::string reply;
    char buf[1024];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n > 0) reply.append(buf, static_cast<size_t>(n));
        else break;
    }
    close(fd);

    if (!reply.empty()) {
        if (reply.rfind("ERR:", 0) == 0) {
            std::fprintf(stderr, "%s", reply.c_str());
            if (reply.back() != '\n') std::fprintf(stderr, "\n");
            return 1;
        }
        std::fwrite(reply.data(), 1, reply.size(), stdout);
        if (reply.back() != '\n') std::fputc('\n', stdout);
    }
    return 0;
}

bool WaylandApp::init(const AppOptions& opts) {
    // Load preferences & real services first so Theme::uiScale is applied before creating surfaces
    auto& hub = ServiceHub::instance();
    hub.onStateChanged = [this]() {
        markAllDirty(true);
    };
    hub.onConfigReloaded = [this]() {
        textCacheDirty_ = true;
        markAllDirty(true);
    };
    hub.onShowOsd = [this](const std::string& kind, int impulseDir) {
        if (auto* target = targetFocusedOutput()) {
            target->island.showOsd(kind, impulseDir);
            target->needsRedraw = true;
            target->animating = true;
        }
    };
    hub.onCancelOsd = [this](const std::string& kind) {
        for (auto& out : outputs_) {
            out->island.cancelOsd(kind);
            out->needsRedraw = true;
            out->animating = true;
        }
    };
    hub.init(loop_);

    xkbContext_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!xkbContext_) {
        std::fprintf(stderr, "Failed to create xkb_context\n");
        return false;
    }

    if (!initWayland()) return false;
    if (!initEglContext()) return false;
    initShmBackdropBuffer();

    // Ensure at least one output surface exists even if compositor announced no wl_output yet
    if (outputs_.empty()) {
        auto fallback = std::make_unique<OutputSurface>();
        fallback->app = this;
        outputs_.push_back(std::move(fallback));
    }

    for (auto& out : outputs_) {
        setupOutputSurface(*out);
    }

    wl_display_roundtrip(display_);

    if (!glReady_) {
        std::fprintf(stderr, "Failed to initialize OpenGL ES 3.0 renderer\n");
        return false;
    }

    initIpcSocket();

    // Register Wayland display fd & IPC fd on EventLoop
    int wlFd = wl_display_get_fd(display_);
    loop_.addFd(wlFd, POLLIN, [this](short revents) {
        wlReadConsumed_ = true;
        if (revents & (POLLERR | POLLHUP)) {
            wl_display_cancel_read(display_);
            running_ = false;
            return;
        }
        if (wl_display_read_events(display_) < 0) {
            running_ = false;
            return;
        }
        if (wl_display_dispatch_pending(display_) < 0) {
            running_ = false;
        }
    });

    if (ipcServerFd_ >= 0) {
        loop_.addFd(ipcServerFd_, POLLIN, [this](short revents) {
            if (revents & POLLIN) handleIpcAccept();
        });
    }

    if (auto* target = targetFocusedOutput()) {
        if (opts.startExpanded) target->island.toggle();
        if (!opts.initialPanel.empty()) target->island.openPanel(opts.initialPanel);
        if (!opts.initialOsd.empty()) target->island.showOsd(opts.initialOsd, 0);
    }

    markAllDirty(true);
    return true;
}

bool WaylandApp::initWayland() {
    display_ = wl_display_connect(nullptr);
    if (!display_) {
        std::fprintf(stderr, "Failed to connect to Wayland display (is WAYLAND_DISPLAY set?)\n");
        return false;
    }

    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistryListener, this);
    wl_display_roundtrip(display_);
    wl_display_roundtrip(display_); // second roundtrip so wl_output name/mode/scale arrive

    if (!compositor_) {
        std::fprintf(stderr, "Wayland compositor missing wl_compositor\n");
        return false;
    }
    if (!layerShell_) {
        std::fprintf(stderr, "Wayland compositor missing zwlr_layer_shell_v1\n");
        return false;
    }
    if (shm_) {
        cursorTheme_ = wl_cursor_theme_load(nullptr, 24, shm_);
        cursorSurface_ = wl_compositor_create_surface(compositor_);
    }
    return true;
}

bool WaylandApp::initEglContext() {
    eglDisplay_ = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(display_));
    if (eglDisplay_ == EGL_NO_DISPLAY) {
        std::fprintf(stderr, "eglGetDisplay failed\n");
        return false;
    }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(eglDisplay_, &major, &minor)) {
        std::fprintf(stderr, "eglInitialize failed\n");
        return false;
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API)) {
        std::fprintf(stderr, "eglBindAPI failed\n");
        return false;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLint numConfigs = 0;
    if (!eglChooseConfig(eglDisplay_, configAttribs, &eglConfig_, 1, &numConfigs) || numConfigs < 1) {
        const EGLint fallbackAttribs[] = {
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE
        };
        if (!eglChooseConfig(eglDisplay_, fallbackAttribs, &eglConfig_, 1, &numConfigs) || numConfigs < 1) {
            std::fprintf(stderr, "eglChooseConfig failed\n");
            return false;
        }
    }

    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE
    };
    eglContext_ = eglCreateContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, contextAttribs);
    if (eglContext_ == EGL_NO_CONTEXT) {
        std::fprintf(stderr, "eglCreateContext (OpenGL ES 3.0) failed\n");
        return false;
    }
    eglReady_ = true;
    return true;
}

bool WaylandApp::initShmBackdropBuffer() {
    if (!shm_) return false;
    int fd = memfd_create("dn-backdrop", MFD_CLOEXEC);
    if (fd < 0) return false;
    const size_t sz = 4; // 1x1 ARGB8888 transparent pixel
    if (ftruncate(fd, static_cast<off_t>(sz)) < 0) {
        close(fd);
        return false;
    }
    void* map = mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map != MAP_FAILED) {
        std::memset(map, 0, sz);
        munmap(map, sz);
    }
    wl_shm_pool* pool = wl_shm_create_pool(shm_, fd, static_cast<int32_t>(sz));
    transparentBuf_ = wl_shm_pool_create_buffer(pool, 0, 1, 1, 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    return transparentBuf_ != nullptr;
}

bool WaylandApp::makeCurrent(EGLSurface surf) {
    if (surf == EGL_NO_SURFACE) return false;
    if (currentEglSurface_ == surf) return true;
    if (!eglMakeCurrent(eglDisplay_, surf, surf, eglContext_)) {
        currentEglSurface_ = EGL_NO_SURFACE;
        return false;
    }
    currentEglSurface_ = surf;
    return true;
}

void WaylandApp::setupOutputSurface(OutputSurface& out) {
    if (out.surface || !compositor_ || !layerShell_ || !eglReady_) return;

    auto& T = Theme::instance();
    out.surfaceW = std::max(640, out.outputW);
    out.surfaceH = std::min(out.outputH, T.px(660));
    out.lastBufferScale = std::max(1, out.scale);

    out.surface = wl_compositor_create_surface(compositor_);
    wl_surface_set_buffer_scale(out.surface, out.lastBufferScale);

    out.layerSurface = zwlr_layer_shell_v1_get_layer_surface(
        layerShell_, out.surface, out.output,
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "dynamic-notch");

    zwlr_layer_surface_v1_set_anchor(
        out.layerSurface,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_size(out.layerSurface, 0, static_cast<uint32_t>(out.surfaceH));
    zwlr_layer_surface_v1_set_exclusive_zone(out.layerSurface, T.compactH());
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        out.layerSurface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    zwlr_layer_surface_v1_add_listener(out.layerSurface, &kLayerSurfaceListener, &out);

    out.eglWindow = wl_egl_window_create(
        out.surface, out.surfaceW * out.lastBufferScale, out.surfaceH * out.lastBufferScale);
    out.eglSurface = eglCreateWindowSurface(
        eglDisplay_, eglConfig_, reinterpret_cast<EGLNativeWindowType>(out.eglWindow), nullptr);

    if (out.eglSurface != EGL_NO_SURFACE && makeCurrent(out.eglSurface)) {
        eglSwapInterval(eglDisplay_, 0);
        if (!glReady_) {
            if (glRenderer_.init() && textRenderer_.init()) {
                iconCache_.init();
                glReady_ = true;
            }
        }
    }

    if (glReady_) {
        out.island.setMonitorName(out.name);
        out.island.init(textRenderer_);
    }

    out.lastFrameNs = EventLoop::monotonicNs();
    out.needsRedraw = true;
    out.animating = true;

    wl_surface_commit(out.surface);
}

void WaylandApp::setBackdropActive(OutputSurface& out, bool active) {
    if (out.backdropActive == active) return;
    out.backdropActive = active;

    if (active) {
        if (!compositor_ || !layerShell_ || !transparentBuf_) return;
        out.backdropSurface = wl_compositor_create_surface(compositor_);
        out.backdropLayerSurface = zwlr_layer_shell_v1_get_layer_surface(
            layerShell_, out.backdropSurface, out.output,
            ZWLR_LAYER_SHELL_V1_LAYER_TOP, "dynamic-notch-backdrop");
        zwlr_layer_surface_v1_set_anchor(
            out.backdropLayerSurface,
            ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(out.backdropLayerSurface, 0, 0);
        zwlr_layer_surface_v1_set_exclusive_zone(out.backdropLayerSurface, -1);
        zwlr_layer_surface_v1_set_keyboard_interactivity(
            out.backdropLayerSurface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        zwlr_layer_surface_v1_add_listener(out.backdropLayerSurface, &kBackdropListener, &out);
        wl_surface_commit(out.backdropSurface);
    } else {
        if (pointerOutput_ == &out && pointerOnBackdrop_) {
            pointerOutput_ = nullptr;
            pointerOnBackdrop_ = false;
        }
        if (out.backdropLayerSurface) {
            zwlr_layer_surface_v1_destroy(out.backdropLayerSurface);
            out.backdropLayerSurface = nullptr;
        }
        if (out.backdropSurface) {
            wl_surface_destroy(out.backdropSurface);
            out.backdropSurface = nullptr;
        }
    }
}

void WaylandApp::destroyOutputSurface(OutputSurface& out) {
    setBackdropActive(out, false);
    if (pointerOutput_ == &out) pointerOutput_ = nullptr;
    if (keyboardOutput_ == &out) keyboardOutput_ = nullptr;

    if (out.frameCallback) {
        wl_callback_destroy(out.frameCallback);
        out.frameCallback = nullptr;
    }
    if (eglDisplay_ != EGL_NO_DISPLAY && out.eglSurface != EGL_NO_SURFACE) {
        if (currentEglSurface_ == out.eglSurface) {
            eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            currentEglSurface_ = EGL_NO_SURFACE;
        }
        eglDestroySurface(eglDisplay_, out.eglSurface);
        out.eglSurface = EGL_NO_SURFACE;
    }
    if (out.eglWindow) {
        wl_egl_window_destroy(out.eglWindow);
        out.eglWindow = nullptr;
    }
    if (out.layerSurface) {
        zwlr_layer_surface_v1_destroy(out.layerSurface);
        out.layerSurface = nullptr;
    }
    if (out.surface) {
        wl_surface_destroy(out.surface);
        out.surface = nullptr;
    }
    if (out.output) {
        wl_output_destroy(out.output);
        out.output = nullptr;
    }
}

bool WaylandApp::initIpcSocket() {
    std::string path = socketPath();
    unlink(path.c_str());

    ipcServerFd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (ipcServerFd_ < 0) return false;

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

    if (bind(ipcServerFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 ||
        listen(ipcServerFd_, 8) < 0) {
        close(ipcServerFd_);
        ipcServerFd_ = -1;
        return false;
    }
    return true;
}

void WaylandApp::cleanup() {
    ServiceHub::instance().shutdown();

    if (ipcServerFd_ >= 0) {
        loop_.removeFd(ipcServerFd_);
        close(ipcServerFd_);
        ipcServerFd_ = -1;
        unlink(socketPath().c_str());
    }

    for (auto& out : outputs_) {
        destroyOutputSurface(*out);
    }
    outputs_.clear();

    if (eglDisplay_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        currentEglSurface_ = EGL_NO_SURFACE;
        if (eglContext_ != EGL_NO_CONTEXT) eglDestroyContext(eglDisplay_, eglContext_);
        eglTerminate(eglDisplay_);
        eglDisplay_ = EGL_NO_DISPLAY;
        eglContext_ = EGL_NO_CONTEXT;
    }

    if (dndReadFd_ >= 0) {
        loop_.removeFd(dndReadFd_);
        close(dndReadFd_);
        dndReadFd_ = -1;
    }
    dndReadBuf_.clear();
    activeDndOffer_ = nullptr;
    dndFinishingOffer_ = nullptr;
    dndOutput_ = nullptr;
    dndDropTarget_ = nullptr;
    for (auto& kv : offers_) {
        if (kv.first) wl_data_offer_destroy(kv.first);
    }
    offers_.clear();

    if (transparentBuf_) { wl_buffer_destroy(transparentBuf_); transparentBuf_ = nullptr; }
    if (cursorSurface_) { wl_surface_destroy(cursorSurface_); cursorSurface_ = nullptr; }
    if (cursorTheme_) { wl_cursor_theme_destroy(cursorTheme_); cursorTheme_ = nullptr; }
    if (dataDevice_) { wl_data_device_destroy(dataDevice_); dataDevice_ = nullptr; }
    if (dataDeviceManager_) { wl_data_device_manager_destroy(dataDeviceManager_); dataDeviceManager_ = nullptr; }
    if (pointer_) { wl_pointer_destroy(pointer_); pointer_ = nullptr; }
    if (keyboard_) { wl_keyboard_destroy(keyboard_); keyboard_ = nullptr; }
    if (seat_) { wl_seat_destroy(seat_); seat_ = nullptr; }
    if (layerShell_) { zwlr_layer_shell_v1_destroy(layerShell_); layerShell_ = nullptr; }
    if (shm_) { wl_shm_destroy(shm_); shm_ = nullptr; }
    if (compositor_) { wl_compositor_destroy(compositor_); compositor_ = nullptr; }
    if (registry_) { wl_registry_destroy(registry_); registry_ = nullptr; }
    if (display_) {
        loop_.removeFd(wl_display_get_fd(display_));
        wl_display_disconnect(display_);
        display_ = nullptr;
    }

    if (xkbState_) { xkb_state_unref(xkbState_); xkbState_ = nullptr; }
    if (xkbKeymap_) { xkb_keymap_unref(xkbKeymap_); xkbKeymap_ = nullptr; }
    if (xkbContext_) { xkb_context_unref(xkbContext_); xkbContext_ = nullptr; }
}

OutputSurface* WaylandApp::findOutputBySurface(wl_surface* surf) {
    for (auto& out : outputs_) {
        if (out->surface == surf) return out.get();
    }
    return nullptr;
}

OutputSurface* WaylandApp::findOutputByBackdrop(wl_surface* surf) {
    for (auto& out : outputs_) {
        if (out->backdropSurface == surf) return out.get();
    }
    return nullptr;
}

OutputSurface* WaylandApp::targetFocusedOutput() {
    if (outputs_.empty()) return nullptr;
    const auto& focused = ServiceHub::instance().hyprland.focusedMonitor();
    if (!focused.empty()) {
        for (auto& out : outputs_) {
            if (out->name == focused) return out.get();
        }
    }
    return outputs_[0].get();
}

void WaylandApp::markAllDirty(bool animate) {
    for (auto& out : outputs_) {
        out->needsRedraw = true;
        if (animate) out->animating = true;
    }
}

void WaylandApp::handleIpcAccept() {
    while (ipcServerFd_ >= 0) {
        int clientFd = accept4(ipcServerFd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (clientFd < 0) break;

        std::string cmd;
        char buf[1024];
        for (int tries = 0; tries < 8; ++tries) {
            ssize_t n = read(clientFd, buf, sizeof(buf));
            if (n > 0) {
                cmd.append(buf, static_cast<size_t>(n));
                if (cmd.find('\n') != std::string::npos || cmd.size() >= 4096) break;
            } else if (n == 0) {
                break;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (!cmd.empty() && cmd.find('\n') != std::string::npos) break;
                struct pollfd pfd { clientFd, POLLIN, 0 };
                int pr = poll(&pfd, 1, 25);
                if (pr <= 0) break;
            } else {
                break;
            }
        }

        while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == ' ')) {
            cmd.pop_back();
        }
        if (!cmd.empty()) {
            std::string reply;
            executeCommand(cmd, reply);
            if (!reply.empty()) {
                size_t off = 0;
                while (off < reply.size()) {
                    ssize_t w = write(clientFd, reply.data() + off, reply.size() - off);
                    if (w <= 0) break;
                    off += static_cast<size_t>(w);
                }
            }
        }
        close(clientFd);
    }
}

void WaylandApp::executeCommand(const std::string& line, std::string& outReply) {
    std::string cmd = line;
    std::string arg;
    auto sp = line.find_first_of(" \x1f");
    if (sp != std::string::npos) {
        cmd = line.substr(0, sp);
        arg = line.substr(sp + 1);
        if (line[sp] == ' ') {
            while (!arg.empty() && arg.front() == ' ') arg.erase(arg.begin());
        }
    }

    auto splitMultiArgs = [](const std::string& s) {
        std::vector<std::string> out;
        if (s.find('\x1f') != std::string::npos) {
            size_t pos = 0;
            for (;;) {
                size_t next = s.find('\x1f', pos);
                if (next == std::string::npos) {
                    out.push_back(s.substr(pos));
                    break;
                }
                out.push_back(s.substr(pos, next - pos));
                pos = next + 1;
            }
        } else {
            size_t pos = 0;
            while (pos < s.size()) {
                while (pos < s.size() && s[pos] == ' ') ++pos;
                if (pos >= s.size()) break;
                size_t end = s.find(' ', pos);
                out.push_back(end == std::string::npos ? s.substr(pos) : s.substr(pos, end - pos));
                pos = (end == std::string::npos) ? s.size() : end + 1;
            }
        }
        return out;
    };

    auto& hub = ServiceHub::instance();
    const auto& T = Theme::instance();
    OutputSurface* target = targetFocusedOutput();
    bool singleTargetDirty = false;

    if (cmd == "toggle" && target) {
        target->island.toggle();
        singleTargetDirty = true;
    } else if (cmd == "open" && !arg.empty() && target) {
        target->island.openPanel(arg);
        singleTargetDirty = true;
    } else if (cmd == "media" && target) {
        target->island.openPanel("media");
        singleTargetDirty = true;
    } else if (cmd == "mixer" && target) {
        target->island.openPanel("mixer");
        singleTargetDirty = true;
    } else if (cmd == "close" || cmd == "collapse") {
        for (auto& out : outputs_) out->island.collapse();
    } else if ((cmd == "back" || cmd == "dashboard") && target) {
        target->island.backToDashboard();
        singleTargetDirty = true;
    } else if ((cmd == "next" || cmd == "nextPanel") && target) {
        target->island.cyclePanel(1);
        singleTargetDirty = true;
    } else if ((cmd == "prev" || cmd == "prevPanel") && target) {
        target->island.cyclePanel(-1);
        singleTargetDirty = true;
    } else if (cmd == "volUp") {
        hub.audio.stepVolume(T.volumeStep);
    } else if (cmd == "volDown") {
        hub.audio.stepVolume(-T.volumeStep);
    } else if (cmd == "set" || cmd == "setTemp") {
        auto s = arg.find(' ');
        if (s == std::string::npos) {
            outReply = "ERR: usage: " + cmd + " <key> <value>";
            return;
        }
        std::string key = arg.substr(0, s);
        std::string val = arg.substr(s + 1);
        while (!val.empty() && val.front() == ' ') val.erase(val.begin());
        std::string msg;
        if (hub.prefs.setRuntimeKey(key, val, cmd == "set", msg)) {
            outReply = msg;
        } else {
            outReply = "ERR: " + msg;
        }
        return;
    } else if (cmd == "get") {
        std::string val;
        if (!arg.empty() && hub.prefs.getRuntimeKey(arg, val)) {
            outReply = val;
        } else {
            outReply = "ERR: unknown setting: " + arg;
        }
        return;
    } else if (cmd == "reloadConfig") {
        hub.prefs.loadPreferences();
        if (hub.prefs.onPreferencesReloaded) hub.prefs.onPreferencesReloaded();
        outReply = "reloaded";
        return;
    } else if (cmd == "dumpConfig") {
        outReply = hub.prefs.dumpRuntimeConfigJson();
        return;
    } else if (cmd == "writeDefaultConfig") {
        if (hub.prefs.writeDefaultNativeConfig()) {
            outReply = "wrote " + hub.prefs.nativeConfigPath();
        } else {
            outReply = "ERR: failed to write " + hub.prefs.nativeConfigPath();
        }
        return;
    } else if (cmd == "resetConfig") {
        hub.prefs.resetNativeConfig();
        outReply = "reset native.json overlay";
        return;
    } else if (cmd == "mute") {
        hub.audio.toggleMute();
    } else if (cmd == "cycleSink") {
        hub.audio.cycleSink();
    } else if (cmd == "toggleMic") {
        hub.audio.toggleMicMute();
    } else if (cmd == "playPause") {
        hub.media.togglePlay();
    } else if (cmd == "nextTrack") {
        hub.media.nextTrack();
    } else if (cmd == "prevTrack") {
        hub.media.prevTrack();
    } else if (cmd == "dnd") {
        hub.notifs.toggleDnd();
    } else if (cmd == "refreshWeather") {
        hub.weather.refresh();
    } else if (cmd == "record") {
        std::string mon = target ? target->name : "screen";
        hub.recorder.toggle(mon);
    } else if (cmd == "toggleNightLight") {
        hub.sysToggles.toggleNightLight();
    } else if (cmd == "toggleKeepAwake") {
        hub.sysToggles.toggleKeepAwake();
    } else if (cmd == "toggleGameMode") {
        hub.sysToggles.toggleGameMode();
    } else if (cmd == "screenshotRegion") {
        hub.sysToggles.screenshotRegion();
    } else if (cmd == "screenshotFull") {
        hub.sysToggles.screenshotFull();
    } else if (cmd == "screenshotTaken") {
        hub.sysToggles.notifyScreenshotTaken(arg.empty() ? "region" : arg);
    } else if (cmd == "cycleCpuProfile") {
        hub.cpuProfile.cycleProfile(1);
    } else if (cmd == "setCpuProfile" && !arg.empty()) {
        hub.cpuProfile.setProfile(arg);
    } else if (cmd == "timerStart") {
        if (!arg.empty()) {
            try { hub.timers.setPreset(std::stoi(arg)); } catch (...) {}
        }
        if (!hub.timers.running() || hub.timers.paused()) hub.timers.toggleStart();
    } else if (cmd == "timerToggle") {
        hub.timers.toggleStart();
    } else if (cmd == "timerStop" || cmd == "timerReset") {
        hub.timers.reset();
    } else if (cmd == "timerPreset" && !arg.empty()) {
        try { hub.timers.setPreset(std::stoi(arg)); } catch (...) {}
    } else if (cmd == "timerAdd" && !arg.empty()) {
        try { hub.timers.addSeconds(std::stoi(arg)); } catch (...) {}
    } else if (cmd == "timerMode" && !arg.empty()) {
        hub.timers.setMode(arg);
    } else if (cmd == "osd" && !arg.empty() && target) {
        target->island.showOsd(arg, 0);
        singleTargetDirty = true;
    } else if (cmd == "liveStart" && !arg.empty()) {
        // liveStart <id> <label> [icon] [progress]
        std::string id = arg, label = "Task", icon = "sync";
        double prog = -1.0;
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos < arg.size()) {
            while (pos < arg.size() && arg[pos] == ' ') ++pos;
            if (pos >= arg.size()) break;
            size_t end = arg.find(' ', pos);
            parts.push_back(end == std::string::npos ? arg.substr(pos) : arg.substr(pos, end - pos));
            pos = (end == std::string::npos) ? arg.size() : end + 1;
        }
        if (parts.size() >= 1) id = parts[0];
        if (parts.size() >= 2) label = parts[1];
        if (parts.size() >= 3) icon = parts[2];
        if (parts.size() >= 4) { try { prog = std::stod(parts[3]); } catch (...) {} }
        hub.live.startTask(id, label, icon, prog);
    } else if (cmd == "liveProgress" && !arg.empty()) {
        std::string id, label;
        double prog = -1.0;
        auto s1 = arg.find(' ');
        if (s1 != std::string::npos) {
            id = arg.substr(0, s1);
            auto rest = arg.substr(s1 + 1);
            auto s2 = rest.find(' ');
            try { prog = std::stod(s2 == std::string::npos ? rest : rest.substr(0, s2)); } catch (...) {}
            if (s2 != std::string::npos) label = rest.substr(s2 + 1);
        }
        hub.live.updateTask(id, prog, label);
    } else if (cmd == "liveDone") {
        std::string id = arg;
        bool ok = true;
        auto s1 = arg.find(' ');
        if (s1 != std::string::npos) {
            id = arg.substr(0, s1);
            std::string okStr = arg.substr(s1 + 1);
            ok = (okStr != "0" && okStr != "false");
        }
        hub.live.finishTask(id, ok);
    } else if (cmd == "liveClear") {
        hub.live.clearTask(arg);
    } else if (cmd == "callIncoming") {
        auto p = splitMultiArgs(arg);
        hub.calls.incoming(
            p.size() > 0 ? p[0] : "",
            p.size() > 1 ? p[1] : "",
            p.size() > 2 ? p[2] : "Discord",
            p.size() > 3 ? p[3] : "",
            p.size() > 4 ? p[4] : "");
    } else if (cmd == "callActive") {
        auto p = splitMultiArgs(arg);
        hub.calls.setActive(
            p.size() > 0 ? p[0] : "",
            p.size() > 1 ? p[1] : "",
            p.size() > 2 ? p[2] : "Discord",
            p.size() > 3 ? p[3] : "",
            p.size() > 4 ? p[4] : "");
    } else if (cmd == "callUpdate") {
        auto p = splitMultiArgs(arg);
        auto parseBool = [](const std::string& v) {
            return v == "1" || v == "true" || v == "True" || v == "yes";
        };
        hub.calls.updateState(
            p.size() > 0 ? p[0] : "",
            p.size() > 1 ? parseBool(p[1]) : false,
            p.size() > 2 ? parseBool(p[2]) : false,
            p.size() > 3 ? p[3] : "",
            p.size() > 4 ? p[4] : "");
    } else if (cmd == "callEnd") {
        auto p = splitMultiArgs(arg);
        hub.calls.end(p.size() > 0 ? p[0] : "");
    } else if (cmd == "callExpand") {
        hub.calls.expandIla();
    } else if (cmd == "callMinimize") {
        hub.calls.minimizeIla();
        for (auto& out : outputs_) out->island.cancelOsd("call");
    } else if (cmd == "layout") {
        hub.hyprland.nextKeyboardLayout();
    } else if (cmd == "notif") {
        hub.notifs.triggerTestNotification();
    } else if (cmd == "lock") {
        proc::spawnDetachedSh("pgrep -x hyprlock >/dev/null 2>&1 || hyprlock >/dev/null 2>&1 || loginctl lock-session >/dev/null 2>&1");
    } else if (cmd == "hide" && target) {
        target->island.toggleNotchHidden();
        singleTargetDirty = true;
    } else if (cmd == "quit" || cmd == "exit") {
        running_ = false;
    } else if (target) {
        target->island.openPanel(cmd);
        singleTargetDirty = true;
    }

    if (singleTargetDirty && target) {
        target->needsRedraw = true;
        target->animating = true;
    } else {
        markAllDirty(true);
    }
}

void WaylandApp::updateSurfaceState(OutputSurface& out) {
    if (!out.surface || !out.layerSurface) return;

    int rx = 0, ry = 0, rw = 0, rh = 0;
    out.island.getInputRegion(out.surfaceW, out.surfaceH, rx, ry, rw, rh);

    bool kb = out.island.wantsExclusiveKeyboard();
    bool isOpen = kb;
    setBackdropActive(out, isOpen && !out.island.isNotchHidden());

    int zone = out.island.isGameOrManualHidden() ? 0 : Theme::instance().compactH();

    bool committed = false;
    if (rx != out.lastInputX || ry != out.lastInputY || rw != out.lastInputW || rh != out.lastInputH) {
        out.lastInputX = rx;
        out.lastInputY = ry;
        out.lastInputW = rw;
        out.lastInputH = rh;

        wl_region* reg = wl_compositor_create_region(compositor_);
        if (rw > 0 && rh > 0) {
            wl_region_add(reg, rx, ry, rw, rh);
        }
        wl_surface_set_input_region(out.surface, reg);
        wl_region_destroy(reg);
        committed = true;
    }

    if (kb != out.lastExclusiveKb) {
        out.lastExclusiveKb = kb;
        zwlr_layer_surface_v1_set_keyboard_interactivity(
            out.layerSurface,
            kb ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE
               : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        committed = true;
    }

    if (zone != out.lastExclusiveZone) {
        out.lastExclusiveZone = zone;
        zwlr_layer_surface_v1_set_exclusive_zone(out.layerSurface, zone);
        committed = true;
    }

    int desiredScale = std::max(1, out.scale);
    if (desiredScale != out.lastBufferScale) {
        out.lastBufferScale = desiredScale;
        wl_surface_set_buffer_scale(out.surface, desiredScale);
        if (out.eglWindow) {
            wl_egl_window_resize(out.eglWindow, out.surfaceW * desiredScale, out.surfaceH * desiredScale, 0, 0);
        }
        committed = true;
    }

    (void)committed;
}

void WaylandApp::requestFrame(OutputSurface& out) {
    if (out.frameCallback || !out.surface) return;
    out.frameCallback = wl_surface_frame(out.surface);
    out.frameCallbackSentNs = EventLoop::monotonicNs();
    wl_callback_add_listener(out.frameCallback, &kFrameListener, &out);
}

void WaylandApp::renderOutput(OutputSurface& out) {
    if (!out.configured || !glReady_ || out.eglSurface == EGL_NO_SURFACE) return;

    if (!makeCurrent(out.eglSurface)) return;

    if (textCacheDirty_) {
        textRenderer_.clearCache();
        textCacheDirty_ = false;
    }

    uint64_t nowNs = EventLoop::monotonicNs();
    double dtMs = static_cast<double>(nowNs - out.lastFrameNs) / 1e6;
    double frameMs = out.refreshIntervalMs();
    if (!out.wasAnimating) {
        // Waking from idle (even after 30-95ms): never jump frame 0 of a new animation.
        dtMs = std::min(std::max(dtMs, 0.0), std::min(frameMs, 5.0));
        if (dtMs <= 0.0) dtMs = std::min(frameMs, 4.0);
    } else if (dtMs <= 0.0) {
        dtMs = std::min(frameMs, 4.0);
    } else if (dtMs > 33.3) {
        dtMs = 33.3; // prevent huge teleport spikes on hiccups
    }
    out.lastFrameNs = nowNs;

    textRenderer_.setRenderScale(out.lastBufferScale);
    bool islandActive = out.island.update(textRenderer_, dtMs);
    out.animating = islandActive;
    out.wasAnimating = islandActive;

    updateSurfaceState(out);

    textRenderer_.beginFrame();
    iconCache_.beginFrame();
    glRenderer_.beginFrame(out.surfaceW, out.surfaceH, out.lastBufferScale);
    out.island.render(glRenderer_, textRenderer_, iconCache_, out.surfaceW, out.surfaceH);
    glRenderer_.endFrame();

    requestFrame(out);

    eglSwapBuffers(eglDisplay_, out.eglSurface);
    out.needsRedraw = false;
}

int WaylandApp::run() {
    running_ = true;

    for (auto& out : outputs_) {
        if (out->configured) renderOutput(*out);
    }

    while (running_) {
        // Prepare Wayland display read before poll()
        while (wl_display_prepare_read(display_) != 0) {
            if (wl_display_dispatch_pending(display_) < 0) {
                running_ = false;
                break;
            }
        }
        if (!running_) break;

        if (wl_display_flush(display_) < 0 && errno != EAGAIN) {
            wl_display_cancel_read(display_);
            break;
        }

        ServiceHub::instance().syncDbusPoll();

        // Compute poll timeout:
        // - 0ms if any animating/dirty configured output has no pending frame callback
        // - up to 80ms remaining safety fallback if animating/dirty with a pending frame callback
        // - -1 (infinite sleep!) when completely idle -> true ~0.0% idle CPU
        int maxTimeoutMs = -1;
        uint64_t nowNs = EventLoop::monotonicNs();
        for (const auto& out : outputs_) {
            if (!out->configured) continue;
            if (out->animating || out->needsRedraw) {
                if (!out->frameCallback) {
                    maxTimeoutMs = 0;
                    break;
                }
                int64_t elapsedMs = static_cast<int64_t>((nowNs - out->frameCallbackSentNs) / 1000000ULL);
                int remMs = (elapsedMs >= 80) ? 0 : static_cast<int>(80 - elapsedMs);
                maxTimeoutMs = (maxTimeoutMs < 0) ? remMs : std::min(maxTimeoutMs, remMs);
            }
        }

        wlReadConsumed_ = false;
        int ret = loop_.pollOnce(maxTimeoutMs);
        if (!wlReadConsumed_) {
            wl_display_cancel_read(display_);
            wl_display_dispatch_pending(display_);
        }
        if (ret < 0) {
            break;
        }
        if (!running_) break;

        uint64_t afterNs = EventLoop::monotonicNs();
        for (auto& out : outputs_) {
            if (!out->configured) continue;
            if (out->animating || out->needsRedraw) {
                if (!out->frameCallback) {
                    renderOutput(*out);
                } else if (afterNs >= out->frameCallbackSentNs &&
                           (afterNs - out->frameCallbackSentNs) >= 80000000ULL) {
                    wl_callback_destroy(out->frameCallback);
                    out->frameCallback = nullptr;
                    renderOutput(*out);
                }
            }
        }
    }

    return 0;
}

void WaylandApp::setCursorShape(uint32_t serial) {
    if (!pointer_ || !cursorTheme_ || !cursorSurface_) return;
    wl_cursor* cursor = wl_cursor_theme_get_cursor(cursorTheme_, "left_ptr");
    if (!cursor || cursor->image_count == 0) return;
    wl_cursor_image* img = cursor->images[0];
    wl_buffer* buf = wl_cursor_image_get_buffer(img);
    if (!buf) return;
    wl_pointer_set_cursor(pointer_, serial, cursorSurface_,
                          static_cast<int32_t>(img->hotspot_x),
                          static_cast<int32_t>(img->hotspot_y));
    wl_surface_attach(cursorSurface_, buf, 0, 0);
    wl_surface_damage(cursorSurface_, 0, 0,
                      static_cast<int32_t>(img->width),
                      static_cast<int32_t>(img->height));
    wl_surface_commit(cursorSurface_);
}

// ── Wayland Callbacks ──

void WaylandApp::onRegistryGlobal(void* data, wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
    auto* app = static_cast<WaylandApp*>(data);
    if (std::strcmp(iface, wl_compositor_interface.name) == 0) {
        app->compositor_ = static_cast<wl_compositor*>(
            wl_registry_bind(reg, name, &wl_compositor_interface, std::min(version, 4u)));
    } else if (std::strcmp(iface, wl_shm_interface.name) == 0) {
        app->shm_ = static_cast<wl_shm*>(
            wl_registry_bind(reg, name, &wl_shm_interface, 1));
    } else if (std::strcmp(iface, wl_seat_interface.name) == 0) {
        app->seat_ = static_cast<wl_seat*>(
            wl_registry_bind(reg, name, &wl_seat_interface, std::min(version, 5u)));
        wl_seat_add_listener(app->seat_, &kSeatListener, app);
        app->ensureDataDevice();
    } else if (std::strcmp(iface, wl_data_device_manager_interface.name) == 0) {
        uint32_t v = std::min(version, 3u);
        app->dataDeviceManager_ = static_cast<wl_data_device_manager*>(
            wl_registry_bind(reg, name, &wl_data_device_manager_interface, v));
        app->dataDeviceManagerVersion_ = v;
        app->ensureDataDevice();
    } else if (std::strcmp(iface, wl_output_interface.name) == 0) {
        auto out = std::make_unique<OutputSurface>();
        out->app = app;
        out->registryName = name;
        out->output = static_cast<wl_output*>(
            wl_registry_bind(reg, name, &wl_output_interface, std::min(version, 4u)));
        wl_output_add_listener(out->output, &kOutputListener, out.get());
        OutputSurface* ptr = out.get();
        app->outputs_.push_back(std::move(out));
        if (app->eglReady_) {
            app->setupOutputSurface(*ptr);
        }
    } else if (std::strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
        app->layerShell_ = static_cast<zwlr_layer_shell_v1*>(
            wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, std::min(version, 4u)));
    }
}

void WaylandApp::onRegistryRemove(void* data, wl_registry* /*reg*/, uint32_t name) {
    auto* app = static_cast<WaylandApp*>(data);
    for (auto it = app->outputs_.begin(); it != app->outputs_.end(); ++it) {
        if ((*it)->registryName == name) {
            app->destroyOutputSurface(**it);
            app->outputs_.erase(it);
            break;
        }
    }
}

void WaylandApp::onOutputGeometry(void*, wl_output*, int32_t, int32_t, int32_t, int32_t,
                                  int32_t, const char*, const char*, int32_t) {}

void WaylandApp::onOutputMode(void* data, wl_output* /*out*/, uint32_t flags, int32_t w, int32_t h, int32_t refresh) {
    auto* os = static_cast<OutputSurface*>(data);
    if ((flags & WL_OUTPUT_MODE_CURRENT) && w > 0 && h > 0) {
        os->outputW = w;
        os->outputH = h;
        if (refresh > 0) os->refreshMHz = refresh;
    }
}

void WaylandApp::onOutputDone(void* data, wl_output* /*out*/) {
    auto* os = static_cast<OutputSurface*>(data);
    os->needsRedraw = true;
}

void WaylandApp::onOutputScale(void* data, wl_output* /*out*/, int32_t factor) {
    auto* os = static_cast<OutputSurface*>(data);
    os->scale = std::max(1, factor);
    os->needsRedraw = true;
}

void WaylandApp::onOutputName(void* data, wl_output* /*out*/, const char* name) {
    auto* os = static_cast<OutputSurface*>(data);
    if (name) {
        os->name = name;
        os->island.setMonitorName(os->name);
    }
}

void WaylandApp::onOutputDescription(void*, wl_output*, const char*) {}

void WaylandApp::onLayerConfigure(void* data, zwlr_layer_surface_v1* surface, uint32_t serial, uint32_t w, uint32_t h) {
    auto* os = static_cast<OutputSurface*>(data);
    zwlr_layer_surface_v1_ack_configure(surface, serial);
    if (w > 0) os->surfaceW = static_cast<int>(w);
    if (h > 0) os->surfaceH = static_cast<int>(h);
    int sc = std::max(1, os->scale);
    os->lastBufferScale = sc;
    if (os->surface) wl_surface_set_buffer_scale(os->surface, sc);
    if (os->eglWindow) {
        wl_egl_window_resize(os->eglWindow, os->surfaceW * sc, os->surfaceH * sc, 0, 0);
    }
    os->configured = true;
    os->needsRedraw = true;
    os->animating = true;
}

void WaylandApp::onLayerClosed(void* data, zwlr_layer_surface_v1* /*surface*/) {
    auto* os = static_cast<OutputSurface*>(data);
    if (os && os->app && os->app->outputs_.size() <= 1) {
        os->app->running_ = false;
    }
}

void WaylandApp::onBackdropConfigure(void* data, zwlr_layer_surface_v1* surface, uint32_t serial, uint32_t /*w*/, uint32_t /*h*/) {
    auto* os = static_cast<OutputSurface*>(data);
    zwlr_layer_surface_v1_ack_configure(surface, serial);
    if (os->backdropSurface && os->app && os->app->transparentBuf_) {
        wl_surface_attach(os->backdropSurface, os->app->transparentBuf_, 0, 0);
        wl_surface_commit(os->backdropSurface);
    }
}

void WaylandApp::onBackdropClosed(void* data, zwlr_layer_surface_v1* /*surface*/) {
    auto* os = static_cast<OutputSurface*>(data);
    if (os && os->app) os->app->setBackdropActive(*os, false);
}

void WaylandApp::onFrameDone(void* data, wl_callback* cb, uint32_t /*time*/) {
    auto* os = static_cast<OutputSurface*>(data);
    if (os->frameCallback == cb) {
        wl_callback_destroy(cb);
        os->frameCallback = nullptr;
    }
}

void WaylandApp::onSeatCapabilities(void* data, wl_seat* seat, uint32_t caps) {
    auto* app = static_cast<WaylandApp*>(data);
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !app->pointer_) {
        app->pointer_ = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(app->pointer_, &kPointerListener, app);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && app->pointer_) {
        wl_pointer_destroy(app->pointer_);
        app->pointer_ = nullptr;
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !app->keyboard_) {
        app->keyboard_ = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(app->keyboard_, &kKeyboardListener, app);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && app->keyboard_) {
        wl_keyboard_destroy(app->keyboard_);
        app->keyboard_ = nullptr;
    }
}

void WaylandApp::onSeatName(void*, wl_seat*, const char*) {}

void WaylandApp::onPointerEnter(void* data, wl_pointer* /*ptr*/, uint32_t serial, wl_surface* surface, wl_fixed_t sx, wl_fixed_t sy) {
    auto* app = static_cast<WaylandApp*>(data);
    app->setCursorShape(serial);
    app->pointerX_ = static_cast<float>(wl_fixed_to_double(sx));
    app->pointerY_ = static_cast<float>(wl_fixed_to_double(sy));

    if (auto* os = app->findOutputByBackdrop(surface)) {
        app->pointerOutput_ = os;
        app->pointerOnBackdrop_ = true;
        return;
    }
    app->pointerOnBackdrop_ = false;
    app->pointerOutput_ = app->findOutputBySurface(surface);
    if (app->pointerOutput_) {
        app->pointerOutput_->island.onPointerMove(app->pointerX_, app->pointerY_);
        app->pointerOutput_->needsRedraw = true;
        app->pointerOutput_->animating = true;
    }
}

void WaylandApp::onPointerLeave(void* data, wl_pointer* /*ptr*/, uint32_t /*serial*/, wl_surface* /*surface*/) {
    auto* app = static_cast<WaylandApp*>(data);
    if (app->pointerOutput_ && !app->pointerOnBackdrop_) {
        app->pointerOutput_->island.onPointerLeave();
        app->pointerOutput_->needsRedraw = true;
        app->pointerOutput_->animating = true;
    }
    app->pointerOutput_ = nullptr;
    app->pointerOnBackdrop_ = false;
}

void WaylandApp::onPointerMotion(void* data, wl_pointer* /*ptr*/, uint32_t /*time*/, wl_fixed_t sx, wl_fixed_t sy) {
    auto* app = static_cast<WaylandApp*>(data);
    app->pointerX_ = static_cast<float>(wl_fixed_to_double(sx));
    app->pointerY_ = static_cast<float>(wl_fixed_to_double(sy));
    if (app->pointerOutput_ && !app->pointerOnBackdrop_) {
        app->pointerOutput_->island.onPointerMove(app->pointerX_, app->pointerY_);
        app->pointerOutput_->needsRedraw = true;
        app->pointerOutput_->animating = true;
    }
}

void WaylandApp::onPointerButton(void* data, wl_pointer* /*ptr*/, uint32_t /*serial*/, uint32_t /*time*/, uint32_t button, uint32_t state) {
    auto* app = static_cast<WaylandApp*>(data);
    bool pressed = (state == WL_POINTER_BUTTON_STATE_PRESSED);
    if (app->pointerOutput_ && app->pointerOnBackdrop_) {
        if (pressed) {
            app->pointerOutput_->island.collapse();
            app->pointerOutput_->needsRedraw = true;
            app->pointerOutput_->animating = true;
        }
        return;
    }
    if (app->pointerOutput_) {
        app->pointerOutput_->island.onPointerButton(app->pointerX_, app->pointerY_, static_cast<int>(button), pressed);
        app->pointerOutput_->needsRedraw = true;
        app->pointerOutput_->animating = true;
    }
}

void WaylandApp::onPointerAxis(void* data, wl_pointer* /*ptr*/, uint32_t /*time*/, uint32_t axis, wl_fixed_t value) {
    auto* app = static_cast<WaylandApp*>(data);
    if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL) return;
    if (app->pointerOutput_ && !app->pointerOnBackdrop_) {
        float delta = -static_cast<float>(wl_fixed_to_double(value));
        app->pointerOutput_->island.onPointerAxis(app->pointerX_, app->pointerY_, delta);
        app->pointerOutput_->needsRedraw = true;
        app->pointerOutput_->animating = true;
    }
}

void WaylandApp::onPointerFrame(void*, wl_pointer*) {}
void WaylandApp::onPointerAxisSource(void*, wl_pointer*, uint32_t) {}
void WaylandApp::onPointerAxisStop(void*, wl_pointer*, uint32_t, uint32_t) {}
void WaylandApp::onPointerAxisDiscrete(void*, wl_pointer*, uint32_t, int32_t) {}

void WaylandApp::onKeyboardKeymap(void* data, wl_keyboard* /*kb*/, uint32_t format, int32_t fd, uint32_t size) {
    auto* app = static_cast<WaylandApp*>(data);
    app->stopKeyRepeat();
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
        close(fd);
        return;
    }
    char* mapStr = static_cast<char*>(mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0));
    if (mapStr == MAP_FAILED) {
        close(fd);
        return;
    }
    if (app->xkbKeymap_) xkb_keymap_unref(app->xkbKeymap_);
    if (app->xkbState_) xkb_state_unref(app->xkbState_);
    app->xkbKeymap_ = xkb_keymap_new_from_string(
        app->xkbContext_, mapStr, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(mapStr, size);
    close(fd);
    if (app->xkbKeymap_) {
        app->xkbState_ = xkb_state_new(app->xkbKeymap_);
    }
}

void WaylandApp::onKeyboardEnter(void* data, wl_keyboard* /*kb*/, uint32_t /*serial*/, wl_surface* surface, wl_array* /*keys*/) {
    auto* app = static_cast<WaylandApp*>(data);
    app->keyboardOutput_ = app->findOutputBySurface(surface);
}

void WaylandApp::onKeyboardLeave(void* data, wl_keyboard* /*kb*/, uint32_t /*serial*/, wl_surface* surface) {
    auto* app = static_cast<WaylandApp*>(data);
    app->stopKeyRepeat();
    if (auto* os = app->findOutputBySurface(surface)) {
        if (os->island.wantsExclusiveKeyboard()) {
            os->island.collapse();
            os->needsRedraw = true;
            os->animating = true;
        }
    }
    app->keyboardOutput_ = nullptr;
}

void WaylandApp::dispatchKeyboardKey(uint32_t key) {
    if (!xkbState_) return;
    OutputSurface* target = keyboardOutput_ ? keyboardOutput_ : targetFocusedOutput();
    if (!target) return;

    uint32_t keycode = key + 8;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(xkbState_, keycode);
    char utf8Buf[16] = {};
    int len = xkb_state_key_get_utf8(xkbState_, keycode, utf8Buf, sizeof(utf8Buf));
    std::string utf8 = (len > 0) ? std::string(utf8Buf, static_cast<size_t>(len)) : std::string();

    target->island.onKeyPress(static_cast<uint32_t>(sym), modifiers_, utf8);
    target->needsRedraw = true;
    target->animating = true;
}

void WaylandApp::stopKeyRepeat() {
    if (kbRepeatTimerId_ != 0) {
        loop_.cancelTimer(kbRepeatTimerId_);
        kbRepeatTimerId_ = 0;
    }
    kbRepeatActive_ = false;
    kbRepeatKey_ = 0;
}

void WaylandApp::scheduleKeyRepeat(uint32_t key, bool initial) {
    if (kbRepeatTimerId_ != 0) {
        loop_.cancelTimer(kbRepeatTimerId_);
        kbRepeatTimerId_ = 0;
    }
    if (kbRepeatRate_ <= 0 || !xkbKeymap_ || !xkb_keymap_key_repeats(xkbKeymap_, key + 8)) {
        kbRepeatActive_ = false;
        return;
    }
    kbRepeatKey_ = key;
    kbRepeatActive_ = true;
    int delayMs = initial ? std::max(50, kbRepeatDelay_) : std::max(1, 1000 / kbRepeatRate_);
    kbRepeatTimerId_ = loop_.addTimer(delayMs, false, [this, key]() {
        kbRepeatTimerId_ = 0;
        if (!kbRepeatActive_ || kbRepeatKey_ != key) return;
        dispatchKeyboardKey(key);
        // Stop if dispatch closed the panel / dropped focus
        OutputSurface* target = keyboardOutput_ ? keyboardOutput_ : targetFocusedOutput();
        if (!target || !target->island.wantsExclusiveKeyboard()) {
            stopKeyRepeat();
            return;
        }
        scheduleKeyRepeat(key, false);
    });
}

void WaylandApp::onKeyboardKey(void* data, wl_keyboard* /*kb*/, uint32_t /*serial*/, uint32_t /*time*/, uint32_t key, uint32_t state) {
    auto* app = static_cast<WaylandApp*>(data);
    if (state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        if (app->kbRepeatActive_ && app->kbRepeatKey_ == key) {
            app->stopKeyRepeat();
        }
        return;
    }
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED || !app->xkbState_) return;

    app->dispatchKeyboardKey(key);
    app->scheduleKeyRepeat(key, true);
}

void WaylandApp::onKeyboardModifiers(void* data, wl_keyboard* /*kb*/, uint32_t /*serial*/, uint32_t modsDepressed,
                                     uint32_t modsLatched, uint32_t modsLocked, uint32_t group) {
    auto* app = static_cast<WaylandApp*>(data);
    if (app->xkbState_) {
        xkb_state_update_mask(app->xkbState_, modsDepressed, modsLatched, modsLocked, 0, 0, group);
    }
    app->modifiers_ = modsDepressed;
}

void WaylandApp::onKeyboardRepeatInfo(void* data, wl_keyboard* /*kb*/, int32_t rate, int32_t delay) {
    auto* app = static_cast<WaylandApp*>(data);
    app->kbRepeatRate_ = std::max(0, rate);
    app->kbRepeatDelay_ = std::max(0, delay);
    if (app->kbRepeatRate_ == 0) {
        app->stopKeyRepeat();
    }
}

// ── Wayland Drag & Drop (wl_data_device_manager) ──

void WaylandApp::ensureDataDevice() {
    if (!dataDeviceManager_ || !seat_ || dataDevice_) return;
    dataDevice_ = wl_data_device_manager_get_data_device(dataDeviceManager_, seat_);
    if (dataDevice_) {
        wl_data_device_add_listener(dataDevice_, &kDataDeviceListener, this);
    }
}

void WaylandApp::destroyOffer(wl_data_offer* offer) {
    if (!offer) return;
    offers_.erase(offer);
    wl_data_offer_destroy(offer);
}

void WaylandApp::onDataOfferMime(void* data, wl_data_offer* /*offer*/, const char* mimeType) {
    auto* st = static_cast<DataOfferState*>(data);
    if (!st || !mimeType) return;
    if (std::strcmp(mimeType, "text/uri-list") == 0) {
        st->hasUriList = true;
    }
}

void WaylandApp::onDataOfferSourceActions(void*, wl_data_offer*, uint32_t) {}
void WaylandApp::onDataOfferAction(void*, wl_data_offer*, uint32_t) {}

void WaylandApp::onDataDeviceOffer(void* data, wl_data_device* /*dev*/, wl_data_offer* offer) {
    auto* app = static_cast<WaylandApp*>(data);
    if (!app || !offer) return;
    auto st = std::make_unique<DataOfferState>();
    st->app = app;
    st->offer = offer;
    DataOfferState* ptr = st.get();
    app->offers_[offer] = std::move(st);
    wl_data_offer_add_listener(offer, &kDataOfferListener, ptr);
}

void WaylandApp::onDataDeviceEnter(void* data, wl_data_device* /*dev*/, uint32_t serial,
                                   wl_surface* surface, wl_fixed_t /*x*/, wl_fixed_t /*y*/,
                                   wl_data_offer* offer) {
    auto* app = static_cast<WaylandApp*>(data);
    if (!app) return;

    if (app->activeDndOffer_ && app->activeDndOffer_ != offer && app->activeDndOffer_ != app->dndFinishingOffer_) {
        app->destroyOffer(app->activeDndOffer_);
    }
    app->activeDndOffer_ = offer;
    app->activeDndSerial_ = serial;
    app->dndOutput_ = nullptr;

    OutputSurface* out = app->findOutputBySurface(surface);
    bool hasUri = false;
    if (offer) {
        auto it = app->offers_.find(offer);
        if (it != app->offers_.end()) hasUri = it->second->hasUriList;
    }

    if (out && offer && hasUri) {
        app->dndOutput_ = out;
        wl_data_offer_accept(offer, serial, "text/uri-list");
        if (app->dataDeviceManagerVersion_ >= 3) {
            wl_data_offer_set_actions(offer,
                                      WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                                      WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
        }
        out->island.onDragEnter();
        out->needsRedraw = true;
        out->animating = true;
    } else if (offer) {
        wl_data_offer_accept(offer, serial, nullptr);
    }
}

void WaylandApp::onDataDeviceMotion(void* data, wl_data_device* /*dev*/, uint32_t /*time*/,
                                    wl_fixed_t /*x*/, wl_fixed_t /*y*/) {
    auto* app = static_cast<WaylandApp*>(data);
    if (!app || !app->dndOutput_ || !app->activeDndOffer_) return;
    wl_data_offer_accept(app->activeDndOffer_, app->activeDndSerial_, "text/uri-list");
    app->dndOutput_->island.onDragMotion();
    app->dndOutput_->needsRedraw = true;
    app->dndOutput_->animating = true;
}

void WaylandApp::onDataDeviceLeave(void* data, wl_data_device* /*dev*/) {
    auto* app = static_cast<WaylandApp*>(data);
    if (!app) return;
    if (app->dndOutput_) {
        app->dndOutput_->island.onDragLeave();
        app->dndOutput_->needsRedraw = true;
        app->dndOutput_->animating = true;
        app->dndOutput_ = nullptr;
    }
    if (app->activeDndOffer_ && app->activeDndOffer_ != app->dndFinishingOffer_) {
        app->destroyOffer(app->activeDndOffer_);
    }
    app->activeDndOffer_ = nullptr;
}

void WaylandApp::onDataDeviceDrop(void* data, wl_data_device* /*dev*/) {
    auto* app = static_cast<WaylandApp*>(data);
    if (!app || !app->dndOutput_ || !app->activeDndOffer_) return;

    // Abort any stale in-progress read
    if (app->dndReadFd_ >= 0) {
        app->finishDndRead();
    }

    int pfd[2] = {-1, -1};
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) < 0) {
        app->dndOutput_->island.onDragDrop(false);
        app->dndOutput_->needsRedraw = true;
        app->dndOutput_->animating = true;
        return;
    }

    wl_data_offer_receive(app->activeDndOffer_, "text/uri-list", pfd[1]);
    close(pfd[1]);
    wl_display_flush(app->display_);

    app->dndFinishingOffer_ = app->activeDndOffer_;
    app->dndDropTarget_ = app->dndOutput_;
    app->activeDndOffer_ = nullptr;
    app->dndOutput_ = nullptr;
    app->dndReadBuf_.clear();
    app->dndReadFd_ = pfd[0];

    app->loop_.addFd(app->dndReadFd_, POLLIN | POLLHUP, [app](short revents) {
        app->handleDndRead(revents);
    });
}

void WaylandApp::handleDndRead(short revents) {
    if (dndReadFd_ < 0) return;
    char buf[4096];
    bool eof = false;
    for (;;) {
        ssize_t n = read(dndReadFd_, buf, sizeof(buf));
        if (n > 0) {
            if (dndReadBuf_.size() < 65536) {
                dndReadBuf_.append(buf, static_cast<size_t>(n));
            }
        } else if (n == 0) {
            eof = true;
            break;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            eof = true;
            break;
        }
    }
    if (eof || (revents & (POLLHUP | POLLERR))) {
        finishDndRead();
    }
}

void WaylandApp::finishDndRead() {
    if (dndReadFd_ >= 0) {
        loop_.removeFd(dndReadFd_);
        close(dndReadFd_);
        dndReadFd_ = -1;
    }

    if (dndFinishingOffer_) {
        if (dataDeviceManagerVersion_ >= 3) {
            wl_data_offer_finish(dndFinishingOffer_);
        }
        destroyOffer(dndFinishingOffer_);
        dndFinishingOffer_ = nullptr;
    }

    auto paths = AppsService::parseUriList(dndReadBuf_);
    dndReadBuf_.clear();

    bool anyInstallable = false;
    for (const auto& p : paths) {
        if (AppsService::isInstallableFile(p)) {
            anyInstallable = true;
            break;
        }
    }

    if (!paths.empty()) {
        ServiceHub::instance().apps.installDroppedFiles(paths);
    }

    if (dndDropTarget_) {
        dndDropTarget_->island.onDragDrop(anyInstallable);
        dndDropTarget_->needsRedraw = true;
        dndDropTarget_->animating = true;
        dndDropTarget_ = nullptr;
    }
    markAllDirty(true);
}

void WaylandApp::onDataDeviceSelection(void* data, wl_data_device* /*dev*/, wl_data_offer* offer) {
    auto* app = static_cast<WaylandApp*>(data);
    if (!app || !offer) return;
    // We don't read clipboard selection here (cliphist/wl-paste handles clipboard); destroy offer to prevent leaks.
    if (offer != app->activeDndOffer_ && offer != app->dndFinishingOffer_) {
        app->destroyOffer(offer);
    }
}

} // namespace dn
