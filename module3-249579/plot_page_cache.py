"""Plot the FIFO and LRU fault counts produced by page_cache --csv."""

import argparse
import csv
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import MaxNLocator


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv_path", type=Path)
    parser.add_argument("png_path", type=Path)
    args = parser.parse_args()

    with args.csv_path.open(newline="", encoding="utf-8") as source:
        rows = sorted(csv.DictReader(source), key=lambda row: int(row["frames"]))
    if not rows:
        parser.error("input CSV contains no measurements")

    frames = [int(row["frames"]) for row in rows]
    fifo = [int(row["fifo_faults"]) for row in rows]
    lru = [int(row["lru_faults"]) for row in rows]

    fig, ax = plt.subplots(figsize=(8, 4.8), layout="constrained")
    ax.set_title("Page faults by number of frames", loc="left", fontweight="bold", pad=14)
    ax.set_xlabel("Number of frames")
    ax.set_ylabel("Page faults")
    ax.set_xticks(frames)
    ax.yaxis.set_major_locator(MaxNLocator(integer=True))
    ax.spines[["top", "right"]].set_visible(False)
    ax.grid(axis="y", color="#dbe2ea")
    ax.set_axisbelow(True)
    ax.plot(frames, fifo, color="#23598c", label="FIFO", marker="o", linewidth=2,
            markersize=9, markerfacecolor="white", markeredgewidth=1.7)
    ax.plot(frames, lru, color="#a94815", label="LRU", marker="s", linestyle="--",
            linewidth=2, markersize=4)
    ax.legend(loc="upper right", frameon=False)

    # The fixed trace demonstrates an increase in FIFO faults as frames grow.
    for current in range(1, len(frames)):
        if fifo[current] > fifo[current - 1]:
            ax.annotate(f"FIFO: {fifo[current - 1]} to {fifo[current]} faults",
                        xy=(frames[current], fifo[current]), xytext=(-30, 23),
                        textcoords="offset points", ha="right", color="#23598c",
                        arrowprops={"arrowstyle": "->", "color": "#23598c"})
            break

    fig.savefig(args.png_path, dpi=160, facecolor="white")
    plt.close(fig)


if __name__ == "__main__":
    main()
