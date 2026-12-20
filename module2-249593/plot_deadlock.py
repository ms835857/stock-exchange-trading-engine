"""Plot measured decision time without requiring a Python plotting package."""
import csv
import sys

from PIL import Image, ImageDraw, ImageFont


with open(sys.argv[1], newline="", encoding="utf-8") as source:
    rows = list(csv.DictReader(source))

image = Image.new("RGB", (900, 540), "white")
draw = ImageDraw.Draw(image)
font = ImageFont.load_default()
left, top, right, bottom = 100, 65, 825, 440
maximum = max(float(row[key]) for row in rows for key in ("banker_us", "waitfor_us")) * 1.15

draw.text((left, 20), "Settlement resource decision time", fill="black", font=font)
draw.line((left, top, left, bottom, right, bottom), fill="black", width=2)
for index in range(5):
    y = bottom - index * (bottom - top) / 4
    value = maximum * index / 4
    draw.line((left, y, right, y), fill="#dddddd")
    draw.text((20, y - 7), f"{value:.2f} us", fill="black", font=font)
for key, color, label in (("banker_us", "#1c68a5", "Banker"),
                          ("waitfor_us", "#d97032", "Wait-for graph")):
    points = []
    for index, row in enumerate(rows):
        x = left + index * (right - left) / (len(rows) - 1)
        y = bottom - float(row[key]) / maximum * (bottom - top)
        points.append((x, y))
        draw.ellipse((x - 4, y - 4, x + 4, y + 4), fill=color)
        if key == "banker_us":
            draw.text((x - 6, bottom + 12), row["N"], fill="black", font=font)
    draw.line(points, fill=color, width=3)
    draw.text((right - 180, top + (0 if key == "banker_us" else 20)), label,
              fill=color, font=font)
draw.text((right - 20, bottom + 38), "Accounts (N)", fill="black", font=font)
image.save(sys.argv[2])
