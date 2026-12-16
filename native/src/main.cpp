#include "services/AppsService.hpp"
#include "services/Calculator.hpp"
#include "wayland/WaylandApp.hpp"

#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>

static dn::WaylandApp* gApp = nullptr;

static void onSignal(int /*sig*/) {
    if (gApp) {
        gApp->stop();
    }
}

static void printUsage(const char* prog) {
    std::printf(
        "Dynamic Notch Native (C++20 / Wayland Layer-Shell / OpenGL ES 3.0)\n"
        "\n"
        "Usage:\n"
        "  %s [options]              Run the Dynamic Notch overlay daemon\n"
        "  %s ipc <command> [arg]    Send an IPC command to the running instance\n"
        "\n"
        "Options:\n"
        "  --expanded                Start in expanded dashboard mode\n"
        "  --panel <name>            Start with a specific panel open (launcher, notifications, mixer, media)\n"
        "  --osd <kind>              Trigger an OSD on startup (volume | layout | notif)\n"
        "  --self-test               Run built-in unit self-tests (Calculator & .desktop parser)\n"
        "  -h, --help                Show this help message\n"
        "\n"
        "IPC Commands:\n"
        "  toggle                    Toggle compact <-> dashboard\n"
        "  open <panel>              Open panel (launcher, notifications, mixer, media)\n"
        "  back / close              Return to dashboard / collapse to compact notch\n"
        "  next / prev               Cycle through panels\n"
        "  volUp / volDown / mute    Control PipeWire/PulseAudio volume\n"
        "  cycleSink / toggleMic     Cycle output sink / mute microphone\n"
        "  playPause / nextTrack / prevTrack  Control MPRIS media player\n"
        "  dnd / layout / notif      Toggle DND / switch layout / test notification\n"
        "  record / timerStart [s]   Toggle screen recorder / start countdown timer\n"
        "  set <key> <val>           Set & persist any runtime config setting live (native.json)\n"
        "  setTemp <key> <val>       Set a runtime config setting in memory only\n"
        "  get <key> / dumpConfig    Inspect one or all live runtime config values\n"
        "  reloadConfig / resetConfig  Reload or reset native.json overlay\n"
        "  writeDefaultConfig        Write full editable native.json template\n"
        "  hide / quit               Toggle visibility / stop daemon\n",
        prog, prog);
}

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "ipc") == 0) {
        if (argc < 3) {
            std::fprintf(stderr, "Usage: %s ipc <command> [arg]\n", argv[0]);
            return 1;
        }
        std::string cmd = argv[2];
        bool useUnitSep = (cmd == "callIncoming" || cmd == "callActive" ||
                           cmd == "callUpdate" || cmd == "callEnd");
        for (int i = 3; i < argc; ++i) {
            cmd += useUnitSep ? "\x1f" : " ";
            cmd += argv[i];
        }
        return dn::WaylandApp::sendIpcCommand(cmd);
    }

    dn::AppOptions opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "--self-test") {
            opts.selfTest = true;
        } else if (arg == "--expanded") {
            opts.startExpanded = true;
        } else if (arg == "--panel" && i + 1 < argc) {
            opts.initialPanel = argv[++i];
        } else if (arg == "--osd" && i + 1 < argc) {
            opts.initialOsd = argv[++i];
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", arg.c_str());
            printUsage(argv[0]);
            return 1;
        }
    }

    if (opts.selfTest) {
        bool ok = dn::Calculator::runSelfTest() && dn::AppsService::runSelfTest();
        if (ok) {
            std::printf("ALL_NATIVE_SELF_TESTS_PASSED\n");
            return 0;
        }
        return 1;
    }

    dn::WaylandApp app;
    gApp = &app;

    struct sigaction sa {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    if (!app.init(opts)) {
        return 1;
    }

    int code = app.run();
    gApp = nullptr;
    return code;
}
