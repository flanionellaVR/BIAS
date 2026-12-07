"""Does the heading point the way the fish swims? How often does it flip by 180 degrees?

usage: pixi run python fish_heading.py <fish_analysis_out2> <doc_dir>

Needs the frames tables written by the current fish_measure (columns wc_along_px, wc_across_px).
Three heading cues are compared with the swimming direction (the velocity of the ellipse centre)
in frames where the fish swims fast:
  current   heading_deg, the tracker's heading (head end from the eyes, the learned fish mask and the shape)
  eyes      the vector from the ellipse centre to the midpoint of the eyes (only frames where the eyes are seen)
  centroid  the axis of the tracker with its head end taken from the intensity-weighted centroid of the body:
            the vector from the ellipse centre to the weighted centroid (along: positive towards the tracker's head)
Writes fish_heading.md, fish_heading.csv and charts into <doc_dir>.
"""
import sys
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

out_dir, doc_dir = Path(sys.argv[1]), Path(sys.argv[2])
BLUE, RED, GREY = "#2c7bb6", "#d7191c", "#999999"
FAST = 20.0          # mm/s: swimming fast enough that the direction of motion is clear
SMOOTH = 5           # frames, centred mean of the position
WC_MIN = 0.5         # px: the weighted centroid must be this far from the ellipse centre to be trusted


def wrap180(d):
    return (np.asarray(d) + 180.0) % 360.0 - 180.0


def prep(fp):
    pre = fp.name[: -len("_frames.csv")]
    info = {l.split()[0]: l.split()[1:] for l in (out_dir / f"{pre}_info.txt").read_text().splitlines() if l.split()}
    mm = float(info["mm_per_px"][0])
    df = pd.read_csv(fp)
    if len(df) < 200 or (df.found == 1).mean() < 0.5 or "wc_along_px" not in df:
        return None
    t = df.t.to_numpy()
    found = df.found.to_numpy() == 1
    x = np.where(found, df.cx_px * mm, np.nan)
    y = np.where(found, -df.cy_px * mm, np.nan)  # y up
    xs = pd.Series(x).rolling(SMOOTH, center=True, min_periods=SMOOTH).mean().to_numpy()
    ys = pd.Series(y).rolling(SMOOTH, center=True, min_periods=SMOOTH).mean().to_numpy()
    vx = np.full(len(df), np.nan); vy = vx.copy()
    dt = t[2:] - t[:-2]
    vx[1:-1] = (xs[2:] - xs[:-2]) / dt
    vy[1:-1] = (ys[2:] - ys[:-2]) / dt
    speed = np.hypot(vx, vy)
    move = np.degrees(np.arctan2(vy, vx))
    h = df.heading_deg.to_numpy()                       # y up, counter-clockwise
    along, across = df.wc_along_px.to_numpy(), df.wc_across_px.to_numpy()
    # the eyes' vector from the ellipse centre, y up
    ex = (df.x_px - df.cx_px).to_numpy()
    ey = -(df.y_px - df.cy_px).to_numpy()
    eyes_dir = np.degrees(np.arctan2(ey, ex))
    eyes_ok = (df.eyes_seen.to_numpy() == 1) & (np.hypot(ex, ey) > 1.0)
    # weighted centroid: axis from the tracker, head end from the sign of 'along'
    wc_dir = h + np.degrees(np.arctan2(across, along)) * 0 + np.where(along >= 0, 0.0, 180.0)
    wc_full = h + np.degrees(np.arctan2(across, along))          # the full vector, also its sideways part
    wc_conf = np.where(np.abs(along) >= WC_MIN, wc_dir, h)       # flips only if clearly on the other side
    return dict(pre=pre, t=t, speed=speed, move=move, h=h, eyes=eyes_dir, eyes_ok=eyes_ok, wc=wc_dir, wc_full=wc_full,
                wc_conf=wc_conf, along=along, found=found)


recs = [r for r in (prep(fp) for fp in sorted(out_dir.glob("*_frames.csv"))) if r]
bouts = pd.read_csv(doc_dir / "bouts.csv")

# ---- 1. frames: cue against the swimming direction ----
cues = [("current", "h"), ("eyes", "eyes"), ("centroid", "wc"), ("centroid, trusted", "wc_conf"), ("centroid, full vector", "wc_full")]
diffs = {n: [] for n, _ in cues}
rows = []
for r in recs:
    fast = np.isfinite(r["speed"]) & (r["speed"] > FAST) & r["found"]
    for n, k in cues:
        m = fast & np.isfinite(r[k])
        if k == "eyes":
            m &= r["eyes_ok"]
        d = wrap180(r[k] - r["move"])[m]
        diffs[n].append(d)
        rows.append(dict(rec=r["pre"], cue=n, frames=int(m.sum()), opposite=float(np.mean(np.abs(d) > 90)) if m.sum() else np.nan,
                         median_abs_dev=float(np.median(np.abs(d))) if m.sum() else np.nan))
