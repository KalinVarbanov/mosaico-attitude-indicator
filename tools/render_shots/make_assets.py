"""Turn render_shots PPM output into store images: screenshots, cover and icon.

Usage: python make_assets.py <ppm-dir> <out-dir> <font-regular.ttf> <font-bold.ttf>
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

SCREEN = 480
CORNER_R = 60          # Physical panel corner radius (native pixels).
SUPERSAMPLE = 4

SHOTS = [
    "vintage_day", "vintage_night", "coldwar_day", "coldwar_night", "coldwar_new_flag",
    "soviet_day", "soviet_night", "modern_day", "modern_night", "glass_day", "glass_night",
    "hud_day", "hud_night", "settings_coldwar", "settings_vintage_night",
]


def rounded_mask(size: int, radius: int) -> Image.Image:
    big = Image.new("L", (size * SUPERSAMPLE, size * SUPERSAMPLE), 0)
    ImageDraw.Draw(big).rounded_rectangle(
        (0, 0, size * SUPERSAMPLE - 1, size * SUPERSAMPLE - 1),
        radius * SUPERSAMPLE, fill=255)
    return big.resize((size, size), Image.LANCZOS)


def screenshot(ppm: Path) -> Image.Image:
    img = Image.open(ppm).convert("RGBA")
    img.putalpha(rounded_mask(SCREEN, CORNER_R))
    return img


def device(shot: Image.Image, scale: float) -> Image.Image:
    """The screen on a dark device face with a soft shadow."""
    pad = 36
    size = int(SCREEN * scale)
    body = size + 2 * pad
    canvas = Image.new("RGBA", (body + 80, body + 80), (0, 0, 0, 0))
    shadow = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rounded_rectangle(
        (40, 52, 40 + body, 52 + body), int((CORNER_R + pad) * scale), fill=(0, 0, 0, 170))
    canvas.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(22)))
    ImageDraw.Draw(canvas).rounded_rectangle(
        (40, 40, 40 + body, 40 + body), int((CORNER_R * scale) + pad),
        fill=(30, 32, 36, 255), outline=(62, 66, 72, 255), width=3)
    canvas.alpha_composite(shot.resize((size, size), Image.LANCZOS), (40 + pad, 40 + pad))
    return canvas


def cover(shots: dict, out: Path, regular: str, bold: str) -> None:
    w, h = 1920, 1080
    img = Image.new("RGBA", (w, h), (13, 15, 18, 255))
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse((900, 80, 1900, 1080), fill=(238, 134, 54, 60))
    gd.ellipse((-200, 300, 800, 1300), fill=(58, 134, 200, 50))
    img.alpha_composite(glow.filter(ImageFilter.GaussianBlur(160)))

    # Three styles fanned out: Soviet night behind, Cold War, Vintage in front.
    img.alpha_composite(device(shots["soviet_night"], 0.78), (1390, 70))
    img.alpha_composite(device(shots["coldwar_day"], 0.84), (1180, 380))
    img.alpha_composite(device(shots["vintage_day"], 0.90), (880, 200))

    d = ImageDraw.Draw(img)
    d.text((120, 290), "Attitude", font=ImageFont.truetype(bold, 120), fill=(242, 226, 179))
    d.text((120, 420), "Indicator", font=ImageFont.truetype(bold, 120), fill=(242, 226, 179))
    d.text((124, 590), "Six real instrument styles",
           font=ImageFont.truetype(regular, 44), fill=(200, 204, 210))
    d.text((124, 646), "for ESP-Mosaico",
           font=ImageFont.truetype(regular, 44), fill=(200, 204, 210))
    small = ImageFont.truetype(regular, 30)
    d.text((124, 740), "Vintage · Cold War · Soviet", font=small, fill=(140, 146, 154))
    d.text((124, 784), "Modern · Glass · HUD", font=small, fill=(140, 146, 154))
    d.text((124, 828), "Day and night · new or used finish", font=small, fill=(140, 146, 154))
    img.convert("RGB").save(out, quality=92)


def icon(shot: Image.Image, out: Path) -> None:
    """64x64 RGBA: the instrument face, circular, transparent outside."""
    face = shot.crop((240 - 228, 240 - 228, 240 + 228, 240 + 228)).resize((256, 256), Image.LANCZOS)
    mask = Image.new("L", (256, 256), 0)
    ImageDraw.Draw(mask).ellipse((2, 2, 253, 253), fill=255)
    face.putalpha(mask)
    face.resize((64, 64), Image.LANCZOS).save(out)


def main() -> None:
    ppm_dir, out_dir = Path(sys.argv[1]), Path(sys.argv[2])
    regular, bold = sys.argv[3], sys.argv[4]
    out_dir.mkdir(parents=True, exist_ok=True)
    shots = {}
    for name in SHOTS:
        shots[name] = screenshot(ppm_dir / f"{name}.ppm")
        shots[name].save(out_dir / f"{name}.png")
    cover(shots, out_dir / "cover.jpg", regular, bold)
    icon(shots["coldwar_day"], out_dir / "icon_64.png")
    for path in sorted(out_dir.iterdir()):
        print(path)


if __name__ == "__main__":
    main()
