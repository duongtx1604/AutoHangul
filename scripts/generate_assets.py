"""Generate Windows 11 Fluent-style monochrome system tray icons and README hero banner."""

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = ROOT / "assets"
DOCS_DIR = ROOT / "docs"
ASSETS_DIR.mkdir(parents=True, exist_ok=True)
DOCS_DIR.mkdir(parents=True, exist_ok=True)

FONTS_DIR = Path(r"C:\Windows\Fonts")
FONT_EXTRABOLD = str(FONTS_DIR / "Pretendard-ExtraBold.ttf")
FONT_BOLD = str(FONTS_DIR / "Pretendard-Bold.ttf")
FONT_SEMIBOLD = str(FONTS_DIR / "Pretendard-SemiBold.ttf")
FONT_MEDIUM = str(FONTS_DIR / "Pretendard-Medium.ttf")

# Windows 11 default accent blue, in the shades Fluent uses on dark and light surfaces
ACCENT_ON_DARK = (76, 194, 255)
ACCENT_ON_LIGHT = (0, 95, 184)


def render_win11_tray_icon(size: int, light_glyph: bool = True, paused: bool = False) -> Image.Image:
    """
    Render a Windows 11 Fluent-style flat monochrome system tray icon on a transparent canvas.
    - light_glyph=True  -> pure white (#FFFFFF) for Windows 11 Dark Taskbar (standard).
    - light_glyph=False -> deep charcoal (#1A1A1A) for Windows 11 Light Taskbar.
    - paused=True       -> dimmed glyph + sleek Windows 11 Fluent diagonal slash (like muted audio).

    The rounded accent underline is AutoHangul's signature: Windows' own Korean IME indicator is
    a bare white glyph, so without it the two are indistinguishable in the tray. It is drawn in
    the Windows 11 accent blue while active and loses its color when paused.
    """
    ss = size * 4
    img = Image.new("RGBA", (ss, ss), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)

    rgb = (255, 255, 255) if light_glyph else (26, 26, 26)
    alpha = 115 if paused else 255
    fg = (rgb[0], rgb[1], rgb[2], alpha)

    # Match Windows 11 native taskbar icon visual weight and ~12% optical margin
    font_path = FONT_BOLD if size <= 20 else FONT_SEMIBOLD
    glyph_ratio = 0.76 if size <= 20 else 0.74
    font = ImageFont.truetype(font_path, int(ss * glyph_ratio))

    text = "가"
    bbox = draw.textbbox((0, 0), text, font=font)
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    tx = (ss - tw) / 2 - bbox[0]
    ty = ss * 0.40 - th / 2 - bbox[1]  # Sits above the underline

    draw.text((tx, ty), text, font=font, fill=fg)

    # Underline height and position are whole output pixels, so it stays crisp at 16-24 px
    bar_h = max(2, round(size * 0.10))
    bar_bottom = size - round(size * 0.03)
    bar_pad = round(size * 0.10)
    accent = ACCENT_ON_DARK if light_glyph else ACCENT_ON_LIGHT
    bar_color = fg if paused else (*accent, 255)
    draw.rounded_rectangle(
        [bar_pad * 4, (bar_bottom - bar_h) * 4, (size - bar_pad) * 4 - 1, bar_bottom * 4 - 1],
        radius=bar_h * 2,
        fill=bar_color,
    )

    if paused:
        # Clean Windows 11 Fluent diagonal slash with a small transparent knockout halo
        pad = int(ss * 0.14)
        stroke = max(4, int(ss * 0.075))
        end = (ss - pad, (bar_bottom - bar_h) * 4 - int(ss * 0.09))  # Stop above the underline
        # Knockout gap behind slash so it reads crisply even at 16x16
        draw.line([(pad, int(ss * 0.06)), end], fill=(0, 0, 0, 0), width=stroke + max(4, ss // 20))
        slash_color = (rgb[0], rgb[1], rgb[2], 235)
        draw.line([(pad, int(ss * 0.06)), end], fill=slash_color, width=stroke)

    return img.resize((size, size), Image.Resampling.LANCZOS)


def save_multi_ico(path: Path, light_glyph: bool, paused: bool):
    sizes = [16, 20, 24, 32, 48, 64, 128, 256]
    imgs = [render_win11_tray_icon(s, light_glyph=light_glyph, paused=paused) for s in sizes]
    # Pillow's default ICO sizes omit 20 px (the tray size at 125% scaling), so list them explicitly
    imgs[-1].save(path, format="ICO", sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
    print(f"Generated {path.name} ({path.stat().st_size} bytes)")


def generate_icon_preview():
    """Save a crisp preview on a Windows 11 dark taskbar strip to verify legibility."""
    W, H = 520, 120
    img = Image.new("RGBA", (W, H), (32, 32, 32, 255))
    draw = ImageDraw.Draw(img)
    # Top 1px subtle Win11 taskbar highlight
    draw.line([(0, 0), (W, 0)], fill=(58, 58, 58, 255), width=1)

    font = ImageFont.truetype(FONT_MEDIUM, 14)
    x = 30
    for label, sz, paused in [
        ("16px", 16, False),
        ("20px", 20, False),
        ("24px", 24, False),
        ("32px", 32, False),
        ("Paused 24px", 24, True),
        ("Light 24px", 24, False),
    ]:
        if label.startswith("Light"):
            draw.rectangle([x - 14, 14, x + 70, H - 14], fill=(243, 243, 243, 255))
            ic = render_win11_tray_icon(sz, light_glyph=False, paused=False)
            img.paste(ic, (x + 14, 34), ic)
            draw.text((x - 4, 80), label, font=font, fill=(30, 30, 30, 255))
        else:
            ic = render_win11_tray_icon(sz, light_glyph=True, paused=paused)
            img.paste(ic, (x + (36 - sz) // 2, 34 + (32 - sz) // 2), ic)
            draw.text((x - 2, 80), label, font=font, fill=(200, 200, 200, 255))
        x += 82

    out = ASSETS_DIR / "tray_preview.png"
    img.convert("RGB").save(out, format="PNG")
    print(f"Generated {out.name}")


def generate_hero():
    W, H = 1280, 520
    img = Image.new("RGBA", (W, H), (15, 20, 32, 255))
    draw = ImageDraw.Draw(img)

    px = img.load()
    for y in range(H):
        t = y / (H - 1)
        r_base = int(20 * (1 - t) + 12 * t)
        g_base = int(24 * (1 - t) + 15 * t)
        b_base = int(34 * (1 - t) + 24 * t)
        for x in range(W):
            dx = (x - 150) / 380.0
            dy = (y - 130) / 260.0
            glow = max(0.0, 1.0 - (dx * dx + dy * dy)) ** 2
            r = min(255, int(r_base + 24 * glow))
            g = min(255, int(g_base + 48 * glow))
            b = min(255, int(b_base + 96 * glow))
            px[x, y] = (r, g, b, 255)

    draw.rounded_rectangle([12, 12, W - 13, H - 13], radius=24, outline=(56, 68, 88, 170), width=2)

    # Glassy Win11 taskbar tile showcasing the monochrome white '가' system icon
    draw.rounded_rectangle([64, 58, 176, 170], radius=24, fill=(32, 36, 46, 235), outline=(96, 108, 128, 160), width=2)
    icon = render_win11_tray_icon(82, light_glyph=True, paused=False)
    img.paste(icon, (64 + (112 - 82) // 2, 58 + (112 - 82) // 2), icon)

    f_title = ImageFont.truetype(FONT_EXTRABOLD, 54)
    f_sub = ImageFont.truetype(FONT_MEDIUM, 23)
    f_label = ImageFont.truetype(FONT_BOLD, 15)
    f_card = ImageFont.truetype(FONT_SEMIBOLD, 20)
    f_pill = ImageFont.truetype(FONT_SEMIBOLD, 17)
    f_key = ImageFont.truetype(FONT_BOLD, 18)

    draw.text((204, 62), "AutoHangul", font=f_title, fill=(248, 250, 252, 255))
    draw.text(
        (206, 130),
        "Always start Windows Korean IME in Hangul (가) mode when switching languages.",
        font=f_sub,
        fill=(148, 163, 184, 255),
    )

    def draw_keycap(x, y, text, bg=(32, 38, 52, 255), fg=(235, 240, 248, 255), border=(76, 88, 110, 255)):
        bb = draw.textbbox((0, 0), text, font=f_key)
        w = (bb[2] - bb[0]) + 26
        h = 40
        draw.rounded_rectangle([x, y, x + w, y + h], radius=10, fill=bg, outline=border, width=2)
        draw.text((x + 13 - bb[0], y + (h - (bb[3] - bb[1])) / 2 - bb[1]), text, font=f_key, fill=fg)
        return x + w

    # Card 1: Windows Default
    c1_y = 212
    draw.rounded_rectangle([64, c1_y, W - 64, c1_y + 92], radius=16, fill=(28, 34, 48, 195), outline=(68, 80, 102, 140), width=1)
    draw.text((92, c1_y + 14), "WINDOWS 10 / 11 DEFAULT", font=f_label, fill=(248, 113, 113, 255))
    x = 92
    ky = c1_y + 40
    x = draw_keycap(x, ky, "VIE / JPN / CHN / ENG") + 14
    draw.text((x, ky + 6), "→", font=f_card, fill=(148, 163, 184, 255))
    x += 32
    x = draw_keycap(x, ky, "Left Alt + Shift") + 14
    draw.text((x, ky + 6), "→", font=f_card, fill=(148, 163, 184, 255))
    x += 32
    x = draw_keycap(x, ky, "KOR  A", bg=(127, 29, 29, 220), fg=(254, 202, 202, 255), border=(239, 68, 68, 220)) + 18
    draw.text((x, ky + 7), "Stuck in English — extra Right Alt every time", font=f_card, fill=(203, 213, 225, 220))

    # Card 2: With AutoHangul
    c2_y = 320
    draw.rounded_rectangle([64, c2_y, W - 64, c2_y + 92], radius=16, fill=(26, 39, 68, 215), outline=(96, 165, 250, 190), width=2)
    draw.text((92, c2_y + 14), "WITH AUTOHANGUL", font=f_label, fill=(147, 197, 253, 255))
    x = 92
    ky = c2_y + 40
    x = draw_keycap(x, ky, "VIE / JPN / CHN / ENG", bg=(30, 52, 96, 200), border=(96, 165, 250, 150)) + 14
    draw.text((x, ky + 6), "→", font=f_card, fill=(147, 197, 253, 255))
    x += 32
    x = draw_keycap(x, ky, "Left Alt + Shift", bg=(30, 52, 96, 200), border=(96, 165, 250, 150)) + 14
    draw.text((x, ky + 6), "→", font=f_card, fill=(147, 197, 253, 255))
    x += 32
    x = draw_keycap(x, ky, "KOR  가", bg=(248, 250, 252, 255), fg=(15, 23, 42, 255), border=(255, 255, 255, 255)) + 18
    draw.text((x, ky + 7), "Instant Hangul (<2 ms) · Right Alt still toggles 가 ↔ A", font=f_card, fill=(241, 245, 249, 255))

    # Bottom metric pills
    pills = [
        "Pure Win32 C",
        "~165 KB Portable EXE",
        "0% Idle CPU",
        "Win32 · TSF · Chromium",
        "Win11 Fluent Tray Icon",
    ]
    px_cur = 64
    py_cur = 442
    for label in pills:
        bb = draw.textbbox((0, 0), label, font=f_pill)
        pw = (bb[2] - bb[0]) + 28
        ph = 36
        draw.rounded_rectangle([px_cur, py_cur, px_cur + pw, py_cur + ph], radius=18, fill=(30, 38, 52, 210), outline=(71, 85, 105, 160), width=1)
        draw.text((px_cur + 14 - bb[0], py_cur + (ph - (bb[3] - bb[1])) / 2 - bb[1]), label, font=f_pill, fill=(203, 213, 225, 255))
        px_cur += pw + 14

    out_path = DOCS_DIR / "hero.png"
    img.convert("RGB").save(out_path, format="PNG", optimize=True)
    print(f"Generated {out_path} ({out_path.stat().st_size} bytes)")


if __name__ == "__main__":
    # Remove old PNGs if any
    for old in ("icon_active.png", "icon_paused.png"):
        p = ASSETS_DIR / old
        if p.exists():
            p.unlink()
    save_multi_ico(ASSETS_DIR / "icon_active_white.ico", light_glyph=True, paused=False)
    save_multi_ico(ASSETS_DIR / "icon_paused_white.ico", light_glyph=True, paused=True)
    save_multi_ico(ASSETS_DIR / "icon_active_dark.ico", light_glyph=False, paused=False)
    save_multi_ico(ASSETS_DIR / "icon_paused_dark.ico", light_glyph=False, paused=True)
    generate_icon_preview()
    generate_hero()
