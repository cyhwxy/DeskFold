"""Generate res/app.ico (Windows 11 style rounded blue square + white 3x2 grid)."""
import os
from PIL import Image, ImageDraw

S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))

# vertical blue gradient
grad = Image.new("RGBA", (S, S))
gd = ImageDraw.Draw(grad)
top = (0x2E, 0xA6, 0xF0)
bot = (0x0B, 0x6B, 0xD6)
for y in range(S):
    t = y / (S - 1)
    c = tuple(int(top[i] + (bot[i] - top[i]) * t) for i in range(3)) + (255,)
    gd.line([(0, y), (S, y)], fill=c)

mask = Image.new("L", (S, S), 0)
md = ImageDraw.Draw(mask)
pad = int(S * 0.07)
md.rounded_rectangle([pad, pad, S - pad, S - pad], radius=int(S * 0.22), fill=255)
img.paste(grad, (0, 0), mask)

# white grid cells
cell = int(S * 0.17)
gap = int(S * 0.06)
cols, rows = 3, 2
gw = cols * cell + (cols - 1) * gap
gh = rows * cell + (rows - 1) * gap
x0 = (S - gw) // 2
y0 = (S - gh) // 2
d = ImageDraw.Draw(img)
for r in range(rows):
    for c in range(cols):
        x = x0 + c * (cell + gap)
        y = y0 + r * (cell + gap)
        d.rounded_rectangle([x, y, x + cell, y + cell], radius=int(cell * 0.28),
                            fill=(255, 255, 255, 242))

out = img.resize((256, 256), Image.LANCZOS)
here = os.path.dirname(os.path.abspath(__file__))
out.save(os.path.join(here, "app.ico"),
         sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64),
                (128, 128), (256, 256)])
print("app.ico written")
