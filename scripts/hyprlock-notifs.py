#!/usr/bin/env python3
"""Render top-right Liquid Glass notification stack for hyprlock (matches LockSurfaceContent.qml)."""

import glob
import hashlib
import json
import math
import os
import sys
import time

import cairo
import gi

gi.require_version("Pango", "1.0")
gi.require_version("PangoCairo", "1.0")
from gi.repository import Pango, PangoCairo  # noqa: E402
from PIL import Image  # noqa: E402

SCALE = 2
W = 312
H = 340  # Fixed height >= 5*60 + 4*8 = 332 so lesser side is always W=312
CARD_H = 60
CARD_GAP = 8
MAX_CARDS = 5

RUNTIME_DIR = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
CACHE_DIR = os.path.join(RUNTIME_DIR, "hyprlock-notifs")
os.makedirs(CACHE_DIR, exist_ok=True)


def rounded_rect(ctx, x, y, w, h, r):
    r = min(r, w / 2.0, h / 2.0)
    ctx.new_sub_path()
    ctx.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    ctx.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    ctx.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    ctx.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    ctx.close_path()


def time_ago(ts_sec, now_sec):
    if not ts_sec:
        return ""
    sec = max(0, int(now_sec - ts_sec))
    if sec < 60:
        return "now"
    m = sec // 60
    if m < 60:
        return f"{m}m ago"
    h = m // 60
    if h < 24:
        return f"{h}h ago"
    return f"{h // 24}d ago"


def find_icon_file(icon_name):
    if not icon_name:
        return ""
    if icon_name.startswith("file://"):
        icon_name = icon_name[7:]
    if os.path.isfile(icon_name):
        return icon_name
    # Quick lookup in common icon themes (PNG/WebP/JPG)
    candidates = [
        f"/usr/share/icons/hicolor/64x64/apps/{icon_name}.png",
        f"/usr/share/icons/hicolor/128x128/apps/{icon_name}.png",
        f"/usr/share/icons/hicolor/48x48/apps/{icon_name}.png",
        f"/usr/share/pixmaps/{icon_name}.png",
    ]
    for c in candidates:
        if os.path.isfile(c):
            return c
    for pattern in (
        f"/usr/share/icons/*/64x64/apps/{icon_name}.png",
        f"/usr/share/icons/*/48x48/apps/{icon_name}.png",
        f"/usr/share/icons/hicolor/*/apps/{icon_name}.png",
    ):
        matches = glob.glob(pattern)
        if matches:
            return matches[0]
    return ""


def load_pil_to_cairo(path, size_px):
    try:
        im = Image.open(path).convert("RGBA")
        w, h = im.size
        side = min(w, h)
        left = (w - side) // 2
        top = (h - side) // 2
        im = im.crop((left, top, left + side, top + side)).resize((size_px, size_px), Image.LANCZOS)
        raw = bytearray(im.tobytes())
        for i in range(0, len(raw), 4):
            r, g, b, a = raw[i], raw[i + 1], raw[i + 2], raw[i + 3]
            if a < 255:
                r = (r * a) // 255
                g = (g * a) // 255
                b = (b * a) // 255
            raw[i] = b
            raw[i + 1] = g
            raw[i + 2] = r
            raw[i + 3] = a
        return cairo.ImageSurface.create_for_data(raw, cairo.FORMAT_ARGB32, size_px, size_px)
    except Exception:
        return None


def make_layout(ctx, text, font_desc, max_w=None, elide=False):
    layout = PangoCairo.create_layout(ctx)
    layout.set_font_description(Pango.FontDescription.from_string(font_desc))
    if max_w is not None:
        layout.set_width(int(max_w * Pango.SCALE))
    if elide:
        layout.set_ellipsize(Pango.EllipsizeMode.END)
        layout.set_single_paragraph_mode(True)
    layout.set_text(text, -1)
    return layout


