"""Generates res/Float.ico (run: python tools/make_icon.py). Needs Pillow."""
from pathlib import Path
from PIL import Image, ImageDraw

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
S = 1024  # draw large, then downsample


def draw() -> Image.Image:
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # Screen: dark rounded square with a thin light outline.
    d.rounded_rectangle((64, 160, 960, 864), radius=120, fill=(28, 30, 34, 255),
                        outline=(205, 210, 218, 255), width=44)
    # Floating PiP window in the lower-right corner.
    d.rounded_rectangle((470, 470, 900, 806), radius=64, fill=(64, 150, 255, 255))
    # Play triangle inside the PiP window.
    cx, cy, r = 685, 638, 96
    d.polygon([(cx - r * 0.7, cy - r), (cx - r * 0.7, cy + r), (cx + r, cy)], fill=(255, 255, 255, 255))
    return im


def main() -> None:
    big = draw()
    out = Path(__file__).resolve().parent.parent / "res" / "Float.ico"
    out.parent.mkdir(exist_ok=True)
    big.save(out, format="ICO", sizes=[(s, s) for s in SIZES])
    big.resize((256, 256), Image.LANCZOS).save(out.with_suffix(".png"))
    print("wrote", out)


if __name__ == "__main__":
    main()
