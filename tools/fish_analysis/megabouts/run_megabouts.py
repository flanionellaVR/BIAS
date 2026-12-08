"""Megabouts and a simple tail rule on the Danionella recordings, compared with the speed-based bouts.

usage: pixi run python run_megabouts.py <fish_analysis_out2> <doc_dir>

Input: <prefix>_frames.csv of the current fish_measure (ellipse centre, heading, 15 midline segment angles).
Three bout detections are compared with the speed-based bouts of doc/fish_behavior/bouts.csv:
  full     Megabouts FullTrackingPipeline: head position and yaw, 15 tail segment angles (resampled to 10 by Megabouts)
  head     Megabouts HeadTrackingPipeline: head position and yaw only
  rule     the hysteresis rule of SchulzeLab (ls_rule.py, copied from her notebook) on the tail angle (head direction minus
           tail-end direction); rule_tip: the same on the angle of the last midline segment against the heading
Writes megabouts.md, megabouts_*.csv and charts into <doc_dir>.
"""
import sys
import warnings
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from megabouts.tracking_data import TrackingConfig, FullTrackingData, HeadTrackingData
from megabouts.pipeline import FullTrackingPipeline, HeadTrackingPipeline
from megabouts.config.segmentation_config import TailSegmentationConfig
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ls_rule import rule_bouts

warnings.filterwarnings("ignore")
out_dir, doc_dir = Path(sys.argv[1]), Path(sys.argv[2])
FPS = 93
BLUE, RED, GREY, GREEN = "#2c7bb6", "#d7191c", "#999999", "#1a9641"
SEG_COLS = [f"seg{k}_deg" for k in range(15)]


def load(fp):
    pre = fp.name[: -len("_frames.csv")]
    info = {l.split()[0]: l.split()[1:] for l in (out_dir / f"{pre}_info.txt").read_text().splitlines() if l.split()}
    mm = float(info["mm_per_px"][0])
    df = pd.read_csv(fp)
    if len(df) < 500 or (df.found == 1).mean() < 0.5 or "seg0_deg" not in df:
        return None
    found = df.found.to_numpy() == 1
    body = df.body_ok.to_numpy() == 1
    x = np.where(found, df.cx_px * mm, np.nan)
    y = np.where(found, -df.cy_px * mm, np.nan)
    yaw = np.where(found, np.radians(df.heading_deg), np.nan)
    tail = np.radians(df[SEG_COLS].to_numpy(dtype=float))
    tail[~(found & body)] = np.nan
    return dict(pre=pre, t=df.t.to_numpy(), x=x, y=y, yaw=yaw, tail=tail, tail_sum=np.where(found & body, df.tail_angle_deg, np.nan))


def segs_to_time(onset, offset, t):
    onset = np.clip(onset, 0, len(t) - 1); offset = np.clip(offset, 0, len(t) - 1)
    return np.column_stack([t[onset], t[offset]])


def overlap(ours, other):
    """For each interval of `ours`, the index of the first overlapping interval of `other` (or -1)."""
    idx = np.full(len(ours), -1)
    for i, (a, b) in enumerate(ours):
        m = np.where((other[:, 0] <= b) & (other[:, 1] >= a))[0]
        if len(m):
            idx[i] = m[np.argmax(np.minimum(other[m, 1], b) - np.maximum(other[m, 0], a))]
    return idx


