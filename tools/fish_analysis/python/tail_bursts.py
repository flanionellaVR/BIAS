"""Does the tail find more bouts in dense bout series than the speed does? Tail bursts inside speed-based bouts.

usage: pixi run python tail_bursts.py <fish_analysis_out2> <doc_dir>

Input: doc_dir/bouts.csv (speed-based bouts), doc_dir/megabouts_intervals.csv (written by megabouts/run_megabouts.py: Megabouts tail
bursts at threshold 10, Megabouts heading-only bouts, the SchulzeLab rule) and the frames tables (speed).
For every speed-based bout: how many tail bursts start inside it? In bouts with two or more bursts, does the second burst add
something the speed shows (a new rise after a dip) and a heading change of its own? Tail bursts without a speed-based bout?
Writes tail_bursts.md, tail_bursts.csv and tail_bursts.png into <doc_dir>.
"""
import sys
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

out_dir, doc_dir = Path(sys.argv[1]), Path(sys.argv[2])
BLUE, RED, GREY, GREEN = "#2c7bb6", "#d7191c", "#999999", "#1a9641"
RISE = 10.0      # mm/s: a speed rise of this size after a trough counts as a new movement
METHODS = {"full_t10": "Megabouts tail (threshold 10)", "head": "Megabouts heading only", "rule": "SchulzeLab rule"}


def wrap180(d):
    return (np.asarray(d) + 180.0) % 360.0 - 180.0


def cmean(deg):
    return np.degrees(np.angle(np.mean(np.exp(1j * np.radians(deg)))))


bouts = pd.read_csv(doc_dir / "bouts.csv")
iv = pd.read_csv(doc_dir / "megabouts_intervals.csv")
rec = {}
for fp in sorted(out_dir.glob("*_frames.csv")):
    pre = fp.name[: -len("_frames.csv")]
    if pre not in set(bouts.recording):
        continue
    mm = float({l.split()[0]: l.split()[1:] for l in (out_dir / f"{pre}_info.txt").read_text().splitlines() if l.split()}["mm_per_px"][0])
    df = pd.read_csv(fp)
    found = df.found.to_numpy() == 1
    t = df.t.to_numpy()
    xs = pd.Series(np.where(found, df.cx_px * mm, np.nan)).rolling(5, center=True, min_periods=5).mean().to_numpy()
    ys = pd.Series(np.where(found, -df.cy_px * mm, np.nan)).rolling(5, center=True, min_periods=5).mean().to_numpy()
    sp = np.full(len(t), np.nan); sp[1:-1] = np.hypot(xs[2:] - xs[:-2], ys[2:] - ys[:-2]) / (t[2:] - t[:-2])
    rec[pre] = dict(t=t, speed=sp, h=np.where(found, df.heading_deg, np.nan))


def update(r, a, b, k=3):
    """Heading change from 3 frames before a to 3 frames after b, and the speed rise in a..b+100 ms over the trough before it."""
    t, h, sp = r["t"], r["h"], r["speed"]
    ia, ib = int(np.searchsorted(t, a)), int(np.searchsorted(t, b))
    if ia < k or ib + k >= len(t):
        return np.nan, np.nan, np.nan
    hb, ha = h[ia - k:ia], h[ib:ib + k]
    dh = float(wrap180(cmean(ha) - cmean(hb))) if np.isfinite(hb).all() and np.isfinite(ha).all() else np.nan
    pk = np.nanmax(sp[ia:ib + 10]) if np.isfinite(sp[ia:ib + 10]).any() else np.nan
    return dh, pk, ia