R = pd.DataFrame(rows)
R.to_csv(doc_dir / "fish_heading.csv", index=False, float_format="%.4f")
D = {n: np.concatenate(v) for n, v in diffs.items()}

# the same frames for every cue (the eyes are not always seen): current against the others
common_rows = []
for r in recs:
    fast = np.isfinite(r["speed"]) & (r["speed"] > FAST) & r["found"] & r["eyes_ok"]
    for n, k in cues:
        d = wrap180(r[k] - r["move"])[fast & np.isfinite(r[k])]
        common_rows.append((n, d))
C = {n: np.concatenate([d for nn, d in common_rows if nn == n]) for n, _ in cues}

# ---- 2. agreement between cues, and who is right where they disagree ----
dis_cur_wc_opposite, dis_wc_right, dis_cur_right, n_dis = 0, 0, 0, 0
n_all = 0
for r in recs:
    fast = np.isfinite(r["speed"]) & (r["speed"] > FAST) & r["found"] & np.isfinite(r["wc"])
    n_all += int(fast.sum())
    dcw = np.abs(wrap180(r["wc"] - r["h"]))[fast] > 90          # the cues point opposite ways
    dc = np.abs(wrap180(r["h"] - r["move"]))[fast] > 90
    dw = np.abs(wrap180(r["wc"] - r["move"]))[fast] > 90
    n_dis += int(dcw.sum())
    dis_wc_right += int((dcw & dc & ~dw).sum())
    dis_cur_right += int((dcw & ~dc & dw).sum())

# ---- 3. heading flips from one frame to the next ----
flip_rows = []
for r in recs:
    for n, k in [("current", "h"), ("centroid", "wc"), ("centroid, trusted", "wc_conf")]:
        h = r[k]
        dh = np.abs(wrap180(np.diff(h)))
        ok = np.isfinite(dh) & r["found"][1:] & r["found"][:-1]
        sp = np.maximum(np.nan_to_num(r["speed"][1:]), np.nan_to_num(r["speed"][:-1]))
        flip = ok & (dh > 135)
        flip_rows.append(dict(rec=r["pre"], cue=n, flips=int(flip.sum()), minutes=float(ok.sum() / 93 / 60),
                              flips_fast=int((flip & (sp > FAST)).sum()), flips_rest=int((flip & (sp < 5)).sum())))
F = pd.DataFrame(flip_rows).groupby("cue").sum(numeric_only=True)
F["per_min"] = F.flips / F.minutes

# ---- 4. bouts: the heading change per bout with each cue ----
def bout_change(h, t, a, b, k=3):
    ia = np.searchsorted(t, a); ib = np.searchsorted(t, b)
    if ia < k or ib + k >= len(t):
        return np.nan
    before, after = h[ia - k:ia], h[ib:ib + k]
    if not (np.isfinite(before).all() and np.isfinite(after).all()):
        return np.nan
    cb = np.degrees(np.angle(np.mean(np.exp(1j * np.radians(before)))))
    ca = np.degrees(np.angle(np.mean(np.exp(1j * np.radians(after)))))
    return float(wrap180(ca - cb))

B = []
byrec = {r["pre"]: r for r in recs}
for _, b in bouts.iterrows():
    r = byrec.get(b.recording)
    if r is None:
        continue
    B.append(dict(rec=b.recording, t0=b.t_start_s, t1=b.t_end_s, ours=b.heading_change_deg,
                  cur=bout_change(r["h"], r["t"], b.t_start_s, b.t_end_s),
                  wc=bout_change(r["wc"], r["t"], b.t_start_s, b.t_end_s),
                  wc_conf=bout_change(r["wc_conf"], r["t"], b.t_start_s, b.t_end_s)))
B = pd.DataFrame(B).dropna(subset=["cur", "wc", "wc_conf"])
B.to_csv(doc_dir / "fish_heading_bouts.csv", index=False, float_format="%.2f")
big = B.cur.abs() > 90
# bouts with a big turn: does a heading flip explain it? (a frame-to-frame jump of > 135 deg inside the bout)
def has_flip(row):
    r = byrec[row.rec]; h = r["h"]; t = r["t"]
    ia, ib = np.searchsorted(t, row.t0) - 3, np.searchsorted(t, row.t1) + 3
    seg = h[max(ia, 0):ib]
    dh = np.abs(wrap180(np.diff(seg)))
    return bool(np.nanmax(dh) > 135) if np.isfinite(dh).any() else False
