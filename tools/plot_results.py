# /// script
# requires-python = ">=3.10"
# dependencies = ["matplotlib>=3.8", "numpy>=1.26"]
# ///
"""plot_results.py - charts from the per-cycle CSVs that rt_ruckig wrote on QNX.

usage: uv run tools/plot_results.py results/demo [--out docs/img]

Writes (dark theme, 1920x1080-friendly):
  trajectory.png   joint setpoints vs time with the random targets (mode jump, prio 60)
  track.png        mode track: Ruckig re-plans every 1 ms toward a moving target
  compute.png      distribution of Ruckig update() time per cycle
  isolation.png    period interval per cycle with a CPU hog, at prio 10 vs prio 60
  misses.png       share of 1 kHz releases missed, per configuration
"""
import argparse
import csv
import gzip
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402

SURF, TEXT, TEXT2, GRID = "#191919", "#efefef", "#9c9c9c", "#3a3a3a"
SERIES = ["#338ced", "#e76624", "#00a888", "#d28e05", "#e24d8b", "#0aac23", "#9887ef", "#eb6263"]
JOINTS = ["base", "shoulder", "elbow", "wrist1", "wrist2", "wrist3"]

plt.rcParams.update({
    "figure.facecolor": SURF, "axes.facecolor": SURF, "savefig.facecolor": SURF,
    "text.color": TEXT, "axes.labelcolor": TEXT2, "xtick.color": TEXT2, "ytick.color": TEXT2,
    "axes.edgecolor": GRID, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.6,
    "axes.spines.top": False, "axes.spines.right": False, "font.size": 13,
    "axes.titlesize": 15, "axes.titleweight": "bold", "legend.frameon": False, "lines.linewidth": 2,
})


def load(path: Path) -> dict[str, np.ndarray]:
    with (gzip.open(path, "rt") if path.suffix == ".gz" else path.open()) as f:
        rows = list(csv.reader(f))
    head, data = rows[0], np.array(rows[1:], dtype=float)
    return {h: data[:, i] for i, h in enumerate(head)}


def save(fig, out: Path, name: str):
    fig.savefig(out / name, dpi=120, bbox_inches="tight")
    plt.close(fig)
    print("wrote", out / name)


def trajectory(d, out, name, title, t_max):
    t = d["t_ms"] / 1000
    m = t <= t_max
    fig, axes = plt.subplots(3, 2, figsize=(16, 8.4), sharex=True)
    calc = t[(d["new_calc"] > 0) & m]
    for j, ax in enumerate(axes.T.flat):
        ax.plot(t[m], d[f"t{j}"][m], color=TEXT2, lw=1.2, ls="--", label="target")
        ax.plot(t[m], d[f"p{j}"][m], color=SERIES[j], label="Ruckig setpoint")
        if len(calc) < 60:
            for c in calc:
                ax.axvline(c, color=GRID, lw=1, zorder=0)
        ax.set_ylabel(f"{JOINTS[j]} [rad]")
    axes[0, 0].legend(loc="upper left", ncol=2, fontsize=11)
    for ax in axes[-1]:
        ax.set_xlabel("time on QNX [s]")
    fig.suptitle(title, color=TEXT, fontsize=17, fontweight="bold", x=0.01, ha="left")
    fig.tight_layout()
    save(fig, out, name)


def compute(runs, out):
    rt, tr = runs.get("rt"), runs.get("track-hog")
    fig, ax = plt.subplots(figsize=(16, 7))
    bins = np.logspace(np.log10(0.08), np.log10(1500), 120)
    groups = []
    if rt is not None:
        groups.append(("sampling the current trajectory (prio 60, jump)", rt["compute_us"][rt["new_calc"] == 0], SERIES[0]))
        groups.append(("new trajectory after a target jump", rt["compute_us"][rt["new_calc"] > 0], SERIES[1]))
    if tr is not None:
        groups.append(("re-plan every cycle (track mode, with hog)", tr["compute_us"], SERIES[2]))
    for label, v, col in groups:
        ax.hist(v, bins=bins, color=col, alpha=0.85, label=f"{label}  (n={len(v):,}, p99.9={np.percentile(v, 99.9):.1f} µs, max={v.max():.1f} µs)")
    ax.axvline(1000, color=TEXT, lw=1.5, ls=":")
    ax.set_xscale("log")
    ax.set_yscale("log")
    ax.set_xlabel("Ruckig update() time per cycle on QNX 8.0 [µs]  (log scale)")
    ax.set_ylabel("cycles (log scale)")
    ax.text(950, 3, "1 ms cycle budget ", color=TEXT, ha="right", va="bottom")
    ax.legend(loc="upper left", bbox_to_anchor=(0, -0.13), fontsize=12)
    ax.set_title("6-DOF Ruckig update() inside a 1 kHz SCHED_FIFO loop", loc="left")
    save(fig, out, "compute.png")