rows, burst_rows, tail_only = [], [], {}
for m in METHODS:
    g = iv[iv.method == m]
    nb_list, n_tail_only, n_tail_only_rise, n_total = [], 0, 0, 0
    for pre, r in rec.items():
        sb = bouts[bouts.recording == pre].sort_values("t_start_s")
        tb = g[g.recording == pre].sort_values("t_start_s")
        starts = tb.t_start_s.to_numpy(); ends = tb.t_end_s.to_numpy()
        used = np.zeros(len(tb), dtype=bool)
        for b in sb.itertuples():
            inside = np.where((starts >= b.t_start_s - 0.05) & (starts <= b.t_end_s))[0]
            used[inside] = True
            nb_list.append(len(inside))
            if m == "full_t10" and len(inside) >= 2:
                for j in range(len(inside) - 1):
                    s1, e1, s2, e2 = starts[inside[j]], ends[inside[j]], starts[inside[j + 1]], ends[inside[j + 1]]
                    ia, ib = np.searchsorted(r["t"], e1), np.searchsorted(r["t"], s2)
                    ic = np.searchsorted(r["t"], e2) + 10
                    sp = r["speed"]
                    p1 = np.nanmax(sp[np.searchsorted(r["t"], s1):max(ia, 1) + 5]) if ia > 0 else np.nan
                    trough = np.nanmin(sp[ia:max(ib, ia + 1) + 3]) if np.isfinite(sp[ia:max(ib, ia + 1) + 3]).any() else np.nan
                    p2 = np.nanmax(sp[ib:ic]) if np.isfinite(sp[ib:ic]).any() else np.nan
                    dh2, _, _ = update(r, s2, e2)
                    burst_rows.append(dict(recording=pre, t_second=s2, gap_ms=1000 * (s2 - e1), peak1=p1, trough=trough, peak2=p2,
                                           rise=p2 - trough, dheading_second=dh2, bout_dur_ms=b.duration_ms))
        n_total += len(tb)
        n_tail_only += int((~used).sum())
        if m == "full_t10":
            for k_ in np.where(~used)[0]:
                a, bb = starts[k_], ends[k_]
                dh, pk, _ = update(r, a, bb)
                tail_only.setdefault("rows", []).append((pre, a, bb, dh, pk))
    nb = np.array(nb_list)
    rows.append(dict(method=m, speed_bouts=len(nb), with0=int((nb == 0).sum()), with1=int((nb == 1).sum()), with2=int((nb == 2).sum()),
                     with3plus=int((nb >= 3).sum()), bursts=n_total, bursts_no_speed_bout=n_tail_only))
S = pd.DataFrame(rows)
B = pd.DataFrame(burst_rows)
B.to_csv(doc_dir / "tail_bursts.csv", index=False, float_format="%.2f")
# all single-burst speed bouts: their heading change, to compare with second bursts
single = []
g = iv[iv.method == "full_t10"]
for pre, r in rec.items():
    tb = g[g.recording == pre]
    for b in bouts[bouts.recording == pre].itertuples():
        n_in = int(((tb.t_start_s >= b.t_start_s - 0.05) & (tb.t_start_s <= b.t_end_s)).sum())
        if n_in == 1 and np.isfinite(b.heading_change_deg):
            single.append(abs(b.heading_change_deg))
B["visible"] = B.rise >= RISE
vis = float(B.visible.mean()) if len(B) else np.nan
to = pd.DataFrame(tail_only.get("rows", []), columns=["rec", "a", "b", "dh", "pk"])
md = ["# Tail bursts inside speed-based bouts", "",
      "Tail bursts: Megabouts tail pipeline with threshold 10 (the setting that matched the speed-based bouts best), heading-only Megabouts bouts, and the SchulzeLab rule (copied from her notebook). "
      "A burst belongs to a speed-based bout if it starts inside it (50 ms of tolerance before the start).", "",
      "| method | speed-based bouts | with 0 bursts | with 1 | with 2 | with 3 or more | bursts | bursts outside any speed-based bout |", "|---|---:|---:|---:|---:|---:|---:|---:|"]
for s in S.itertuples():
    md.append(f"| {METHODS[s.method]} | {s.speed_bouts} | {s.with0} | {s.with1} | {s.with2} | {s.with3plus} | {s.bursts} | {s.bursts_no_speed_bout} |")
