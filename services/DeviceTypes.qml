pragma Singleton
import QtQuick
import Quickshell

// Declarative registry of pluggable udev device types and shared udev helpers.
// Adding a new device type only requires appending an entry to `types`.
Singleton {
    id: root

    function decodeUdevEnc(raw) {
        if (!raw) return "";
        return String(raw).replace(/\\x([0-9a-fA-F]{2})/g, function(_, h) {
            return String.fromCharCode(parseInt(h, 16));
        });
    }

    function cleanText(raw) {
        if (!raw) return "";
        return String(raw)
            .replace(/[\x00-\x1f\x7f-\x9f]/g, " ")
            .replace(/_/g, " ")
            .replace(/\s+/g, " ")
            .trim();
    }

    function devFromPath(path) {
        if (!path) return "";
        const base = String(path).split("/").pop();
        return base ? ("/dev/" + base) : "";
    }

    // Normalizes DEVNAME or falls back to DEVPATH (remove events are often sparse).
    function normalizeDev(ev, prefix) {
        let dev = (ev && ev.DEVNAME) ? ev.DEVNAME : "";
        if (dev.indexOf("/dev/") !== 0) {
            const fromPath = devFromPath(ev ? ev.DEVPATH : "");
            if (fromPath !== "") dev = fromPath;
            else if (dev !== "") dev = (prefix || "/dev/") + dev;
        }
        return dev;
    }

    // "/dev/sdb1" -> "/dev/sdb", "/dev/nvme0n1p1" -> "/dev/nvme0n1"
    function parentDev(dev) {
        const s = String(dev);
        return /\dp\d+$/.test(s) ? s.replace(/p\d+$/, "") : s.replace(/\d+$/, "");
    }

    function isUsb(ev) {
        if (!ev) return false;
        if (ev.ID_BUS === "usb") return true;
        return (ev.DEVPATH || "").indexOf("/usb") !== -1;
    }

    readonly property var helpers: ({
        decodeUdevEnc: decodeUdevEnc,
        cleanText: cleanText,
        devFromPath: devFromPath,
        normalizeDev: normalizeDev,
        parentDev: parentDev,
        isUsb: isUsb
    })

    readonly property var types: [
        {
            kind: "gamepad",
            subsystem: "input",
            label: "Gamepad",
            icon: "sports_esports",
            prefKey: "liveGamepadOsd",
            debounceMs: 0,
            initScanCmd:
                "for js in /sys/class/input/js*; do " +
                "  [ -e \"$js\" ] || continue; " +
                "  dev=\"/dev/input/$(basename \"$js\")\"; " +
                "  name=\"$(cat \"$js/device/name\" 2>/dev/null | tr '\\r\\n\\t' '   ' || true)\"; " +
                "  printf 'gamepad\\t%s\\t%s\\n' \"$dev\" \"$name\"; " +
                "done",
            formatName: function(raw, h) {
                const clean = h.cleanText(raw) || "Gamepad";
                let s = clean
                    .replace(/^Sony Interactive Entertainment\s+/i, "")
                    .replace(/\s+Wireless\s+Controller$/i, "")
                    .replace(/\s+Wired\s+Controller$/i, "")
                    .replace(/\s+USB\s+Controller$/i, "")
                    .replace(/\s+Wireless\s+Gamepad$/i, "")
                    .replace(/\s+USB\s+Gamepad$/i, "")
                    .replace(/\s+Controller$/i, "")
                    .replace(/\s+Gamepad$/i, "")
                    .replace(/\s+/g, " ")
                    .trim();
                return s.length > 0 ? s : clean;
            },
            matchAdd: function(ev, h) {
                const dev = ev.DEVNAME || "";
                if (!/^\/dev\/input\/js\d+$/.test(dev)) return null;
                const model = h.cleanText(h.decodeUdevEnc(ev.ID_MODEL_ENC || "") || ev.ID_MODEL || "");
                return {
                    id: dev,
                    name: model,
                    needsPrepare: model.length === 0
                };
            },
            matchRemove: function(ev, h) {
                const dev = ev.DEVNAME || "";
                if (!/^\/dev\/input\/js\d+$/.test(dev)) return null;
                const model = h.cleanText(h.decodeUdevEnc(ev.ID_MODEL_ENC || "") || ev.ID_MODEL || "");
                return { id: dev, fallbackName: model };
            },
            prepareCommand: function(devs) {
                return [
                    "sh", "-c",
                    "for d in \"$@\"; do " +
                    "  n=${d##*/}; " +
                    "  m=$(cat \"/sys/class/input/$n/device/name\" 2>/dev/null | tr '\\r\\n\\t' '   '); " +
                    "  printf '%s\\t%s\\n' \"$d\" \"$m\"; " +
                    "done",
                    "sh"
                ].concat(devs);
            },
            onPrepared: function(entry, val, h) {
                entry.name = h.cleanText(val) || "Gamepad";
                return true;
            }
        },
        {
            kind: "usb",
            subsystem: "block",
            label: "USB Drive",
            icon: "usb",
            prefKey: "liveUsbOsd",
            debounceMs: 350,
            initScanCmd:
                "for d in /sys/block/*; do " +
                "  [ -e \"$d\" ] || continue; " +
                "  case \"$(basename \"$d\")\" in sr*) continue;; esac; " +
                "  case \"$(readlink -f \"$d/device\" 2>/dev/null)\" in *\"/usb\"*) ;; *) continue;; esac; " +
                "  s=$(cat \"$d/size\" 2>/dev/null); [ -n \"$s\" ] || continue; " +
                "  [ \"$s\" -gt 0 ] 2>/dev/null || continue; " +
                "  m=$(cat \"$d/device/model\" 2>/dev/null | tr '\\r\\n\\t' '   '); " +
                "  printf 'usb\\t%s\\t%s\\n' \"/dev/$(basename \"$d\")\" \"$m\"; " +
                "done",
            formatName: function(raw, h) {
                return h.cleanText(raw) || "USB Drive";
            },
            matchAdd: function(ev, h) {
                if (ev.DEVTYPE !== "disk") return null;
                if (!h.isUsb(ev)) return null;
                if (ev.ID_CDROM === "1") return null;
                const dev = h.normalizeDev(ev, "/dev/");
                if (!dev || dev.indexOf("/dev/") !== 0) return null;
                const model = h.cleanText(h.decodeUdevEnc(ev.ID_MODEL_ENC || ev.ID_MODEL || ""));
                const label = h.cleanText(h.decodeUdevEnc(ev.ID_FS_LABEL_ENC || ev.ID_FS_LABEL || ""));
                return {
                    id: dev,
                    name: label || model || "USB Drive",
                    data: { model: model, label: label },
                    needsPrepare: true
                };
            },
            enrichPending: function(ev, pendingMap, h) {
                if (ev.DEVTYPE !== "partition") return false;
                const dev = h.normalizeDev(ev, "/dev/");
                if (!dev) return false;
                const parent = h.parentDev(dev);
                const entry = pendingMap[parent];
                if (!entry || entry.kind !== "usb") return false;
                const label = h.cleanText(h.decodeUdevEnc(ev.ID_FS_LABEL_ENC || ev.ID_FS_LABEL || ""));
                if (label !== "") entry.data.label = label;
                return true;
            },
            matchRemove: function(ev, h) {
                const dev = h.normalizeDev(ev, "/dev/");
                if (!dev || dev.indexOf("/dev/") !== 0) return null;
                return { id: dev, fallbackName: "" };
            },
            prepareCommand: function(devs) {
                return [
                    "sh", "-c",
                    "for d in \"$@\"; do " +
                    "  n=${d##*/}; " +
                    "  if [ ! -e \"/sys/block/$n\" ]; then printf '%s\\t0\\n' \"$d\"; continue; fi; " +
                    "  s=$(cat \"/sys/block/$n/size\" 2>/dev/null); [ -n \"$s\" ] || s=1; " +
                    "  printf '%s\\t%s\\n' \"$d\" \"$s\"; " +
                    "done",
                    "sh"
                ].concat(devs);
            },
            onPrepared: function(entry, val, h) {
                const size = parseInt(val, 10);
                if (!isNaN(size) && size <= 0) return false;
                const d = entry.data || {};
                entry.name = d.label || d.model || "USB Drive";
                return true;
            },
            openIcon: "folder_open",
            openCommand: function(id) {
                return [
                    "sh", "-c",
                    "dev=\"$1\"; " +
                    "mp=$(lsblk -nrpo MOUNTPOINT \"$dev\" 2>/dev/null | grep -m1 .); " +
                    "if [ -z \"$mp\" ] && command -v udisksctl >/dev/null 2>&1; then " +
                    "  part=$(lsblk -nrpo NAME,FSTYPE \"$dev\" 2>/dev/null | awk '$2 != \"\" {print $1; exit}'); " +
                    "  [ -n \"$part\" ] || part=\"$dev\"; " +
                    "  udisksctl mount -b \"$part\" --no-user-interaction >/dev/null 2>&1 || true; " +
                    "  mp=$(lsblk -nrpo MOUNTPOINT \"$dev\" 2>/dev/null | grep -m1 .); " +
                    "fi; " +
                    "[ -n \"$mp\" ] && xdg-open \"$mp\" >/dev/null 2>&1 &",
                    "sh", id
                ];
            }
        }
    ]
}
