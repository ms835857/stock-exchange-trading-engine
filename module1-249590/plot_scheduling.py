"""Plot the simulated waiting times using Pillow, as in the Engine benchmark."""
import csv
import sys

from PIL import Image, ImageDraw


with open(sys.argv[1], newline="", encoding="utf-8") as source:
    rows = list(csv.DictReader(source))

series = [
    ("fcfs_wait_ms", "#1c68a5", "FCFS"),
    ("rr_wait_ms", "#b85522", "Round Robin"),
]
image = Image.new("RGB", (840, 520), "white")
draw = ImageDraw.Draw(image)
left, right, top, bottom = 95, 785, 90, 425
maximum = max(1, max(float(row[key]) for row in rows for key, _, _ in series) * 1.10)

draw.text((left, 24), "Gateway scheduling: average order waiting time", fill="#172435")
draw.text((left, 50), "Simulated dispatch workload", fill="#41556d")
draw.text((left, 68), "Mean wait (ms)", fill="#172435")
for tick in range(5):
    y = bottom - tick * (bottom - top) / 4
    draw.line((left, y, right, y), fill="#dce2ea")
    draw.text((45, y - 6), f"{maximum * tick / 4:.1f}", fill="#172435")
draw.line((left, top, left, bottom, right, bottom), fill="#172435", width=2)

xs = [left + index * (right - left) / (len(rows) - 1) for index in range(len(rows))]
for x, row in zip(xs, rows):
    draw.text((x - 3, bottom + 12), row["traders"], fill="#172435")
draw.text(((left + right) // 2 - 40, bottom + 38), "Number of traders", fill="#172435")

for index, (key, color, name) in enumerate(series):
    points = [(x, bottom - float(row[key]) / maximum * (bottom - top))
              for x, row in zip(xs, rows)]
    draw.line(points, fill=color, width=4)
    for x, y in points:
        radius = 6 if index == 0 else 3
        draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=color)
    y = top + index * 24
    draw.line((left + 30, y + 8, left + 58, y + 8), fill=color, width=4)
    draw.text((left + 66, y), name, fill="#172435")

image.save(sys.argv[2])
