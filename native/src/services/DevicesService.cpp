#include "DevicesService.hpp"
#include "../core/ProcessUtil.hpp"

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sys/wait.h>
#include <unistd.h>

namespace dn {

namespace fs = std::filesystem;

static std::string readFirstLine(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) return {};
    std::string line;
    std::getline(f, line);
    return line;
}

DevicesService::~DevicesService() {
    shutdown();
}

std::string DevicesService::decodeUdevEnc(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 3 < raw.size() && raw[i + 1] == 'x') {
            char hex[3] = {raw[i + 2], raw[i + 3], '\0'};
            char* end = nullptr;
            long v = std::strtol(hex, &end, 16);
            if (end == hex + 2) {
                out.push_back(static_cast<char>(v));
                i += 3;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string DevicesService::cleanText(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    bool prevSp = true;
    for (unsigned char c : raw) {
        if (c < 0x20 || c == 0x7f || c == '_') {
            if (!prevSp) {
                out.push_back(' ');
                prevSp = true;
            }
        } else if (std::isspace(c)) {
            if (!prevSp) {
                out.push_back(' ');
                prevSp = true;
            }
        } else {
            out.push_back(static_cast<char>(c));
            prevSp = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string DevicesService::formatGamepadName(const std::string& raw) {
    std::string clean = cleanText(raw);
    if (clean.empty()) return "Gamepad";
    std::string s = clean;
    auto stripPrefixCI = [](std::string& str, const char* pre) {
        size_t n = std::strlen(pre);
        if (str.size() < n) return;
        for (size_t i = 0; i < n; ++i) {
            if (std::tolower(static_cast<unsigned char>(str[i])) != std::tolower(static_cast<unsigned char>(pre[i]))) return;
        }
        str.erase(0, n);
    };
    auto stripSuffixCI = [](std::string& str, const char* suf) {
        size_t n = std::strlen(suf);
        if (str.size() < n) return;
        size_t off = str.size() - n;
        for (size_t i = 0; i < n; ++i) {
            if (std::tolower(static_cast<unsigned char>(str[off + i])) != std::tolower(static_cast<unsigned char>(suf[i]))) return;
        }
        str.erase(off);
    };

    stripPrefixCI(s, "Sony Interactive Entertainment ");
    stripSuffixCI(s, " Wireless Controller");
    stripSuffixCI(s, " Wired Controller");
    stripSuffixCI(s, " USB Controller");
    stripSuffixCI(s, " Wireless Gamepad");
    stripSuffixCI(s, " USB Gamepad");
    stripSuffixCI(s, " Controller");
    stripSuffixCI(s, " Gamepad");
    s = cleanText(s);
    return s.empty() ? clean : s;
}

std::string DevicesService::parentBlockDev(const std::string& dev) {
    // "/dev/sdb1" -> "/dev/sdb", "/dev/nvme0n1p1" -> "/dev/nvme0n1"
    std::string s = dev;
    size_t i = s.size();
    while (i > 0 && std::isdigit(static_cast<unsigned char>(s[i - 1]))) --i;
    if (i < s.size() && i > 1 && s[i - 1] == 'p' && std::isdigit(static_cast<unsigned char>(s[i - 2]))) {
        return s.substr(0, i - 1);
    }
    return s.substr(0, i);
}

void DevicesService::initialScan() {
    std::error_code ec;
    // 1. Existing gamepads (/sys/class/input/js*)
    if (fs::is_directory("/sys/class/input", ec)) {
        for (const auto& entry : fs::directory_iterator("/sys/class/input", ec)) {
            std::string bn = entry.path().filename().string();
            if (bn.rfind("js", 0) != 0) continue;
            std::string dev = "/dev/input/" + bn;
            std::string name = readFirstLine(entry.path().string() + "/device/name");
            commitDevice(dev, "gamepad", formatGamepadName(name), "sports_esports", false);
        }
    }
    // 2. Existing USB block disks (/sys/block/*)
    if (fs::is_directory("/sys/block", ec)) {
        for (const auto& entry : fs::directory_iterator("/sys/block", ec)) {
            std::string bn = entry.path().filename().string();
            if (bn.rfind("sr", 0) == 0) continue;
            fs::path devLink = fs::canonical(entry.path() / "device", ec);
            if (ec || devLink.string().find("/usb") == std::string::npos) continue;
            std::string szStr = readFirstLine(entry.path().string() + "/size");
            if (szStr.empty() || std::strtoll(szStr.c_str(), nullptr, 10) <= 0) continue;
            std::string model = cleanText(readFirstLine(entry.path().string() + "/device/model"));
            commitDevice("/dev/" + bn, "usb", model.empty() ? "USB Drive" : model, "usb", false);
        }
    }
}

void DevicesService::init(EventLoop& loop) {
    loop_ = &loop;
    initialScan();

    if (!proc::commandExists("udevadm")) return;

    int pfd[2];
    if (pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0) return;

    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execlp("udevadm", "udevadm", "monitor", "--udev", "--property",
               "--subsystem-match=input", "--subsystem-match=block",
               static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }

    close(pfd[1]);
    childPid_ = pid;
    pipeFd_ = pfd[0];
    loop_->addFd(pipeFd_, POLLIN, [this](short revents) {
        handleReadable(revents);
    });
}

void DevicesService::shutdown() {
    if (loop_) {
        for (auto& [k, p] : pendingUsb_) {
            if (p.timerId) loop_->cancelTimer(p.timerId);
        }
    }
    pendingUsb_.clear();

    if (pipeFd_ >= 0) {
        if (loop_) loop_->removeFd(pipeFd_);
        close(pipeFd_);
        pipeFd_ = -1;
    }
    if (childPid_ > 0) {
        kill(childPid_, SIGTERM);
        int st = 0;
        waitpid(childPid_, &st, WNOHANG);
        childPid_ = -1;
    }
    loop_ = nullptr;
}

void DevicesService::openDevice(const std::string& kind, const std::string& id) const {
    if (kind != "usb" || id.rfind("/dev/", 0) != 0) return;
    static const char* kScript =
        "dev=\"$1\"; "
        "mp=$(lsblk -nrpo MOUNTPOINT \"$dev\" 2>/dev/null | grep -m1 .); "
        "if [ -z \"$mp\" ] && command -v udisksctl >/dev/null 2>&1; then "
        "  part=$(lsblk -nrpo NAME,FSTYPE \"$dev\" 2>/dev/null | awk '$2 != \"\" {print $1; exit}'); "
        "  [ -n \"$part\" ] || part=\"$dev\"; "
        "  udisksctl mount -b \"$part\" --no-user-interaction >/dev/null 2>&1 || true; "
        "  mp=$(lsblk -nrpo MOUNTPOINT \"$dev\" 2>/dev/null | grep -m1 .); "
        "fi; "
        "[ -n \"$mp\" ] && exec xdg-open \"$mp\" >/dev/null 2>&1";
    proc::spawnDetachedSh(kScript, {id});
}

void DevicesService::handleReadable(short revents) {
    if (revents & (POLLERR | POLLHUP)) {
        shutdown();
        return;
    }
    char tmp[4096];
    for (;;) {
        ssize_t n = read(pipeFd_, tmp, sizeof(tmp));
        if (n > 0) {
            buf_.append(tmp, static_cast<size_t>(n));
        } else {
            if (n == 0) shutdown();
            break;
        }
    }

    size_t pos = 0;
    while ((pos = buf_.find('\n')) != std::string::npos) {
        std::string line = buf_.substr(0, pos);
        buf_.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) {
            flushUdevBlock();
        } else {
            auto eq = line.find('=');
            if (eq != std::string::npos) {
                curBlock_[line.substr(0, eq)] = line.substr(eq + 1);
            }
        }
    }
}

void DevicesService::flushUdevBlock() {
    if (curBlock_.empty()) return;
    handleUdevEvent(curBlock_);
    curBlock_.clear();
}

void DevicesService::handleUdevEvent(const std::unordered_map<std::string, std::string>& ev) {
    auto get = [&](const char* k) -> std::string {
        auto it = ev.find(k);
        return (it != ev.end()) ? it->second : "";
    };

    std::string action = get("ACTION");
    std::string subsys = get("SUBSYSTEM");
    std::string dev = get("DEVNAME");
    if (dev.rfind("/dev/", 0) != 0) {
        std::string dp = get("DEVPATH");
        auto slash = dp.rfind('/');
        if (slash != std::string::npos && slash + 1 < dp.size()) {
            dev = "/dev/" + dp.substr(slash + 1);
        }
    }

    // 1. Gamepad (/dev/input/jsN)
    if (subsys == "input" && dev.rfind("/dev/input/js", 0) == 0) {
        std::string model = cleanText(decodeUdevEnc(get("ID_MODEL_ENC")));
        if (model.empty()) model = cleanText(get("ID_MODEL"));
        if (action == "add") {
            if (model.empty()) {
                std::string bn = dev.substr(std::strlen("/dev/input/"));
                model = readFirstLine("/sys/class/input/" + bn + "/device/name");
            }
            commitDevice(dev, "gamepad", formatGamepadName(model), "sports_esports", true);
        } else if (action == "remove") {
            removeDevice(dev, "gamepad", formatGamepadName(model), "sports_esports");
        }
        return;
    }

    // 2. USB block drives
    if (subsys == "block" && dev.rfind("/dev/", 0) == 0) {
        std::string devtype = get("DEVTYPE");
        bool isUsb = (get("ID_BUS") == "usb") || (get("DEVPATH").find("/usb") != std::string::npos);

        if (action == "add" && devtype == "partition") {
            std::string parent = parentBlockDev(dev);
            auto pit = pendingUsb_.find(parent);
            if (pit != pendingUsb_.end()) {
                std::string lbl = cleanText(decodeUdevEnc(get("ID_FS_LABEL_ENC")));
                if (lbl.empty()) lbl = cleanText(get("ID_FS_LABEL"));
                if (!lbl.empty()) pit->second.label = lbl;
            }
            return;
        }

        if (action == "add" && devtype == "disk" && isUsb && get("ID_CDROM") != "1") {
            std::string model = cleanText(decodeUdevEnc(get("ID_MODEL_ENC")));
            if (model.empty()) model = cleanText(get("ID_MODEL"));
            std::string label = cleanText(decodeUdevEnc(get("ID_FS_LABEL_ENC")));
            if (label.empty()) label = cleanText(get("ID_FS_LABEL"));

            auto& pend = pendingUsb_[dev];
            if (pend.timerId && loop_) loop_->cancelTimer(pend.timerId);
            pend.dev = dev;
            pend.model = model;
            pend.label = label;
            if (loop_) {
                pend.timerId = loop_->addTimer(350, false, [this, dev]() {
                    auto it = pendingUsb_.find(dev);
                    if (it == pendingUsb_.end()) return;
                    PendingUsb p = it->second;
                    pendingUsb_.erase(it);

                    std::string bn = dev.substr(5);
                    std::string szStr = readFirstLine("/sys/block/" + bn + "/size");
                    if (szStr.empty() || std::strtoll(szStr.c_str(), nullptr, 10) <= 0) return;

                    std::string name = !p.label.empty() ? p.label : (!p.model.empty() ? p.model : "USB Drive");
                    commitDevice(dev, "usb", name, "usb", true);
                });
            }
        } else if (action == "remove") {
            auto pit = pendingUsb_.find(dev);
            if (pit != pendingUsb_.end()) {
                if (pit->second.timerId && loop_) loop_->cancelTimer(pit->second.timerId);
                pendingUsb_.erase(pit);
            }
            if (devMap_.count(dev)) {
                removeDevice(dev, "usb", "", "usb");
            }
        }
    }
}

void DevicesService::commitDevice(const std::string& id, const std::string& kind,
                                  const std::string& rawName, const std::string& icon, bool emit) {
    if (devMap_.count(id)) return;
    std::string name = rawName.empty() ? (kind == "gamepad" ? "Gamepad" : "USB Drive") : rawName;
    devMap_[id] = KnownDevice{kind, name, icon};
    if (emit && onDeviceChanged) {
        DeviceEvent ev;
        ev.kind = kind;
        ev.id = id;
        ev.name = name;
        ev.icon = icon;
        ev.openIcon = (kind == "usb") ? "folder_open" : "";
        ev.connected = true;
        onDeviceChanged(ev);
    }
}

void DevicesService::removeDevice(const std::string& id, const std::string& kind,
                                  const std::string& fallbackName, const std::string& icon) {
    auto it = devMap_.find(id);
    if (it == devMap_.end() && fallbackName.empty()) return;
    DeviceEvent ev;
    ev.id = id;
    ev.kind = (it != devMap_.end()) ? it->second.kind : kind;
    ev.name = (it != devMap_.end()) ? it->second.name : fallbackName;
    ev.icon = (it != devMap_.end()) ? it->second.icon : icon;
    ev.openIcon = "";
    ev.connected = false;
    if (it != devMap_.end()) devMap_.erase(it);
    if (onDeviceChanged) onDeviceChanged(ev);
}

} // namespace dn
