"""Plots for the longrun stage (tools/longrun): one colour per seed, fixed order.

    python3 tools/longrun/plot_longrun.py RUNS_DIR PREFIX SEED [SEED ...]

Reads RUNS_DIR/PREFIX-s<seed>/days.csv, snapshots.csv and panel/*_history.csv. Writes
RUNS_DIR/PREFIX_population.png (living bodies, campers, cumulative births, husks over days) and
RUNS_DIR/PREFIX_panel.png (panel scores over snapshot days: members and unique genomes,
Kolmogorov median C(x|founders), Adami (a) C_phys Miller-Madow; the panel's neutral world-copy
control dotted, one control generation per snapshot step; the random-values floor dashed).
"""
import csv
import glob
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

COLOURS = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17"]


def rows(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def style(ax, title, ylabel):
    ax.set_title(title, loc="left", fontsize=10)
    ax.set_ylabel(ylabel, fontsize=9)
    ax.grid(alpha=0.25, lw=0.6)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    ax.set_ylim(bottom=0)


def main():
    runs, prefix, seeds = sys.argv[1], sys.argv[2], sys.argv[3:]
    fig, axes = plt.subplots(4, 1, figsize=(9, 13), sharex=True)
    for i, s in enumerate(seeds):
        d = rows(os.path.join(runs, f"{prefix}-s{s}", "days.csv"))
        day = [float(r["day"]) for r in d]
        c = COLOURS[i]
        axes[0].plot(day, [int(r["population"]) for r in d], color=c, lw=2, label=f"seed {s}")
        axes[1].plot(day, [int(r["campers"]) for r in d], color=c, lw=2, label=f"seed {s}")
        axes[2].plot(day, [int(r["births_cum"]) for r in d], color=c, lw=2, label=f"seed {s}")
        axes[3].plot(day, [int(r["husks"]) for r in d], color=c, lw=2, label=f"seed {s}")
    style(axes[0], "Living bodies (organisms with at least one live cell)", "bodies")
    style(axes[1], "Campers (all four cell types alive)", "bodies")
    style(axes[2], "Cumulative births (buds released)", "births")
    style(axes[3], "Husks (organism flagged alive with no cells)", "organisms")
    axes[3].set_xlabel("sim day")
    axes[0].legend(frameon=False, fontsize=9)
    fig.suptitle(f"{prefix}: open vent world, 13 founders, 60 campers, no feed bag", fontsize=11)
    fig.tight_layout()
    fig.savefig(os.path.join(runs, f"{prefix}_population.png"), dpi=110)

    fig, axes = plt.subplots(4, 1, figsize=(9, 13), sharex=True)
    floor = None
    for i, s in enumerate(seeds):
        base = os.path.join(runs, f"{prefix}-s{s}")
        snaps = {int(r["history_gen"]): float(r["day"]) for r in rows(os.path.join(base, "snapshots.csv"))}
        hs = sorted(glob.glob(os.path.join(base, "panel", "*_history.csv")), key=os.path.getmtime)
        if not hs:
            continue
        h = rows(hs[-1])
        c = COLOURS[i]
        for series, ls, lab in (("history", "-", f"seed {s}"), ("control:world-copy", ":", None)):
            rs = [r for r in h if r["series"] == series]
            x = [snaps.get(int(r["generation"]), float("nan")) for r in rs]
            if series == "history":
                axes[0].plot(x, [int(r["members"]) for r in rs], ls, color=c, lw=2, marker="o", ms=4, label=lab)
                axes[1].plot(x, [int(r["unique_genomes"]) for r in rs], ls, color=c, lw=2, marker="o", ms=4, label=lab)
            axes[2].plot(x, [float(r["k_cond_founders_median"]) for r in rs], ls, color=c, lw=2 if lab else 1.2,
                         marker="o" if lab else None, ms=4, label=lab)
            axes[3].plot(x, [float(r["a_c_phys_mm"]) for r in rs], ls, color=c, lw=2 if lab else 1.2,
                         marker="o" if lab else None, ms=4, label=lab)
        rv = [r for r in h if r["series"] == "control:random-values"]
        if rv:
            floor = float(rv[0]["a_c_phys_mm"])
    if floor is not None:
        axes[3].axhline(floor, color="grey", ls="--", lw=1)
        axes[3].text(1, floor, " random-values control", va="bottom", fontsize=8, color="#555")
    style(axes[0], "Genomes in the snapshot (members)", "genomes")
    style(axes[1], "Unique genomes", "genomes")
    style(axes[2], "Kolmogorov: median C(x | founders), bytes (dotted: neutral world-copy control)", "bytes")
    style(axes[3], "Adami (a): C_phys, Miller-Madow, bits (dotted: neutral control)", "bits")
    axes[3].set_xlabel("sim day (control: generation k drawn at snapshot k)")
    axes[0].legend(frameon=False, fontsize=9)
    fig.suptitle(f"{prefix}: scoring panel over the snapshots", fontsize=11)
    fig.tight_layout()
    fig.savefig(os.path.join(runs, f"{prefix}_panel.png"), dpi=110)


if __name__ == "__main__":
    main()