def render(items, out_path):
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, W * SCALE, H * SCALE)
    ctx = cairo.Context(surf)
    ctx.scale(SCALE, SCALE)

    now = time.time()
    for idx, n in enumerate(items[:MAX_CARDS]):
        y = idx * (CARD_H + CARD_GAP)

        # Liquid Glass notification card (radius 17)
        rounded_rect(ctx, 0.5, y + 0.5, W - 1.0, CARD_H - 1.0, 17.0)
        ctx.set_source_rgba(0.10, 0.10, 0.12, 0.40)
        ctx.fill_preserve()

        sheen = cairo.LinearGradient(0, y, 0, y + CARD_H)
        sheen.add_color_stop_rgba(0.0, 1.0, 1.0, 1.0, 0.11)
        sheen.add_color_stop_rgba(0.45, 1.0, 1.0, 1.0, 0.02)
        sheen.add_color_stop_rgba(1.0, 1.0, 1.0, 1.0, 0.04)
        ctx.set_source(sheen)
        ctx.fill_preserve()

        ctx.set_line_width(1.0)
        ctx.set_source_rgba(1.0, 1.0, 1.0, 0.24)
        ctx.stroke()

        # App icon squircle (34x34, radius 9)
        ix, iy, isz = 12.0, y + (CARD_H - 34.0) / 2.0, 34.0
        ctx.save()
        rounded_rect(ctx, ix, iy, isz, isz, 9.0)
        ctx.set_source_rgba(1.0, 1.0, 1.0, 0.12)
        ctx.fill_preserve()
        ctx.clip()

        icon_file = find_icon_file(n.get("icon", ""))
        icon_surf = load_pil_to_cairo(icon_file, int(isz * SCALE)) if icon_file else None
        if icon_surf is not None:
            ctx.save()
            ctx.translate(ix, iy)
            ctx.scale(1.0 / SCALE, 1.0 / SCALE)
            ctx.set_source_surface(icon_surf, 0, 0)
            ctx.paint()
            ctx.restore()
        else:
            ic_layout = make_layout(ctx, "notifications", "Material Symbols Rounded 13.5")
            ic_desc = ic_layout.get_font_description()
            ic_desc.set_variations("FILL=1,wght=500")
            ic_layout.set_font_description(ic_desc)
            _, ic_log = ic_layout.get_pixel_extents()
            ctx.set_source_rgba(1.0, 1.0, 1.0, 0.85)
            ctx.move_to(ix + (isz - ic_log.width) / 2.0, iy + (isz - ic_log.height) / 2.0)
            PangoCairo.show_layout(ctx, ic_layout)
        ctx.restore()

        # App name + relative time + privacy-masked "Notification"
        tx = ix + isz + 11.0
        right_edge = W - 14.0

        ago = time_ago(n.get("time", 0), now)
        ago_w = 0.0
        if ago:
            ago_layout = make_layout(ctx, ago, "SF Pro Display 8.25")
            _, ago_log = ago_layout.get_pixel_extents()
            ago_w = ago_log.width + 8.0
            ctx.set_source_rgba(1.0, 1.0, 1.0, 0.56)
            ctx.move_to(right_edge - ago_log.width, y + 14.0)
            PangoCairo.show_layout(ctx, ago_layout)

        app_name = (n.get("appName") or "System").strip()
        name_layout = make_layout(ctx, app_name, "SF Pro Display Semibold 9.75", max_w=max(40.0, right_edge - tx - ago_w), elide=True)
        ctx.set_source_rgba(1.0, 1.0, 1.0, 1.0)
        ctx.move_to(tx, y + 12.0)
        PangoCairo.show_layout(ctx, name_layout)

        sub_layout = make_layout(ctx, "Notification", "SF Pro Display 9", max_w=max(40.0, right_edge - tx), elide=True)
        ctx.set_source_rgba(1.0, 1.0, 1.0, 0.72)
        ctx.move_to(tx, y + 32.0)
        PangoCairo.show_layout(ctx, sub_layout)

    tmp = out_path + ".tmp.png"
    surf.write_to_png(tmp)
    os.replace(tmp, out_path)


def main():
    json_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(RUNTIME_DIR, "dynamic-notch-notifs.json")
    if not os.path.isfile(json_path):
        return
    try:
        with open(json_path, "r", encoding="utf-8") as f:
            items = json.load(f)
    except Exception:
        return

    if not isinstance(items, list) or len(items) == 0:
        return

    out_path = os.path.join(CACHE_DIR, "stack.png")
    sig_path = os.path.join(CACHE_DIR, "stack.sig")
    now_min = int(time.time() // 30)
    sig = hashlib.sha1((json.dumps(items[:MAX_CARDS], sort_keys=True) + f"|{now_min}").encode("utf-8")).hexdigest()

    try:
        if os.path.isfile(out_path) and os.path.isfile(sig_path):
            with open(sig_path, "r", encoding="utf-8") as f:
                if f.read().strip() == sig:
                    print(out_path)
                    return
    except Exception:
        pass

    render(items, out_path)
    try:
        with open(sig_path, "w", encoding="utf-8") as f:
            f.write(sig)
    except Exception:
        pass
    print(out_path)


if __name__ == "__main__":
    main()