B["flip_inside"] = [has_flip(row) for row in B.itertuples()]

# ---- report ----
md = ["# Heading: agreement with the swimming direction and 180° flips", "",
      f"{len(recs)} recordings, re-tracked with the current `fish_measure`. Swimming direction = velocity of the ellipse centre (5-frame mean). "
      f"Frames with a speed above {FAST:.0f} mm/s only: the fish swims forward there, so a heading that points more than 90° away from the velocity is wrong.", "",
      "## Frames where the fish swims fast", "",
      "| heading cue | frames | pointing opposite (> 90°) | median deviation |", "|---|---:|---:|---:|"]
for n, _ in cues:
    d = D[n]
    md.append(f"| {n} | {len(d)} | {100*np.mean(np.abs(d)>90):.2f} % | {np.median(np.abs(d)):.1f}° |")
md += ["", f"The same frames for every cue (only frames with the eyes seen, {len(C['eyes'])} frames):", "",
       "| heading cue | pointing opposite (> 90°) | median deviation |", "|---|---:|---:|"]
for n, _ in cues:
    d = C[n]; md.append(f"| {n} | {100*np.mean(np.abs(d)>90):.2f} % | {np.median(np.abs(d)):.1f}° |")
md += ["", "## Where the current heading and the weighted centroid disagree", "",
       f"- Of {n_all} fast frames, the two cues point in opposite directions in {n_dis} ({100*n_dis/max(n_all,1):.2f} %).",
       f"- In those frames the weighted centroid agrees with the swimming direction in {dis_wc_right} ({100*dis_wc_right/max(n_dis,1):.0f} %), "
       f"the current heading in {dis_cur_right} ({100*dis_cur_right/max(n_dis,1):.0f} %).", "",
       "## Flips from one frame to the next (heading jumps by more than 135°)", "",
       "| heading cue | flips | per minute | at > 20 mm/s | at rest (< 5 mm/s) |", "|---|---:|---:|---:|---:|"]
for n, r in F.iterrows():
    md.append(f"| {n} | {int(r.flips)} | {r.per_min:.2f} | {int(r.flips_fast)} | {int(r.flips_rest)} |")
md += ["", "## Turns above 90° per bout", "",
       f"{len(B)} bouts. Heading change from the mean of 3 frames before the bout to the mean of 3 frames after it.", "",
       "| cue | bouts with a change > 90° | share |", "|---|---:|---:|"]
for n, k in [("current", "cur"), ("centroid", "wc"), ("centroid, trusted", "wc_conf")]:
    c = int((B[k].abs() > 90).sum()); md.append(f"| {n} | {c} | {100*c/len(B):.1f} % |")
nbig = int(big.sum()); nflip = int((big & B.flip_inside).sum())
resolved = int((big & (B.wc_conf.abs() < 60)).sum())
md += ["", f"- Of the {nbig} bouts with a current heading change above 90°, {nflip} ({100*nflip/max(nbig,1):.0f} %) contain a one-frame heading jump of more than 135°.",
       f"- {resolved} ({100*resolved/max(nbig,1):.0f} %) have a change below 60° with the trusted centroid heading."]
(doc_dir / "fish_heading.md").write_text("\n".join(md) + "\n", encoding="utf-8")
print("\n".join(md))

# ---- charts ----
fig, ax = plt.subplots(1, 3, figsize=(13, 3.6))
bins = np.linspace(-180, 180, 73)
for n, col in [("current", BLUE), ("centroid", RED)]:
    ax[0].hist(D[n], bins, histtype="step", color=col, lw=1.6, label=n, density=True)
ax[0].set(yscale="log", xlabel="heading minus swimming direction (°)", ylabel="density", title="Fast frames (> 20 mm/s)")
ax[0].legend(frameon=False)
names = [n for n, _ in cues]
vals = [100 * np.mean(np.abs(D[n]) > 90) for n in names]
ax[1].barh(names, vals, color=[BLUE, GREY, RED, RED, GREY]); ax[1].invert_yaxis()
ax[1].set(xlabel="frames pointing opposite to the motion (%)", title="Share pointing backwards")
for i, v in enumerate(vals):
    ax[1].text(v, i, f" {v:.2f}", va="center", fontsize=8)
ax[2].scatter(B.cur, B.wc_conf, s=4, alpha=0.35, color=BLUE)
ax[2].axhline(0, color=GREY, lw=.5); ax[2].axvline(0, color=GREY, lw=.5)
ax[2].set(xlabel="heading change per bout, current (°)", ylabel="trusted centroid (°)", title="Heading change per bout")
fig.tight_layout(); fig.savefig(doc_dir / "fish_heading.png", dpi=130)
