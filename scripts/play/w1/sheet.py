"""Weather W1: a contact sheet of the levels' frame 49 (half size, 4 across): build/w1/sheet.png"""
import os, sys
sys.path.insert(0, os.path.expanduser("~/THPSource2"))
from tony.hal import video

levels = [int(x) for x in sys.argv[1:]] or list(range(13))
frame = "frame_00049.ottx"
cols, w, h = 4, 320, 240
rows = (len(levels) + cols - 1) // cols
sheet = bytearray(cols * w * rows * h * 4)
for i, n in enumerate(levels):
    path = os.path.expanduser(f"~/THPSource2/build/w1/L{n}/{frame}")
    image = video.read_image(path)
    rgba = image.rgba() if callable(getattr(image, "rgba", None)) else image.rgba
    ox, oy = (i % cols) * w, (i // cols) * h
    for y in range(h):
        for x in range(w):
            s = ((y * 2) * image.width + x * 2) * 4
            d = ((oy + y) * cols * w + ox + x) * 4
            sheet[d:d + 4] = rgba[s:s + 4]
video.write_png(os.path.expanduser("~/THPSource2/build/w1/sheet.png"), cols * w, rows * h, bytes(sheet))
print("ok")
