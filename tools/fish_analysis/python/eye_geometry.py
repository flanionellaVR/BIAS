"""Can the distance between the eyes (and body length) serve as a proxy for roll, pitch or height?

usage: pixi run python eye_geometry.py <fish_analysis_out2> <doc_dir>

From above, the projected distance between the eyes is D*cos(roll) and the projected length of the body D*cos(pitch):
both fall with the square of a small angle and carry no sign. Perspective makes the whole fish larger when it is closer to the camera.
There is no ground truth for roll, pitch or height in these recordings, so this only shows how much the quantities vary,
how large the measurement noise is, and whether they behave as a roll / pitch / height proxy would.
The swim bladder is not tracked, so the eyes-to-bladder distance does not exist yet.
Writes eye_geometry.md and eye_geometry.png into <doc_dir>.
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
rows = []
for fp in sorted(out_dir.glob("*_frames.csv")):
    pre = fp.name[: -len("_frames.csv")]
    info = {l.split()[0]: l.split()[1:] for l in (out_dir / f"{pre}_info.txt").read_text().splitlines() if l.split()}
    mm = float(info["mm_per_px"][0])
    df = pd.read_csv(fp)
    if len(df) < 500 or (df.found == 1).mean() < 0.5:
        continue
    t = df.t.to_numpy(); found = df.found.to_numpy() == 1
    x = pd.Series(np.where(found, df.cx_px * mm, np.nan)).rolling(5, center=True, min_periods=5).mean().to_numpy()
    y = pd.Series(np.where(found, -df.cy_px * mm, np.nan)).rolling(5, center=True, min_periods=5).mean().to_numpy()
    speed = np.full(len(t), np.nan); speed[1:-1] = np.hypot(x[2:] - x[:-2], y[2:] - y[:-2]) / (t[2:] - t[:-2])
    h = np.unwrap(np.radians(np.where(found, df.heading_deg, np.nan)))
    angvel = np.full(len(t), np.nan); angvel[1:-1] = np.degrees((h[2:] - h[:-2]) / (t[2:] - t[:-2]))
    eyes = (df.eyes_seen.to_numpy() == 1) & (df.eyes_ok.to_numpy() == 1)
    ed = np.where(eyes, df.eye_dist_px, np.nan)
    bl = np.where(df.body_ok.to_numpy() == 1, df.body_len_px, np.nan)
    d = pd.DataFrame(dict(rec=pre, t=t, speed=speed, angvel=angvel, eye_dist=ed, body_len=bl, ea=np.where(eyes, df.eye_area_px, np.nan),
                          eyeL=np.where(eyes, df.eye_left_deg, np.nan), eyeR=np.where(eyes, df.eye_right_deg, np.nan),
                          tail=np.where(df.body_ok == 1, df.tail_angle_deg, np.nan), cx=df.cx_px * mm, cy=df.cy_px * mm, a=df.a_px, b=df.b_px))
    for c in ["eye_dist", "body_len", "ea"]:                      # per recording relative to its median at rest
        rest = d[(d.speed < 5)][c].median()
        d[c + "_rel"] = d[c] / rest
    rows.append(d)
A = pd.concat(rows, ignore_index=True)
A = A[np.isfinite(A.speed)]
E = A.dropna(subset=["eye_dist"])
rest = E[E.speed < 5]
step = E.groupby("rec").eye_dist.apply(lambda s: s.diff().abs().median())
md = ["# Eye distance and body length as a roll, pitch or height proxy", "",
      f"{A.rec.nunique()} recordings, {len(E)} frames with both eyes seen.", "",
      "## How large is the signal compared with the noise?", "",
      f"- Eye distance at rest: median {rest.eye_dist.median():.2f} px, 5–95 % range {rest.eye_dist.quantile(.05):.2f}–{rest.eye_dist.quantile(.95):.2f} px "
      f"(relative to the recording's rest median: {rest.eye_dist_rel.quantile(.05):.2f}–{rest.eye_dist_rel.quantile(.95):.2f}).",
      f"- Frame-to-frame change of the eye distance at rest (median over recordings): {step.median():.2f} px.",
      f"- Roll turns the eye axis out of the image plane: the projected distance falls by 1 − cos(roll) = {100 * (1 - np.cos(np.radians(10))):.1f} % at 10°, "
      f"{100 * (1 - np.cos(np.radians(20))):.1f} % at 20°, {100 * (1 - np.cos(np.radians(30))):.1f} % at 30°, and has the same value for left and right. "
      f"At {rest.eye_dist.median():.1f} px that is {rest.eye_dist.median() * (1 - np.cos(np.radians(20))):.2f} px at 20° of roll, against the pixel grid and the noise above.", "",
      "## Does it change when a roll or pitch is plausible?", "",
      "Relative eye distance and relative body length by angular speed of the heading and by swimming speed (medians, interquartile range).", "",
      "| condition | frames | eye distance | body length | eye area |", "|---|---:|---:|---:|---:|"]
conds = [("rest (< 5 mm/s)", E.speed < 5), ("slow (5–20 mm/s)", (E.speed >= 5) & (E.speed < 20)), ("swimming (20–50 mm/s)", (E.speed >= 20) & (E.speed < 50)),
         ("fast (> 50 mm/s)", E.speed >= 50), ("fast turn (|ang. vel.| > 500°/s)", E.angvel.abs() > 500), ("very fast turn (> 1500°/s)", E.angvel.abs() > 1500)]
for n, m in conds:
    g = E[m]
    f = lambda c: f"{g[c].median():.3f} ({g[c].quantile(.25):.3f}–{g[c].quantile(.75):.3f})"
    md.append(f"| {n} | {len(g)} | {f('eye_dist_rel')} | {f('body_len_rel')} | {f('ea_rel')} |")
# left against right turns: roll would be sign-dependent in the asymmetry of the eyes, not in the distance
L, Rr = E[E.angvel > 500], E[E.angvel < -500]
md += ["", f"Left turns (> +500°/s, {len(L)} frames) against right turns ({len(Rr)}): median relative eye distance {L.eye_dist_rel.median():.3f} against {Rr.eye_dist_rel.median():.3f}. "
       "A roll proxy with a sign would need a left–right asymmetry that the distance alone cannot give.", "",
       "## Do eye distance and body length move together?", ""]
B = E.dropna(subset=["body_len_rel"])
c_all = B[["eye_dist_rel", "body_len_rel"]].corr(method="spearman").iloc[0, 1]
c_rest = B[B.speed < 5][["eye_dist_rel", "body_len_rel"]].corr(method="spearman").iloc[0, 1]
c_sp_e = E[["speed", "eye_dist_rel"]].corr(method="spearman").iloc[0, 1]
c_sp_b = B[["speed", "body_len_rel"]].corr(method="spearman").iloc[0, 1]
c_tail = E[["tail", "eye_dist_rel"]].assign(tail=lambda d: d["tail"].abs()).corr(method="spearman").iloc[0, 1]
r = np.hypot(E.cx, E.cy)
c_pos = E.assign(r=r)[["r", "eye_dist_rel"]].corr(method="spearman").iloc[0, 1]
md += [f"- Spearman correlation of relative eye distance with relative body length: {c_all:.2f} (at rest only: {c_rest:.2f}).",
       f"- With swimming speed: eye distance {c_sp_e:.2f}, body length {c_sp_b:.2f}. With |tail angle|: eye distance {c_tail:.2f}.",
       f"- With the distance from the tank centre (perspective, if the camera is not telecentric): {c_pos:.2f}.", ""]
(doc_dir / "eye_geometry.md").write_text("\n".join(md) + "\n", encoding="utf-8")
print("\n".join(md))

fig, ax = plt.subplots(1, 3, figsize=(13, 3.8))
ax[0].hist(rest.eye_dist, 60, color=BLUE); ax[0].set(xlabel="eye distance at rest (px)", ylabel="frames", title="Eye distance at rest")
names = [n for n, _ in conds]
ax[1].boxplot([E[m].eye_dist_rel.dropna() for _, m in conds], tick_labels=["rest", "slow", "swim", "fast", "turn\n>500", "turn\n>1500"], showfliers=False)
ax[1].axhline(1, color=GREY, lw=.6); ax[1].set(ylabel="eye distance / rest median", title="By condition")
ax[2].hexbin(B.body_len_rel, B.eye_dist_rel, gridsize=50, bins="log", cmap="Blues", extent=(0.6, 1.4, 0.6, 1.4))
ax[2].set(xlabel="body length / rest median", ylabel="eye distance / rest median", title=f"Together? Spearman {c_all:.2f}")
fig.tight_layout(); fig.savefig(doc_dir / "eye_geometry.png", dpi=130)