recs = [r for r in (load(fp) for fp in sorted(out_dir.glob("*_frames.csv"))) if r]
ours_all = pd.read_csv(doc_dir / "bouts.csv")
THRESHOLDS = [10, 20, 40]   # tail speed thresholds tried besides the default 100 (zebrafish)
results = {"full": {}, **{f"full_t{t}": {} for t in THRESHOLDS}, "head": {}, "rule": {}, "rule_tip": {}}
labels = {}
vigor_rows = []
print(len(recs), "recordings")
for r in recs:
    pre = r["pre"]
    cfg_full = TrackingConfig(fps=FPS, tracking="full_tracking")
    cfg_head = TrackingConfig(fps=FPS, tracking="head_tracking")
    # Megabouts wants no NaN at the start and end; it interpolates gaps up to 100 ms itself
    full_td = FullTrackingData.from_posture(head_x=r["x"], head_y=r["y"], head_yaw=r["yaw"], tail_angle=r["tail"])
    head_td = HeadTrackingData.from_posture(head_x=r["x"], head_y=r["y"], head_yaw=r["yaw"])
    try:
        ethogram, bouts, segs, tail, traj = FullTrackingPipeline(cfg_full).run(full_td)
        results["full"][pre] = dict(iv=segs_to_time(segs.onset, segs.offset, r["t"]), cat=np.asarray(bouts.category),
                                    sign=np.asarray(bouts.sign), sub=np.asarray(bouts.subcategory),
                                    vigor=np.asarray(tail.vigor), n=len(segs.onset))
    except Exception as e:  # keep going, report
        print(pre, "full failed:", repr(e)[:200]); results["full"][pre] = None
    for thr in THRESHOLDS:
        try:
            pl = FullTrackingPipeline(cfg_full)
            pl.segmentation_cfg = TailSegmentationConfig(fps=FPS, threshold=thr)
            ethogram, bouts, segs, tail, traj = pl.run(full_td)
            results[f"full_t{thr}"][pre] = dict(iv=segs_to_time(segs.onset, segs.offset, r["t"]), cat=np.asarray(bouts.category),
                                                sign=np.asarray(bouts.sign), sub=np.asarray(bouts.subcategory), n=len(segs.onset))
        except Exception as e:
            print(pre, thr, "failed:", repr(e)[:200]); results[f"full_t{thr}"][pre] = None
    try:
        ethogram, bouts, segs, traj = HeadTrackingPipeline(cfg_head).run(head_td)
        results["head"][pre] = dict(iv=segs_to_time(segs.onset, segs.offset, r["t"]), cat=np.asarray(bouts.category),
                                    sign=np.asarray(bouts.sign), n=len(segs.onset))
    except Exception as e:
        print(pre, "head failed:", repr(e)[:200]); results["head"][pre] = None
    for key, ang in [("rule", r["tail_sum"]), ("rule_tip", np.degrees(r["tail"][:, 14]))]:
        rb = rule_bouts(ang, FPS)
        results[key][pre] = dict(iv=segs_to_time(rb[:, 0], rb[:, 1], r["t"]) if len(rb) else np.zeros((0, 2)), n=len(rb))
    print(pre, {k: (v[pre]["n"] if v[pre] else None) for k, v in results.items()}, "ours", int((ours_all.recording == pre).sum()))

# every detected interval of every method, for the follow-up analyses (megabouts_intervals.csv)
iv_rows = []
for method, per_rec in results.items():
    for pre, res in per_rec.items():
        if res is None:
            continue
        for k, (a, b) in enumerate(res["iv"]):
            iv_rows.append(dict(method=method, recording=pre, t_start_s=a, t_end_s=b,
                                sign=int(res["sign"][k]) if "sign" in res else 0))
pd.DataFrame(iv_rows).to_csv(doc_dir / "megabouts_intervals.csv", index=False, float_format="%.4f")

# ---- comparison with the speed-based bouts ----
rows, onset_d, offset_d, dur_pairs = [], {k: [] for k in results}, {k: [] for k in results}, {k: [] for k in results}
sign_rows = []
for method in results:
    n_ours = n_match = n_other = n_other_hit = 0
    minutes = 0.0
    for r in recs:
        pre = r["pre"]; res = results[method][pre]
        if res is None:
            continue
        ours = ours_all[ours_all.recording == pre]
        o_iv = ours[["t_start_s", "t_end_s"]].to_numpy()
        m_iv = res["iv"]
        minutes += (r["t"][-1] - r["t"][0]) / 60
        n_ours += len(o_iv); n_other += len(m_iv)
        if len(m_iv) == 0:
            continue
        idx = overlap(o_iv, m_iv)
        hit = idx >= 0
        n_match += int(hit.sum())
        n_other_hit += int(len(np.unique(idx[hit])))
        onset_d[method] += list(m_iv[idx[hit], 0] - o_iv[hit, 0])
        offset_d[method] += list(m_iv[idx[hit], 1] - o_iv[hit, 1])
        dur_pairs[method] += list(zip(o_iv[hit, 1] - o_iv[hit, 0], m_iv[idx[hit], 1] - m_iv[idx[hit], 0]))
        if "sign" in res:
            sg = res["sign"][idx[hit]]
            turn = ours.heading_change_deg.to_numpy()[hit]
            for s, tdeg in zip(sg, turn):
                if np.isfinite(tdeg) and abs(tdeg) > 10:
                    sign_rows.append((method, int(np.sign(s)), int(np.sign(tdeg))))
    rows.append(dict(method=method, bouts=n_other, per_min=n_other / minutes, ours=n_ours, ours_with_overlap=n_match,
                     recall=n_match / n_ours, other_with_ours=n_other_hit, precision=n_other_hit / max(n_other, 1)))