tw = S[S.method == "full_t10"].iloc[0]
md += ["", "## The second burst of a speed-based bout (Megabouts tail, threshold 10)", "",
       f"{len(B)} pairs of consecutive bursts inside one speed-based bout ({tw.with2 + tw.with3plus} bouts, {100 * (tw.with2 + tw.with3plus) / tw.speed_bouts:.0f} % of all).", "",
       f"- Gap between the end of the first burst and the start of the second: median {B.gap_ms.median():.0f} ms (25–75 %: {B.gap_ms.quantile(.25):.0f}–{B.gap_ms.quantile(.75):.0f}).",
       f"- Speed between the bursts: median trough {B.trough.median():.0f} mm/s, against a median peak of {B.peak1.median():.0f} mm/s of the first and {B.peak2.median():.0f} mm/s of the second burst.",
       f"- The second burst raises the speed by at least {RISE:.0f} mm/s over the trough in {100 * vis:.0f} % of the pairs (median rise {B.rise.median():.0f} mm/s). "
       "In the others the speed does not separate the two bursts.",
       f"- Heading change over the second burst alone: median |change| {B.dheading_second.abs().median():.1f}° (25–75 %: {B.dheading_second.abs().quantile(.25):.1f}–{B.dheading_second.abs().quantile(.75):.1f}°); "
       f"{100 * (B.dheading_second.abs() > 10).mean():.0f} % exceed 10°. Whole speed-based bouts with a single burst: median {np.median(single):.1f}°.",
       f"- Pairs where the speed does separate the bursts ({int(B.visible.sum())}): median |heading change| of the second burst {B[B.visible].dheading_second.abs().median():.1f}°; "
       f"where it does not ({int((~B.visible).sum())}): {B[~B.visible].dheading_second.abs().median():.1f}°.", "",
       "## Tail bursts without a speed-based bout", "",
       f"{len(to)} Megabouts tail bursts (threshold 10) start outside every speed-based bout. Their peak speed has a median of {to.pk.median():.0f} mm/s "
       f"(speed-based bouts: {bouts.peak_speed_mm_s.median():.0f} mm/s); the heading change has a median |change| of {to.dh.abs().median():.1f}°; "
       f"{100 * (to.pk > 20).mean():.0f} % reach 20 mm/s."]
(doc_dir / "tail_bursts.md").write_text("\n".join(md) + "\n", encoding="utf-8")
print("\n".join(md))

fig, ax = plt.subplots(1, 3, figsize=(13, 3.8))
for m, col in [("full_t10", BLUE), ("head", RED), ("rule", GREEN)]:
    s = S[S.method == m].iloc[0]
    ax[0].bar(np.arange(4) + {"full_t10": -.27, "head": 0, "rule": .27}[m], [s.with0, s.with1, s.with2, s.with3plus], .27, color=col, label=METHODS[m])
ax[0].set_xticks(range(4), ["0", "1", "2", "3+"]); ax[0].set(xlabel="bursts per speed-based bout", ylabel="speed-based bouts", yscale="log", title="Bursts inside a bout"); ax[0].set_ylim(0.7, 3e4); ax[0].legend(frameon=False, fontsize=8, loc="upper right")
ax[1].scatter(B.gap_ms, B.rise, s=5, color=BLUE, alpha=.4, lw=0); ax[1].axhline(RISE, color=RED, ls="--")
ax[1].set(xlabel="gap between the two bursts (ms)", ylabel="speed rise of the second burst (mm/s)", title="Does the speed show the second burst?", xlim=(0, 600))
ax[2].hist(B.dheading_second.clip(-90, 90), np.linspace(-90, 90, 37), color=BLUE); ax[2].set(xlabel="heading change over the second burst (°)", ylabel="pairs", title="Does it turn the fish?")
fig.tight_layout(); fig.savefig(doc_dir / "tail_bursts.png", dpi=130)