def isolation(runs, out):
    pairs = [("nort-hog", "prio 10 (below the hog): the loop waits for the hog", SERIES[7]),
             ("rt-hog", "SCHED_FIFO prio 60 (above the hog)", SERIES[0])]
    pairs = [p for p in pairs if p[0] in runs]
    if not pairs:
        return
    fig, axes = plt.subplots(len(pairs), 1, figsize=(16, 7.5), sharex=True, sharey=True)
    axes = np.atleast_1d(axes)
    for ax, (name, label, col) in zip(axes, pairs):
        d = runs[name]
        t = d["t_ms"] / 1000
        m = (t >= 10) & (t <= 10.1)
        ax.axhline(1.0, color=TEXT2, lw=1, ls="--", zorder=1)
        ax.plot(t[m], d["interval_us"][m] / 1000, color=col, lw=2, marker="o", ms=4, zorder=3)
        ax.set_ylabel("time since last\ncycle [ms]")
        due = len(d["cycle"]) + d["skipped"].sum()
        miss = d["miss"].sum() + d["skipped"].sum()
        ax.set_title(f"{label}: {int(miss):,} of {int(due):,} releases missed ({100 * miss / due:.2f}%)", loc="left", color=TEXT, fontsize=14)
        ax.set_ylim(0, 7)
    axes[-1].set_xlabel("time on QNX [s] (a 100 ms window; cpu_hog: FIFO prio 20, 5 ms busy / 5 ms idle, same CPU)")
    fig.tight_layout()
    save(fig, out, "isolation.png")


def misses(runs, out):
    order = [("rt", "prio 60, idle"), ("rt-hog", "prio 60 + hog"), ("track-hog", "prio 60 + hog,\nre-plan every cycle"),
             ("nort-hog", "prio 10 + hog")]
    order = [o for o in order if o[0] in runs]
    vals, labels = [], []
    for name, lab in order:
        d = runs[name]
        due = len(d["cycle"]) + d["skipped"].sum()
        vals.append(100 * (d["miss"].sum() + d["skipped"].sum()) / due)
        labels.append(lab)
    fig, ax = plt.subplots(figsize=(16, 6))
    y = np.arange(len(vals))[::-1]
    cols = [SERIES[7] if "prio 10" in l else SERIES[0] for l in labels]
    ax.set_axisbelow(True)
    ax.barh(y, vals, color=cols, height=0.6)
    for yi, v in zip(y, vals):
        ax.text(v + 0.6, yi, f"{v:.3f}%" if v < 1 else f"{v:.1f}%", va="center", color=TEXT, fontsize=14)
    ax.set_yticks(y, labels)
    ax.set_xlim(0, max(55, max(vals) * 1.15))
    ax.grid(axis="y", visible=False)
    ax.set_xlabel("1 kHz releases that missed the 500 µs deadline or never ran [%]  (60 s per run)")
    ax.set_title("QNX priorities isolate the control loop from a CPU hog on the same core", loc="left")
    save(fig, out, "misses.png")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("results")
    ap.add_argument("--out", default="docs/img")
    a = ap.parse_args()
    res, out = Path(a.results), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    runs = {p.name.split(".")[0]: load(p) for p in sorted([*res.glob("*.csv"), *res.glob("*.csv.gz")])}
    if "rt" in runs:
        trajectory(runs["rt"], out, "trajectory.png",
                   "Ruckig on QNX 8.0: new random target every 2 s, re-planned online from the moving state", 14)
    if "track-hog" in runs:
        trajectory(runs["track-hog"], out, "track.png",
                   "Track mode: the target moves every 1 ms and Ruckig re-plans every cycle", 14)
    compute(runs, out)
    isolation(runs, out)
    misses(runs, out)


if __name__ == "__main__":
    main()
