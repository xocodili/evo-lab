"""Plot a scoring-panel history (evo-lab-panel history writes <record_id>_history.csv).

    python scripts/panel_plot.py <record_id>_history.csv [out.png]

panel/2 (2026-12-11, after QA qa6): the run and its controls side by side, one colour per series,
every judge in its own panel and never blended (Paul 2026-12-11). Every y axis starts at 0 (QA
qa6 m9: no truncated axes). Panels:
  1. Kolmogorov: median C(x | seed) and median C(x | founders), bytes; the random-values
     control's median as a dashed line.
  2. Adami (a), the searchable sites: C_phys (Miller-Madow), bits; the random-values control as
     a dashed line (the noise floor at this population size).
  3. Adami (b), the other heritable sites (finite alphabets): C_phys (Miller-Madow), bits; not
     drawn where fewer than half the members share the majority layout.
  4. Composition: the share of each population nearest each founder (Hamming on the searchable
     paths).
  5. Fixation: searchable sites newly fixed since gen 0, and of them the ones every founder
     already shared.
Needs matplotlib.
"""

import csv
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

COLOURS = ["#1f77b4", "#d62728", "#2ca02c", "#9467bd", "#8c564b", "#e377c2"]


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else path.rsplit(".", 1)[0] + ".png"
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    series = []
    for r in rows:
        if r["series"] not in series:
            series.append(r["series"])
    random_rows = [r for r in rows if r["series"] == "control:random-values"]
    runs = [s for s in series if s != "control:random-values"]
    near = [k for k in rows[0].keys() if k.startswith("near_")]

    def col(s, k):
        rs = [r for r in rows if r["series"] == s]
        return [int(r["generation"]) for r in rs], [float(r[k]) if r[k] != "" else float("nan") for r in rs]

    fig, axes = plt.subplots(5, 1, figsize=(8, 17), sharex=True)
    ax = axes[0]
    for i, s in enumerate(runs):
        g, y = col(s, "k_cond_seed_median")
        ax.plot(g, y, "o-", color=COLOURS[i % len(COLOURS)], label=f"{s}: C(x|seed)")
        g, y = col(s, "k_cond_founders_median")
        ax.plot(g, y, "s:", color=COLOURS[i % len(COLOURS)], label=f"{s}: C(x|founders)")
    if random_rows:
        ax.axhline(float(random_rows[0]["k_cond_seed_median"]), color="grey", ls="--",
                   label="random values: C(x|seed)")
    ax.set_ylabel("bytes (median)")
    ax.set_title("Kolmogorov: distance from a reference (min over xz, zstd)")
    ax.set_ylim(bottom=0)
    ax.legend(fontsize=7)
    ax.grid(alpha=0.3)

    for ax, key, title in [
        (axes[1], "a_c_phys_mm", "Adami (a) searchable sites, Miller-Madow, 16 real bins"),
        (axes[2], "b_c_phys_mm", "Adami (b) other heritable sites (finite alphabets), Miller-Madow"),
    ]:
        for i, s in enumerate(runs):
            g, y = col(s, key)
            if key.startswith("b_"):
                # (b) is aligned by layout: where fewer than half the members share the majority
                # layout (the world-copy control), it is not shown.
                _, al = col(s, "adami_aligned_bc")
                _, n = col(s, "members")
                y = [v if a >= m / 2 else float("nan") for v, a, m in zip(y, al, n)]
            ax.plot(g, y, "o-", color=COLOURS[i % len(COLOURS)], label=s)
        if random_rows:
            ax.axhline(float(random_rows[0][key]), color="grey", ls="--", label="random values")
        ax.set_ylabel("C_phys, bits")
        ax.set_title(title)
        ax.set_ylim(bottom=0)
        ax.legend(fontsize=7)
        ax.grid(alpha=0.3)

    ax = axes[3]
    styles = ["-", "--", ":"]
    for i, s in enumerate(runs):
        for j, k in enumerate(near):
            g, y = col(s, k)
            n = [float(r["members"]) for r in rows if r["series"] == s]
            ax.plot(g, [a / b for a, b in zip(y, n)], styles[i % len(styles)],
                    color=COLOURS[j % len(COLOURS)],
                    label=f"{k[5:]}" if i == 0 else None)
    ax.set_ylabel("share nearest")
    names = {"-": "solid", "--": "dashed", ":": "dotted"}
    ax.set_title("Composition: share nearest each founder (colour); "
                 + ", ".join(f"{names[styles[i % 3]]} = {s}" for i, s in enumerate(runs)),
                 fontsize=9)
    ax.set_ylim(0, 1)
    ax.legend(fontsize=7)
    ax.grid(alpha=0.3)

    ax = axes[4]
    for i, s in enumerate(runs):
        g, y = col(s, "newly_fixed")
        ax.plot(g, y, "o-", color=COLOURS[i % len(COLOURS)], label=f"{s}: newly fixed")
        g, y = col(s, "newly_fixed_founders_shared")
        ax.plot(g, y, "s:", color=COLOURS[i % len(COLOURS)], label=f"{s}: of them founders shared")
    ax.set_ylabel("sites")
    ax.set_title("Fixation of searchable sites since gen 0")
    ax.set_xlabel("generation")
    ax.set_ylim(bottom=0)
    ax.legend(fontsize=7)
    ax.grid(alpha=0.3)

    fig.tight_layout()
    fig.savefig(out, dpi=110)
    print("wrote", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
