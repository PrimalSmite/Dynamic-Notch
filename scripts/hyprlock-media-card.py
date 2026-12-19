#!/usr/bin/env python3
"""Render the macOS Liquid Glass media card for hyprlock (matches LockSurfaceContent.qml)."""

import hashlib
import math
import os
import subprocess
import sys
import urllib.parse
import urllib.request

import cairo
import gi

gi.require_version("Pango", "1.0")
gi.require_version("PangoCairo", "1.0")
from gi.repository import Pango, PangoCairo  # noqa: E402
from PIL import Image  # noqa: E402

SCALE = 2
W = 344
H = 138

RUNTIME_DIR = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
CACHE_DIR = os.path.join(RUNTIME_DIR, "hyprlock-media")
os.makedirs(CACHE_DIR, exist_ok=True)


def run_playerctl(args):
    try:
        p = subprocess.run(
            ["playerctl", *args],
            capture_output=True,
            text=True,
            timeout=1.0,
        )
        if p.returncode == 0:
            return p.stdout.strip()
    except Exception:
        pass
    return ""


def get_media_state():
    status = run_playerctl(["status"])
    if status not in ("Playing", "Paused"):
        return None
    meta = run_playerctl(
        ["metadata", "--format", "{{title}}\x1f{{artist}}\x1f{{mpris:artUrl}}\x1f{{mpris:length}}"]
    )
    if not meta:
        return None
    parts = meta.split("\x1f")
    while len(parts) < 4:
        parts.append("")
    title, artist, art_url, length_us = parts[0].strip(), parts[1].strip(), parts[2].strip(), parts[3].strip()
    if not title:
        return None

    try:
        length_sec = max(0.0, float(length_us) / 1_000_000.0) if length_us else 0.0
    except ValueError:
        length_sec = 0.0

    pos_str = run_playerctl(["position"])
    try:
        pos_sec = max(0.0, float(pos_str)) if pos_str else 0.0
    except ValueError:
        pos_sec = 0.0

    if length_sec > 0.0:
        pos_sec = min(pos_sec, length_sec)

    return {
        "status": status,
        "playing": status == "Playing",
        "title": title,
        "artist": artist,
        "art_url": art_url,
        "pos": pos_sec,
        "len": length_sec,
    }


def fmt_time(sec):
    s = max(0, int(sec))
    m, r = divmod(s, 60)
    h, m = divmod(m, 60)
    if h > 0:
        return f"{h}:{m:02d}:{r:02d}"
    return f"{m}:{r:02d}"


def resolve_art_path(art_url):
    if not art_url:
        return ""
    if art_url.startswith("file://"):
        p = urllib.parse.unquote(art_url[7:])
        return p if os.path.isfile(p) else ""
    if os.path.isfile(art_url):
        return art_url
    if art_url.startswith("http://") or art_url.startswith("https://"):
        h = hashlib.sha1(art_url.encode("utf-8")).hexdigest()[:16]
        dst = os.path.join(CACHE_DIR, f"art-{h}.img")
        if os.path.isfile(dst) and os.path.getsize(dst) > 0:
            return dst
        try:
            req = urllib.request.Request(art_url, headers={"User-Agent": "DynamicNotch-Hyprlock/1.0"})
            with urllib.request.urlopen(req, timeout=1.5) as resp:
                data = resp.read(4 * 1024 * 1024)
            tmp = dst + ".tmp"
            with open(tmp, "wb") as f:
                f.write(data)
            os.replace(tmp, dst)
            return dst
        except Exception:
            return ""
    return ""


def rounded_rect(ctx, x, y, w, h, r):
    r = min(r, w / 2.0, h / 2.0)
    ctx.new_sub_path()
    ctx.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    ctx.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    ctx.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    ctx.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    ctx.close_path()


def load_pil_to_cairo(path, size_px):
    try:
        im = Image.open(path).convert("RGBA")
        w, h = im.size
        side = min(w, h)
        left = (w - side) // 2
        top = (h - side) // 2
        im = im.crop((left, top, left + side, top + side)).resize((size_px, size_px), Image.LANCZOS)
        # Convert RGBA -> premultiplied BGRA for Cairo FORMAT_ARGB32 (little-endian)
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


