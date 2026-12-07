"""Fish size (length, width) and its change over time, and the effect of motion blur.

usage: pixi run python fish_size.py <fish_analysis_out> <doc_dir>
Reads <prefix>_frames.csv / <prefix>_info.txt, writes fish_size.md, fish_size.csv and charts.
"""
import sys
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

out_dir, doc_dir = Path(sys.argv[1]), Path(sys.argv[2])
BLUE, RED = "#2c7bb6", "#d7191c"
rows, allf = [], []
for fp in sorted(out_dir.glob("*_frames.csv")):
    pre = fp.name[:-len("_frames.csv")]
    info = {l.split()[0]: l.split()[1:] for l in (out_dir / f"{pre}_info.txt").read_text().splitlines() if l.split()}
    mm = float(info["mm_per_px"][0])
    df = pd.read_csv(fp)
    if len(df) < 200 or (df.found == 1).mean() < 0.5:
        continue
    f = df[df.found == 1].copy()
    f["rec"] = pre
    f["start_min"] = (int(pre[:2]) - 15) * 60 + int(pre[3:5]) + int(pre[6:8]) / 60
    f["ell_len"] = 2 * f.a_px * mm
    f["ell_wid"] = 2 * f.b_px * mm
    f["area"] = f.area_px * mm * mm
    f["midline"] = np.where(f.body_ok == 1, f.body_len_px * mm, np.nan)
    # speed of the ellipse centre from a 3-frame central difference, gaps excluded
    x, y, t = f.cx_px.to_numpy() * mm, f.cy_px.to_numpy() * mm, f.t.to_numpy()
    fr = f.frame.to_numpy()
    v = np.full(len(f), np.nan)
    ok = (fr[2:] - fr[:-2]) == 2
    v[1:-1][ok] = np.hypot(x[2:] - x[:-2], y[2:] - y[:-2])[ok] / (t[2:] - t[:-2])[ok]
    f["speed"] = v
    f["mm_per_px"] = mm
    allf.append(f)
    rows.append(dict(rec=pre, start_min=f.start_min.iloc[0], frames=len(f),
                     midline_mm=f.midline.median(), ell_len_mm=f.ell_len.median(), ell_wid_mm=f.ell_wid.median(),
                     area_mm2=f.area.median(), midline_iqr=f.midline.quantile(.75) - f.midline.quantile(.25)))
R = pd.DataFrame(rows)
F = pd.concat(allf, ignore_index=True)
R.to_csv(doc_dir / "fish_size.csv", index=False, float_format="%.3f")

def q(s, p): return s.quantile(p)
def line(name, s):
    return f"| {name} | {q(s,.5):.2f} | {q(s,.05):.2f}–{q(s,.95):.2f} | {s.std():.2f} |"
rest = F[F.speed < 5]; swim = F[F.speed > 30]
md = ["# Fish size and motion blur", "", f"{len(R)} recordings, {len(F)} frames with the fish found.", "",
      "## Size", "", "| measure (all frames) | median (mm) | 5–95 % | SD |", "|---|---:|---:|---:|",
      line("midline length (head to tail tip)", F.midline), line("ellipse length (2a)", F.ell_len),
      line("ellipse width (2b)", F.ell_wid), line("area (mm²)", F.area), "",
      "Resting (< 5 mm/s) against swimming (> 30 mm/s):", "", "| | resting | swimming |", "|---|---:|---:|"]
for n, c in [("midline length (mm)", "midline"), ("ellipse length (mm)", "ell_len"), ("ellipse width (mm)", "ell_wid"), ("area (mm²)", "area")]:
    md.append(f"| {n} | {rest[c].median():.2f} | {swim[c].median():.2f} |")
md += ["", "## Per recording (medians)", "", "| recording | min after 15:00 | midline (mm) | ellipse length | ellipse width | area (mm²) |", "|---|---:|---:|---:|---:|---:|"]
for _, r in R.iterrows():
    md.append(f"| {r.rec} | {r.start_min:.0f} | {r.midline_mm:.2f} | {r.ell_len_mm:.2f} | {r.ell_wid_mm:.2f} | {r.area_mm2:.1f} |")
