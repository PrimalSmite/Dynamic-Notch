cmake_minimum_required(VERSION 3.20)
project(dynamic-notch-native VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND REQUIRED wayland-client wayland-egl wayland-cursor)
pkg_check_modules(EGL REQUIRED egl glesv2)
pkg_check_modules(PANGOCAIRO REQUIRED pangocairo cairo fontconfig freetype2)
pkg_check_modules(XKB REQUIRED xkbcommon)
pkg_check_modules(PULSE REQUIRED libpulse)
pkg_check_modules(SDBUS REQUIRED sdbus-c++)
pkg_check_modules(JSON REQUIRED nlohmann_json)
pkg_check_modules(IMG REQUIRED gdk-pixbuf-2.0 librsvg-2.0)
pkg_check_modules(CURL REQUIRED libcurl)

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(PROTO_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/protocols")
file(MAKE_DIRECTORY "${PROTO_GEN_DIR}")

set(XDG_SHELL_XML "/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml")
set(LAYER_SHELL_XML "${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml")

add_custom_command(
    OUTPUT "${PROTO_GEN_DIR}/xdg-shell-client-protocol.h"
           "${PROTO_GEN_DIR}/xdg-shell-protocol.c"
    COMMAND ${WAYLAND_SCANNER} client-header "${XDG_SHELL_XML}" "${PROTO_GEN_DIR}/xdg-shell-client-protocol.h"
    COMMAND ${WAYLAND_SCANNER} private-code "${XDG_SHELL_XML}" "${PROTO_GEN_DIR}/xdg-shell-protocol.c"
    DEPENDS "${XDG_SHELL_XML}"
)

add_custom_command(
    OUTPUT "${PROTO_GEN_DIR}/wlr-layer-shell-unstable-v1-client-protocol.h"
           "${PROTO_GEN_DIR}/wlr-layer-shell-unstable-v1-protocol.c"
    COMMAND ${WAYLAND_SCANNER} client-header "${LAYER_SHELL_XML}" "${PROTO_GEN_DIR}/wlr-layer-shell-unstable-v1-client-protocol.h"
    COMMAND ${WAYLAND_SCANNER} private-code "${LAYER_SHELL_XML}" "${PROTO_GEN_DIR}/wlr-layer-shell-unstable-v1-protocol.c"
    DEPENDS "${LAYER_SHELL_XML}"
)

add_executable(dynamic-notch
    src/main.cpp
    src/core/EventLoop.cpp
    src/core/ProcessUtil.cpp
    src/render/GlRenderer.cpp
    src/render/TextRenderer.cpp
    src/render/IconCache.cpp
    src/services/PrefsService.cpp
    src/services/Calculator.cpp
    src/services/AppsService.cpp
    src/services/HyprlandService.cpp
    src/services/AudioService.cpp
    src/services/MediaService.cpp
    src/services/NotifService.cpp
    src/services/WeatherService.cpp
    src/services/LiveActivityService.cpp
    src/services/SysInfoService.cpp
    src/services/SysTogglesService.cpp
    src/services/CpuProfileService.cpp
    src/services/ClipboardService.cpp
    src/services/CallsService.cpp
    src/services/DevicesService.cpp
    src/services/FileSearchService.cpp
    src/services/TimersService.cpp
    src/services/TrayService.cpp
    src/services/RecorderService.cpp
    src/services/SpectrumService.cpp
    src/services/WallpapersService.cpp
    src/services/ServiceHub.cpp
    src/ui/Components.cpp
    src/ui/Panels.cpp
    src/ui/PanelsP0.cpp
    src/ui/PanelsP1.cpp
    src/ui/IslandWindow.cpp
    src/ui/IslandLiveWings.cpp
    src/ui/IslandOsdView.cpp
    src/wayland/WaylandApp.cpp
    "${PROTO_GEN_DIR}/xdg-shell-protocol.c"
    "${PROTO_GEN_DIR}/wlr-layer-shell-unstable-v1-protocol.c"
)

target_include_directories(dynamic-notch PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${PROTO_GEN_DIR}"
    ${WAYLAND_INCLUDE_DIRS}
    ${EGL_INCLUDE_DIRS}
    ${PANGOCAIRO_INCLUDE_DIRS}
    ${XKB_INCLUDE_DIRS}
    ${PULSE_INCLUDE_DIRS}
    ${SDBUS_INCLUDE_DIRS}
    ${JSON_INCLUDE_DIRS}
    ${IMG_INCLUDE_DIRS}
    ${CURL_INCLUDE_DIRS}
)

target_link_libraries(dynamic-notch PRIVATE
    ${WAYLAND_LIBRARIES}
    ${EGL_LIBRARIES}
    ${PANGOCAIRO_LIBRARIES}
    ${XKB_LIBRARIES}
    ${PULSE_LIBRARIES}
    ${SDBUS_LIBRARIES}
    ${IMG_LIBRARIES}
    ${CURL_LIBRARIES}
    m
    pthread
)

target_compile_options(dynamic-notch PRIVATE
    -Wall -Wextra -Wno-unused-parameter -O2
)

option(DN_AUTO_INSTALL_LOCAL_BIN "Automatically copy built dynamic-notch binary to ~/.local/bin" ON)

install(TARGETS dynamic-notch
    RUNTIME DESTINATION "$ENV{HOME}/.local/bin"
)

if(DN_AUTO_INSTALL_LOCAL_BIN AND DEFINED ENV{HOME})
    add_custom_command(TARGET dynamic-notch POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.local/bin"
        COMMAND install -m 755 "$<TARGET_FILE:dynamic-notch>" "$ENV{HOME}/.local/bin/dynamic-notch"
        COMMENT "Installing dynamic-notch to $ENV{HOME}/.local/bin/dynamic-notch"
    )
endif()
