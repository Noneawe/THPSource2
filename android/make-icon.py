#!/usr/bin/env python3
"""Builds the launcher icon from the user's own THawk2.exe: make-icon.py <THawk2.exe>.

The letters keep the shapes of the game's 32x32 icon, smoothed; the wheel behind them is drawn anew.
The result (app/src/local/res, ignored by git) is made from game files: do not commit or publish it."""
import io, pathlib, subprocess, sys
from PIL import Image, ImageChops, ImageDraw, ImageFilter

out = pathlib.Path(__file__).resolve().parent / "app/src/local/res"
ico = subprocess.run(["7z", "e", "-so", sys.argv[1], ".rsrc/ICON/3.ico"], check=True, capture_output=True).stdout
src = Image.open(io.BytesIO(ico)).convert("RGBA")

SIZE, ART = 432, 216   # an adaptive icon's layer at xxxhdpi; the side the 32x32 art takes in it

def mask(test):
    m = Image.new("L", src.size)
    m.putdata([255 if p[3] > 128 and test(*p[:3]) else 0 for p in getattr(src, "get_flattened_data", src.getdata)()])
    # up eightfold, rounded off, then down to size: smooth edges from the pixel steps
    m = m.resize((256, 256), Image.BICUBIC).filter(ImageFilter.GaussianBlur(3))
    m = m.point(lambda v: 255 if v > 118 else 0).resize((ART, ART), Image.LANCZOS)
    full = Image.new("L", (SIZE, SIZE))
    full.paste(m, ((SIZE - ART) // 2, (SIZE - ART) // 2))
    return full

white = mask(lambda r, g, b: min(r, g, b) > 170)
red = mask(lambda r, g, b: r > 90 and g < 70 and b < 90)

def solid(colour, alpha):
    im = Image.new("RGBA", alpha.size, colour)
    im.putalpha(alpha)
    return im

def gradient(top, bottom):
    g = Image.linear_gradient("L").resize((SIZE, SIZE))
    return Image.composite(Image.new("RGBA", (SIZE, SIZE), bottom), Image.new("RGBA", (SIZE, SIZE), top), g)

def wheel():
    s = 4
    im = Image.new("RGBA", (SIZE * s, SIZE * s))
    d = ImageDraw.Draw(im)
    cx, cy = SIZE / 2, SIZE / 2 + 14
    for r, c in ((98, "#0d0d10"), (93, "#4a4b52"), (80, "#7d7f88"), (58, "#63656d"), (40, "#2a2b30"), (31, "#8d9099"), (15, "#17181c")):
        d.ellipse([(cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s], fill=c)
    return im.resize((SIZE, SIZE), Image.LANCZOS)

def letters(layer, m, colour):
    edge = m.filter(ImageFilter.MaxFilter(9))
    shadow = ImageChops.offset(edge, 0, 6).filter(ImageFilter.GaussianBlur(5))
    layer.alpha_composite(solid("#000000", shadow.point(lambda v: v * 2 // 3)))
    layer.alpha_composite(solid("#101014", edge))
    layer.alpha_composite(solid(colour, m))

fore = wheel()
letters(fore, red, "#d0103a")
letters(fore, white, "#ffffff")
back = gradient("#f2711c", "#8c2f0a")   # the orange of the game's menus
mono_wheel = wheel().getchannel("A")
inner = Image.new("L", (SIZE, SIZE))
ImageDraw.Draw(inner).ellipse([SIZE / 2 - 80, SIZE / 2 - 66, SIZE / 2 + 80, SIZE / 2 + 94], fill=255)
mono = solid("#ffffff", ImageChops.lighter(ImageChops.subtract(mono_wheel, inner), ImageChops.lighter(white, red)))

px = out / "drawable-xxxhdpi"
px.mkdir(parents=True, exist_ok=True)
(out / "mipmap-anydpi-v26").mkdir(exist_ok=True)
fore.save(px / "ic_launcher_foreground.png")
back.save(px / "ic_launcher_background.png")
mono.save(px / "ic_launcher_monochrome.png")
(out / "mipmap-anydpi-v26/ic_launcher.xml").write_text(
    '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
    + "".join(f'    <{k} android:drawable="@drawable/ic_launcher_{k}"/>\n' for k in ("background", "foreground", "monochrome"))
    + "</adaptive-icon>\n")

# what a launcher shows: the middle 72 of the 108 units, cut to a circle and to a rounded square
view = back.copy()
view.alpha_composite(fore)
view = view.crop((72, 72, 360, 360))
sheet = Image.new("RGBA", (640, 320), "#202124")
for i, radius in enumerate((144, 70)):
    cut = Image.new("L", view.size)
    ImageDraw.Draw(cut).rounded_rectangle([0, 0, 287, 287], radius, fill=255)
    sheet.paste(view, (16 + i * 320, 16), cut)
sheet.save(out.parent / "preview.png")
