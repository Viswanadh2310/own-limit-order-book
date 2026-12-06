#!/usr/bin/env python3
"""Plot market simulation results.

Reads results/sim_book.csv and results/sim_trades.csv, writes
results/sim_price.png, sim_spread.png, sim_depth.png, sim_flow.png
and results/sim_summary.csv.

Run from the repository root:  python analysis/plot_sim.py
"""
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import pandas as pd

ROOT = Path(__file__).resolve().parent.parent
RESULTS = ROOT / "results"

SLICE_STEPS = 500          # the price chart shows only the opening steps


def load(name):
    path = RESULTS / name
    if not path.is_file():
        sys.exit(f"{path} not found — run build/market_sim.exe first")
    return pd.read_csv(path)


def save(fig, name):
    out = RESULTS / name
    fig.savefig(out, dpi=120, bbox_inches="tight")
    plt.close(fig)
    print(f"wrote {out}")


def plot_price(book, trades):
    """Fair value, the bid-ask band, and individual trade prices."""

    # Keep only the opening SLICE_STEPS steps.
    book_slice = book[book["step"] < SLICE_STEPS]
    trades_slice = trades[trades["step"] < SLICE_STEPS]

    fig, ax = plt.subplots(figsize=(12, 6))

    x = book_slice["step"]

    # Fair value line.
    ax.plot(
        x,
        book_slice["fair_value"],
        label="Fair Value",
        linewidth=1.5
    )

    # Bid-ask shaded band.
    ax.fill_between(
        x,
        book_slice["best_bid"],
        book_slice["best_ask"],
        alpha=0.3,
        label="Bid-Ask Spread"
    )

    # Individual trade prices.
    ax.scatter(
        trades_slice["step"],
        trades_slice["price"],
        label="Trade Prices",
        s=12,
        alpha=0.6
    )

    ax.set_xlabel("Step")
    ax.set_ylabel("Price")
    ax.set_title(f"Market Price (First {SLICE_STEPS} Steps)")
    ax.legend()
    ax.grid(True, alpha=0.3)

    fig.tight_layout()
    save(fig, "sim_price.png")

def plot_spread(book):
    """Spread per step, with a rolling mean over the raw series."""

    fig, ax = plt.subplots(figsize=(12, 6))

    # Raw spread, faint in the background.
    ax.plot(
        book["step"],
        book["spread"],
        label="Raw Spread",
        alpha=0.15,
        linewidth=0.5
    )

    # Rolling average, clearly visible.
    rolling_mean = book["spread"].rolling(window=100).mean()

    ax.plot(
        book["step"],
        rolling_mean,
        label="100-step Rolling Mean",
        linewidth=1.8
    )

    ax.set_xlabel("Step")
    ax.set_ylabel("Spread")
    ax.set_title("Bid-Ask Spread Over Time")
    ax.legend()
    ax.grid(True, alpha=0.3)

    fig.tight_layout()
    save(fig, "sim_spread.png")

def plot_depth(book):
    """Bid and ask depth at the best level, over the opening 500 steps."""

    # Show only the opening 500 steps.
    book_slice = book[book["step"] < SLICE_STEPS]

    fig, ax = plt.subplots(figsize=(12, 6))

    ax.plot(
        book_slice["step"],
        book_slice["bid_depth"],
        label="Bid Depth",
        linewidth=1.2
    )

    ax.plot(
        book_slice["step"],
        book_slice["ask_depth"],
        label="Ask Depth",
        linewidth=1.2
    )

    ax.set_xlabel("Step")
    ax.set_ylabel("Quantity")
    ax.set_title(f"Best-Level Order Book Depth (First {SLICE_STEPS} Steps)")
    ax.legend()
    ax.grid(True, alpha=0.3)

    fig.tight_layout()
    save(fig, "sim_depth.png")

def plot_flow(trades):
    """Aggressive buy volume positive, aggressive sell volume negative."""

    trades = trades.copy()

    # Vectorised signed volume calculation.
    trades["signed_quantity"] = (
        trades["quantity"]
        * trades["aggressor"].map({"B": 1, "S": -1})
    )

    # Net aggressive volume per step.
    flow = trades.groupby("step")["signed_quantity"].sum()

    # Include steps with no trades as zero flow.
    flow = flow.reindex(range(int(trades["step"].max()) + 1), fill_value=0)

    # Smooth the series over 100 steps.
    rolling_mean = flow.rolling(window=100).mean()

    fig, ax = plt.subplots(figsize=(12, 6))

    ax.plot(
        flow.index,
        flow.values,
        label="Net Order Flow",
        alpha=0.25,
        linewidth=0.7
    )

    ax.plot(
        rolling_mean.index,
        rolling_mean.values,
        label="100-step Rolling Mean",
        linewidth=1.5
    )

    ax.axhline(0, linewidth=0.8)

    ax.set_xlabel("Step")
    ax.set_ylabel("Net Aggressive Volume")
    ax.set_title("Signed Order Flow Over Time")
    ax.legend()
    ax.grid(True, axis="y", alpha=0.3)

    fig.tight_layout()
    save(fig, "sim_flow.png")

def write_summary(book, trades):
    summary = {
        "steps": len(book),
        "trades": len(trades),
        "mean_spread": book["spread"].mean(),
        "median_spread": book["spread"].median(),
        "mean_bid_depth": book["bid_depth"].mean(),
        "mean_ask_depth": book["ask_depth"].mean(),
        "buy_volume": trades.loc[trades["aggressor"] == "B", "quantity"].sum(),
        "sell_volume": trades.loc[trades["aggressor"] == "S", "quantity"].sum(),
        "final_fair_value": book["fair_value"].iloc[-1],
        "final_mid": book["mid"].iloc[-1],
    }
    out = RESULTS / "sim_summary.csv"
    pd.DataFrame([summary]).to_csv(out, index=False)
    print(f"wrote {out}")


def main():
    book = load("sim_book.csv")
    trades = load("sim_trades.csv")

    plot_price(book, trades)
    plot_spread(book)
    plot_depth(book)
    plot_flow(trades)
    write_summary(book, trades)


if __name__ == "__main__":
    main()