"""Draws the app icon (res/app.ico) and a preview strip.

The icon: a dark rounded tile with a white "i" and the overlay's green "O", on a 64-unit grid
(the same geometry as the branding mockup). Each size is drawn 8x larger and scaled down.

    python tools/make_icon.py [preview.png]
"""
import os
import sys

from PIL import Image, ImageDraw

GREEN = (0x00, 0xFF, 0x00, 255)
WHITE = (0xEC, 0xEC, 0xEC, 255)
TILE = (0x1E, 0x1E, 0x1E, 255)
EDGE = (0x3A, 0x3A, 0x3A, 255)
SIZES = [16, 20, 24, 32, 40, 48, 64, 256]
SS = 8  # supersampling

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def draw(size):
    big = size * SS
    u = big / 64.0  # one grid unit
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Up to 32 px, edges snap to whole output pixels so the small icons stay crisp.
    snap = size <= 32

    def at(v):
        return round(v * size / 64.0) * SS if snap else round(v * u)

    def box(x0, y0, x1, y1):
        return [at(x0), at(y0), at(x1) - 1, at(y1) - 1]

    d.rounded_rectangle(box(0, 0, 64, 64), radius=round(14 * u), fill=EDGE)
    d.rounded_rectangle(box(2, 2, 62, 62), radius=round(12 * u), fill=TILE)
    # "i": stem and dot
    d.rounded_rectangle(box(13, 27, 21, 51), radius=round(2 * u), fill=WHITE)
    d.ellipse(box(17 - 4.5, 17 - 4.5, 17 + 4.5, 17 + 4.5), fill=WHITE)
    # "O": a ring, outer radius 15, inner 8
    d.ellipse(box(40 - 15, 37 - 15, 40 + 15, 37 + 15), fill=GREEN)
    d.ellipse(box(40 - 8, 37 - 8, 40 + 8, 37 + 8), fill=TILE)
    return img.resize((size, size), Image.LANCZOS)


def main():
    images = [draw(s) for s in SIZES]
    out = os.path.join(ROOT, "res", "app.ico")
    images[-1].save(out, format="ICO", sizes=[(s, s) for s in SIZES], append_images=images[:-1])
    print("wrote", out, os.path.getsize(out), "bytes")

    if len(sys.argv) > 1:
        # Each size at 1x, then the small ones blown up 8x (nearest), on dark and light.
        small = [16, 20, 24, 32]
        w = sum(SIZES) + 10 * len(SIZES) + sum(s * 8 for s in small) + 10 * len(small) + 20
        h = 2 * (max(256, 32 * 8) + 20)
        strip = Image.new("RGBA", (w, h), (0, 0, 0, 255))
        for row, bg in enumerate([(0x1C, 0x1C, 0x1C, 255), (0xEE, 0xEE, 0xEE, 255)]):
            y0 = row * (h // 2)
            ImageDraw.Draw(strip).rectangle([0, y0, w, y0 + h // 2], fill=bg)
            x = 10
            for s, im in zip(SIZES, images):
                strip.alpha_composite(im, (x, y0 + 10))
                x += s + 10
            for s in small:
                im = images[SIZES.index(s)].resize((s * 8, s * 8), Image.NEAREST)
                strip.alpha_composite(im, (x, y0 + 10))
                x += s * 8 + 10
        strip.save(sys.argv[1])
        print("preview", sys.argv[1])


if __name__ == "__main__":
    main()
