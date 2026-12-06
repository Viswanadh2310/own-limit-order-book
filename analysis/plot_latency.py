#!/usr/bin/env python3
"""Plot benchmark latency results.

Reads results/bench_summary.csv and results/latency_hist.csv, writes
results/latency_hist.png and results/latency_percentiles.png.

Run from the repository root:  python analysis/plot_latency.py
"""
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")          # no display needed; write files directly
import matplotlib.pyplot as plt
from matplotlib.ticker import ScalarFormatter 
import pandas as pd

ROOT = Path(__file__).resolve().parent.parent
RESULTS = ROOT / "results"


def load(name):
    path = RESULTS / name
    if not path.is_file():
        sys.exit(f"{path} not found — run build/bench_orderbook.exe first")
    return pd.read_csv(path)


def plot_histogram(hist):
    fig, ax = plt.subplots(figsize=(9, 5))

    for operation in hist["operation"].unique():
        rows = hist[hist["operation"] == operation]
        # Bucket boundaries double, so a log x-axis spaces them evenly.
        centres = (rows["bucket_start_ns"] + rows["bucket_end_ns"]) / 2
        ax.plot(centres, rows["count"], marker="o", label=operation)

    ax.set_xscale("log")
    ax.set_yscale("log")
    ax.set_xlabel("latency (ns, log scale)")
    ax.set_ylabel("operations (log scale)")
    ax.set_title("Latency distribution by operation type")
    ax.legend()
    ax.grid(True, which="both", alpha=0.3)

    out = RESULTS / "latency_hist.png"
    fig.savefig(out, dpi=120, bbox_inches="tight")
    print(f"wrote {out}")


def plot_percentiles(summary):
    """Grouped bar chart: p50, p90, p99, p99.9 for each operation type."""

    percentiles = ["p50_us", "p90_us", "p99_us", "p999_us"]

    operations = summary["operation"].tolist()

    x = range(len(operations))
    width = 0.2

    fig, ax = plt.subplots(figsize=(10, 6))

    for i, percentile in enumerate(percentiles):
        values = summary[percentile]

        positions = [
            j + (i - 1.5) * width
            for j in x
        ]

        ax.bar(
            positions,
            values,
            width,
            label=percentile.replace("_us", "")
        )

    ax.set_yscale("log")
    ax.set_xlabel("Operation")
    ax.set_ylabel("Latency (µs, log scale)")
    ax.set_title("Latency Percentiles by Operation")
    ax.set_xticks(list(x))
    ax.set_xticklabels(operations)
    ax.legend(loc="upper left", bbox_to_anchor=(1.01, 1))
    ax.yaxis.set_major_formatter(ScalarFormatter())
    ax.yaxis.set_minor_formatter(ScalarFormatter())
    ax.grid(True, axis="y", which="both", alpha=0.3)

    fig.tight_layout()

    out = RESULTS / "latency_percentiles.png"
    fig.savefig(out, dpi=120, bbox_inches="tight")
    plt.close(fig)

    print(f"wrote {out}")


def main():
    plot_histogram(load("latency_hist.csv"))
    plot_percentiles(load("bench_summary.csv"))


if __name__ == "__main__":
    main()