S = pd.DataFrame(rows)
S.to_csv(doc_dir / "megabouts_summary.csv", index=False, float_format="%.3f")

# per-bout table for Megabouts (full), with the zebrafish categories
cat_rows = []
for pre, res in results["full_t20"].items():
    if res is None:
        continue
    for iv, c, sc, sg in zip(res["iv"], res["cat"], res["sub"], res["sign"]):
        cat_rows.append(dict(recording=pre, t_start_s=iv[0], t_end_s=iv[1], category=int(c), subcategory=int(sc), sign=int(sg)))
pd.DataFrame(cat_rows).to_csv(doc_dir / "megabouts_full_bouts.csv", index=False, float_format="%.3f")
cats = pd.DataFrame(cat_rows)

# ---- report ----
def q(a, p): return np.nanpercentile(a, p) if len(a) else np.nan
names = {"full": "Megabouts tail, default threshold 100", **{f"full_t{t}": f"Megabouts tail, threshold {t}" for t in THRESHOLDS}, "head": "Megabouts, heading only", "rule": "SchulzeLab rule, tail angle", "rule_tip": "SchulzeLab rule, tail-tip angle"}
md = ["# Megabouts and the tail rule against the speed-based bouts", "",
      f"{len(recs)} recordings, {int(S.ours.iloc[0])} speed-based bouts, 93 frames/s. Megabouts {__import__('megabouts').__version__ if hasattr(__import__('megabouts'), '__version__') else ''} "
      "with its default settings, run on the 15-segment tail angles (resampled to 10 by Megabouts), the ellipse centre and the tracker's heading. "
      "The tail angle of each segment is the direction of the midline segment against the heading.", "",
      "## Bouts found", "",
      "| method | bouts | per min | speed-based bouts with an overlap (recall) | bouts that overlap a speed-based bout (precision) |",
      "|---|---:|---:|---:|---:|"]
for _, s in S.iterrows():
    md.append(f"| {names[s.method]} | {int(s.bouts)} | {s.per_min:.1f} | {100*s.recall:.0f} % | {100*s.precision:.0f} % |")
md += ["", "## Timing of the matched bouts (method minus speed-based, ms)", "",
       "| method | onset median (25–75 %) | end median (25–75 %) | duration, speed-based | duration, method |", "|---|---:|---:|---:|---:|"]
for m in results:
    o, e = np.array(onset_d[m]) * 1000, np.array(offset_d[m]) * 1000
    d = np.array(dur_pairs[m]) * 1000 if len(dur_pairs[m]) else np.zeros((0, 2))
    md.append(f"| {names[m]} | {q(o,50):.0f} ({q(o,25):.0f} – {q(o,75):.0f}) | {q(e,50):.0f} ({q(e,25):.0f} – {q(e,75):.0f}) | "
              f"{q(d[:,0],50) if len(d) else np.nan:.0f} | {q(d[:,1],50) if len(d) else np.nan:.0f} |")
sg = pd.DataFrame(sign_rows, columns=["method", "mb", "ours"])
md += ["", "## Turn direction", "",
       "Megabouts' sign is the side of the first tail half-beat, ours the sign of the heading change (turns above 10° only; positive = counter-clockwise). "
       "Whether a positive Megabouts sign is left or right depends on its angle convention, so both readings are shown.", "",
       "| method | matched turns | same sign | opposite sign |", "|---|---:|---:|---:|"]
for m in [k for k in results if not k.startswith("rule")]:
    g = sg[sg.method == m]
    if len(g):
        same = float(np.mean(g.mb == g.ours)); md.append(f"| {names[m]} | {len(g)} | {100*same:.0f} % | {100*(1-same):.0f} % |")
if len(cats):
    cc = cats.category.value_counts().sort_index()
    md += ["", "## Megabouts categories (tail, threshold 20)", "",
           "Megabouts' classifier was trained on larval zebrafish tails (10 segments from the swim bladder to the tail tip, 700 Hz). "
           "Danionella, our tail geometry and 93 frames/s are outside its training data, so the categories are shown for completeness and are not used for conclusions.", "",
           "| category | bouts | share |", "|---|---:|---:|"]
    for c, n in cc.items():
        md.append(f"| {c} | {n} | {100*n/len(cats):.1f} % |")