def make_layout(ctx, text, font_desc, max_w=None, elide=False, tnum=False):
    layout = PangoCairo.create_layout(ctx)
    desc = Pango.FontDescription.from_string(font_desc)
    layout.set_font_description(desc)
    if tnum:
        attrs = Pango.AttrList()
        attrs.insert(Pango.attr_font_features_new("tnum=1"))
        layout.set_attributes(attrs)
    if max_w is not None:
        layout.set_width(int(max_w * Pango.SCALE))
    if elide:
        layout.set_ellipsize(Pango.EllipsizeMode.END)
        layout.set_single_paragraph_mode(True)
    layout.set_text(text, -1)
    return layout


def draw_icon_centered(ctx, name, cx, cy, px_size, rgba):
    layout = make_layout(ctx, name, f"Material Symbols Rounded {px_size * 0.75:.2f}")
    desc = layout.get_font_description()
    desc.set_variations("FILL=1,wght=500")
    layout.set_font_description(desc)
    ink, logical = layout.get_pixel_extents()
    ctx.save()
    ctx.set_source_rgba(*rgba)
    ctx.move_to(cx - logical.width / 2.0, cy - logical.height / 2.0)
    PangoCairo.show_layout(ctx, layout)
    ctx.restore()


def render(state, out_path):
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, W * SCALE, H * SCALE)
    ctx = cairo.Context(surf)
    ctx.scale(SCALE, SCALE)

    # 1. Frosted Liquid Glass card backdrop (matches LockSurfaceContent.qml GlassSurface)
    rounded_rect(ctx, 0.5, 0.5, W - 1.0, H - 1.0, 22.0)
    ctx.set_source_rgba(0.10, 0.10, 0.12, 0.44)
    ctx.fill_preserve()

    # Subtle top-to-bottom specular Liquid Glass sheen
    sheen = cairo.LinearGradient(0, 0, 0, H)
    sheen.add_color_stop_rgba(0.0, 1.0, 1.0, 1.0, 0.12)
    sheen.add_color_stop_rgba(0.38, 1.0, 1.0, 1.0, 0.02)
    sheen.add_color_stop_rgba(1.0, 1.0, 1.0, 1.0, 0.05)
    ctx.set_source(sheen)
    ctx.fill_preserve()

    # Crisp 1px specular glass border
    ctx.set_line_width(1.0)
    ctx.set_source_rgba(1.0, 1.0, 1.0, 0.28)
    ctx.stroke()

    # 2. Compact Header: 46x46 rounded album art + title & artist
    art_x, art_y, art_s = 16.0, 14.0, 46.0
    ctx.save()
    rounded_rect(ctx, art_x, art_y, art_s, art_s, 10.0)
    ctx.set_source_rgba(1.0, 1.0, 1.0, 0.12)
    ctx.fill_preserve()
    ctx.clip()

    art_path = resolve_art_path(state["art_url"])
    art_surf = load_pil_to_cairo(art_path, int(art_s * SCALE)) if art_path else None
    if art_surf is not None:
        ctx.save()
        ctx.translate(art_x, art_y)
        ctx.scale(1.0 / SCALE, 1.0 / SCALE)
        ctx.set_source_surface(art_surf, 0, 0)
        ctx.paint()
        ctx.restore()
    else:
        draw_icon_centered(ctx, "music_note", art_x + art_s / 2.0, art_y + art_s / 2.0, 20.0, (1, 1, 1, 0.50))
    ctx.restore()

    # 1px border around album art
    rounded_rect(ctx, art_x + 0.5, art_y + 0.5, art_s - 1.0, art_s - 1.0, 10.0)
    ctx.set_line_width(1.0)
    ctx.set_source_rgba(1.0, 1.0, 1.0, 0.16)
    ctx.stroke()

    # Title & Artist
    tx = art_x + art_s + 12.0
    tw = W - 16.0 - tx

    title_layout = make_layout(ctx, state["title"], "SF Pro Display Semibold 10.5", max_w=tw, elide=True)
    _, t_log = title_layout.get_pixel_extents()

    artist_text = state["artist"]
    if artist_text:
        artist_layout = make_layout(ctx, artist_text, "SF Pro Display 9", max_w=tw, elide=True)
        _, a_log = artist_layout.get_pixel_extents()
        block_h = t_log.height + 2.0 + a_log.height
        ty = art_y + (art_s - block_h) / 2.0
        ctx.set_source_rgba(1.0, 1.0, 1.0, 1.0)
        ctx.move_to(tx, ty)
        PangoCairo.show_layout(ctx, title_layout)

        ctx.set_source_rgba(1.0, 1.0, 1.0, 0.66)
        ctx.move_to(tx, ty + t_log.height + 2.0)
        PangoCairo.show_layout(ctx, artist_layout)
    else:
        ty = art_y + (art_s - t_log.height) / 2.0
        ctx.set_source_rgba(1.0, 1.0, 1.0, 1.0)
        ctx.move_to(tx, ty)
        PangoCairo.show_layout(ctx, title_layout)

    # 3. Progress Bar Row (y = 70..86, cy = 78)
    bar_cy = 78.0
    pos = state["pos"]
    length = state["len"]
    rem = max(0.0, length - pos)
    ratio = max(0.0, min(1.0, pos / length)) if length > 0.0 else 0.0

    el_layout = make_layout(ctx, fmt_time(pos), "SF Pro Display 8.25", tnum=True)
    _, el_log = el_layout.get_pixel_extents()
    ctx.set_source_rgba(1.0, 1.0, 1.0, 0.60)
    ctx.move_to(16.0, bar_cy - el_log.height / 2.0)
    PangoCairo.show_layout(ctx, el_layout)

    rem_layout = make_layout(ctx, "-" + fmt_time(rem), "SF Pro Display 8.25", tnum=True)
    _, rem_log = rem_layout.get_pixel_extents()
    ctx.set_source_rgba(1.0, 1.0, 1.0, 0.60)
    ctx.move_to(W - 16.0 - rem_log.width, bar_cy - rem_log.height / 2.0)
    PangoCairo.show_layout(ctx, rem_layout)

    track_x = 16.0 + el_log.width + 8.0
    track_r = W - 16.0 - rem_log.width - 8.0
    track_w = max(12.0, track_r - track_x)
    track_h = 3.0

    # Track background
    rounded_rect(ctx, track_x, bar_cy - track_h / 2.0, track_w, track_h, track_h / 2.0)
    ctx.set_source_rgba(1.0, 1.0, 1.0, 0.22)
    ctx.fill()

    # Track fill
    fill_w = track_w * ratio
    if fill_w > 0.5:
        rounded_rect(ctx, track_x, bar_cy - track_h / 2.0, fill_w, track_h, track_h / 2.0)
        ctx.set_source_rgba(1.0, 1.0, 1.0, 0.88)
        ctx.fill()

    # Crisp white circular thumb knob (7px diameter)
    knob_x = max(track_x + 3.5, min(track_x + track_w - 3.5, track_x + fill_w))
    ctx.new_sub_path()
    ctx.arc(knob_x, bar_cy, 3.5, 0, 2 * math.pi)
    ctx.set_source_rgba(1.0, 1.0, 1.0, 1.0)
    ctx.fill()

    # 4. Playback Controls Row (cy = 111, centered at x = 172, spacing 58px center-to-center)
    ctrl_cy = 111.0
    cx = W / 2.0
    draw_icon_centered(ctx, "fast_rewind", cx - 58.0, ctrl_cy, 22.0, (1.0, 1.0, 1.0, 0.88))
    draw_icon_centered(ctx, "pause" if state["playing"] else "play_arrow", cx, ctrl_cy, 28.0, (1.0, 1.0, 1.0, 1.0))
    draw_icon_centered(ctx, "fast_forward", cx + 58.0, ctrl_cy, 22.0, (1.0, 1.0, 1.0, 0.88))

    tmp = out_path + ".tmp.png"
    surf.write_to_png(tmp)
    os.replace(tmp, out_path)


def main():
    state = get_media_state()
    if state is None:
        # Print nothing so hyprlock hides the media card completely
        return

    out_path = os.path.join(CACHE_DIR, "card.png")
    sig_path = os.path.join(CACHE_DIR, "card.sig")
    sig = f"{state['status']}|{state['title']}|{state['artist']}|{state['art_url']}|{int(state['pos'])}|{int(state['len'])}"

    try:
        if os.path.isfile(out_path) and os.path.isfile(sig_path):
            with open(sig_path, "r", encoding="utf-8") as f:
                if f.read().strip() == sig:
                    print(out_path)
                    return
    except Exception:
        pass

    render(state, out_path)
    try:
        with open(sig_path, "w", encoding="utf-8") as f:
            f.write(sig)
    except Exception:
        pass
    print(out_path)


if __name__ == "__main__":
    main()