from scipy.stats import spearmanr
md += ["", "Trend over the afternoon (Spearman, recordings):", ""]
for n, c in [("midline", "midline_mm"), ("ellipse length", "ell_len_mm"), ("ellipse width", "ell_wid_mm"), ("area", "area_mm2")]:
    rr, p = spearmanr(R.start_min, R[c]); md.append(f"- {n}: r = {rr:.2f}, p = {p:.3f}")

# change within a recording: 1-minute medians
F["minute"] = (F.t // 60).astype(int)
M = F.groupby(["rec", "minute"]).agg(midline=("midline", "median"), wid=("ell_wid", "median"), n=("t", "size")).reset_index()
M = M[M.n > 2000]
md += ["", f"Within a recording, the 1-minute median midline length varies by an SD of {M.groupby('rec').midline.std().median():.2f} mm "
       f"and the width by {M.groupby('rec').wid.std().median():.2f} mm (median over recordings)."]

# motion blur: everything against speed
bins = [0, 2, 5, 10, 20, 40, 60, 80, 120, 1e9]
F["sb"] = pd.cut(F.speed, bins)
F["px_per_frame"] = F.speed / F.mm_per_px / 93.0
G = F.groupby("sb", observed=True).agg(frames=("t", "size"), shift_px=("px_per_frame", "median"), midline=("midline", "median"),
    ell_len=("ell_len", "median"), ell_wid=("ell_wid", "median"), area=("area", "median"), lik=("likelihood", "median"),
    lik_fish=("lfish", "median"), eyes=("eyes_seen", "mean"), body_ok=("body_ok", "mean"))
G.to_csv(doc_dir / "fish_size_by_speed.csv", float_format="%.3f")
md += ["", "## Motion blur: tracking against speed", "",
       "Speed is that of the ellipse centre. 'Shift' is the distance it moves in one frame (93 frames/s), in px (1 px = 0.136 mm); the blur within the exposure is at most this much.", "",
       "| speed (mm/s) | frames | shift (px/frame) | ellipse length (mm) | ellipse width (mm) | midline (mm) | area (mm²) | likelihood | eyes seen | tail/body measured |", "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|"]
for k, r in G.iterrows():
    md.append(f"| {k.left:g}–{'' if k.right > 1e8 else format(k.right, 'g')} | {int(r.frames)} | {r.shift_px:.1f} | {r.ell_len:.2f} | {r.ell_wid:.2f} | {r.midline:.2f} | {r.area:.1f} | {r.lik:.2f} | {100*r.eyes:.0f} % | {100*r.body_ok:.0f} % |")
# lost fish near fast frames: found fraction by speed measured over all frames incl. not found
(doc_dir / "fish_size.md").write_text("\n".join(md) + "\n", encoding="utf-8")

fig, ax = plt.subplots(1, 3, figsize=(12, 3.4))
ax[0].hist(F.midline.dropna(), 80, color=BLUE); ax[0].set(title="Midline length", xlabel="mm")
ax[1].hist(F.ell_wid, 80, color=RED); ax[1].set(title="Ellipse width", xlabel="mm")
ax[2].scatter(R.start_min, R.midline_mm, color=BLUE, label="midline length"); ax[2].scatter(R.start_min, R.ell_wid_mm * 4, color=RED, label="ellipse width × 4")
ax[2].set(title="Per recording", xlabel="minutes after 15:00", ylabel="mm"); ax[2].legend(frameon=False)
fig.tight_layout(); fig.savefig(doc_dir / "fish_size.png", dpi=130)
fig, ax = plt.subplots(1, 3, figsize=(12, 3.4)); xs = np.arange(len(G)); lab = [f"{k.left:g}" for k in G.index]
for a, c, col, t in [(ax[0], "ell_len", BLUE, "Ellipse length (mm)"), (ax[1], "ell_wid", RED, "Ellipse width (mm)")]:
    a.plot(xs, G[c], "o-", color=col); a.set(title=t, xlabel="speed (mm/s, lower bin edge)"); a.set_xticks(xs, lab)
ax[2].plot(xs, G.eyes * 100, "o-", color=BLUE, label="eyes seen (%)"); ax[2].plot(xs, G.body_ok * 100, "s-", color=RED, label="body measured (%)")
ax[2].set(title="Tracking detail against speed", xlabel="speed (mm/s, lower bin edge)"); ax[2].set_xticks(xs, lab); ax[2].legend(frameon=False)
fig.tight_layout(); fig.savefig(doc_dir / "fish_size_by_speed.png", dpi=130)
print("\n".join(md))