(doc_dir / "megabouts.md").write_text("\n".join(md) + "\n", encoding="utf-8")
print("\n".join(md))

# ---- charts ----
fig, ax = plt.subplots(1, 3, figsize=(13, 3.6))
x = np.arange(len(S)); w = 0.38
ax[0].bar(x - w / 2, 100 * S.recall, w, color=BLUE, label="speed-based bouts found"); ax[0].bar(x + w / 2, 100 * S.precision, w, color=RED, label="bouts that match a speed bout")
ax[0].set_xticks(x, [m.replace("full_t", "tail t") for m in S.method], rotation=30); ax[0].set(ylabel="%", title="Agreement with the speed-based bouts"); ax[0].legend(frameon=False, fontsize=8)
for m, col in [("full_t20", BLUE), ("head", RED), ("rule", GREEN), ("rule_tip", GREY)]:
    if onset_d[m]:
        ax[1].hist(np.clip(np.array(onset_d[m]) * 1000, -500, 500), np.linspace(-500, 500, 51), histtype="step", color=col, lw=1.6, label=m)
ax[1].set(xlabel="onset: method minus speed-based (ms)", title="Onset difference"); ax[1].legend(frameon=False)
ax[2].bar(x, S.per_min, color=GREY); ax[2].axhline(len(ours_all) / sum((r['t'][-1] - r['t'][0]) / 60 for r in recs), color=BLUE, label="speed-based")
ax[2].set_xticks(x, [m.replace("full_t", "tail t") for m in S.method], rotation=30); ax[2].set(ylabel="bouts per minute", title="Bout rate"); ax[2].legend(frameon=False)
fig.tight_layout(); fig.savefig(doc_dir / "megabouts_summary.png", dpi=130)

# an example stretch: the recording with the most speed-based bouts, 25 s from its busiest minute
best = max(recs, key=lambda r: int((ours_all.recording == r["pre"]).sum()))
pre = best["pre"]; t = best["t"]
o = ours_all[ours_all.recording == pre]
t0 = o.t_start_s.iloc[len(o) // 2] - 3; t1 = t0 + 25
sel = (t >= t0) & (t <= t1)
fig, ax = plt.subplots(4, 1, figsize=(12, 7.5), sharex=True)
dx, dy = np.gradient(pd.Series(best["x"]).rolling(5, center=True, min_periods=1).mean().to_numpy(), t), np.gradient(pd.Series(best["y"]).rolling(5, center=True, min_periods=1).mean().to_numpy(), t)
ax[0].plot(t[sel], np.hypot(dx, dy)[sel], color=BLUE, lw=.8); ax[0].set_ylabel("speed (mm/s)")
ax[1].plot(t[sel], best["tail_sum"][sel], color=RED, lw=.8); ax[1].set_ylabel("tail angle (°)")
ax[2].plot(t[sel], np.degrees(np.unwrap(np.nan_to_num(best["yaw"])))[sel], color=GREY, lw=.8); ax[2].set_ylabel("heading (°)")
for a in ax[:3]:
    for _, b in o.iterrows():
        a.axvspan(b.t_start_s, b.t_end_s, color=BLUE, alpha=.12, lw=0)
rows_y = {"speed-based": (0.75, BLUE, o[["t_start_s", "t_end_s"]].to_numpy()), "Megabouts tail": (0.5, RED, results["full_t20"][pre]["iv"] if results["full_t20"][pre] else np.zeros((0, 2))),
          "Megabouts head": (0.25, GREEN, results["head"][pre]["iv"] if results["head"][pre] else np.zeros((0, 2))), "tail rule": (0.0, GREY, results["rule"][pre]["iv"])}
for n, (y0, col, iv) in rows_y.items():
    for a, b in iv:
        if b >= t0 and a <= t1:
            ax[3].fill_between([a, b], y0, y0 + 0.2, color=col, lw=0)
ax[3].set_yticks([0.1, 0.35, 0.6, 0.85], ["tail rule", "Megabouts head", "Megabouts tail", "speed-based"]); ax[3].set_xlabel(f"time in recording {pre} (s)"); ax[3].set_xlim(t0, t1)
fig.tight_layout(); fig.savefig(doc_dir / "megabouts_example.png", dpi=130)
