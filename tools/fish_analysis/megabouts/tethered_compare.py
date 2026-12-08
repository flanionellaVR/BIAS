"""Tail amplitude, beat frequency and burst length of two tethered tail-angle files against the free-swimming recordings, and Megabouts on them.

usage: pixi run python tethered_compare.py <fish_analysis_out2> <doc_dir> <tethered_a.csv> <tethered_b.csv> [fps]

Tethered files (SchulzeLab, no header, no timestamps): 16 columns per frame, the first always 0, then 15 angles in degrees that
grow in spread from the head to the tip, i.e. angles that accumulate along the tail. The frame rate is not in the files (default 120).
Tail angle used for the comparison, the same for both data sets: mean of the last three segments minus the mean of the first four
(for the free-swimming data from the 15 midline segments of fish_measure; the sign is irrelevant here).
Bursts: the hysteresis rule of SchulzeLab (ls_rule.py) on that angle, and Megabouts (tail only: HeadRestrainedPipeline for the tethered
files, the tail part of FullTrackingPipeline for the free-swimming ones from run_megabouts.py).
Writes tethered_compare.md and tethered_compare.png into <doc_dir>.
"""
import sys
import warnings
from pathlib import Path
import numpy as np
import pandas as pd
from scipy.signal import find_peaks
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from megabouts.tracking_data import TrackingConfig, TailTrackingData
from megabouts.pipeline import HeadRestrainedPipeline
from megabouts.config.segmentation_config import TailSegmentationConfig
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ls_rule import rule_bouts

warnings.filterwarnings("ignore")
out_dir, doc_dir = Path(sys.argv[1]), Path(sys.argv[2])
teth = [Path(sys.argv[3]), Path(sys.argv[4])]
FPS_T = float(sys.argv[5]) if len(sys.argv) > 5 else 120.0
FPS_F = 93.0
BLUE, RED, GREY, GREEN = "#2c7bb6", "#d7191c", "#999999", "#1a9641"
THRESHOLDS = [100, 40, 20, 10]


def tail_angle(seg):
    return np.nanmean(seg[:, -3:], axis=1) - np.nanmean(seg[:, :4], axis=1)


def baseline(x, fs):
    return pd.Series(x).rolling(int(round(fs / 2)), center=True, min_periods=1).median().to_numpy()


def burst_stats(x, fs, iv):
    """Per burst: duration (ms), amplitude (max |x - baseline|), beat frequency (extrema pairs per second), mean peak-to-trough."""
    base = baseline(x, fs)
    z = pd.Series(x - base).rolling(3, center=True, min_periods=1).mean().to_numpy()
    out = []
    for a, b in iv:
        a, b = int(a), int(b)
        seg = z[a:b + 1]
        if len(seg) < 5 or not np.isfinite(seg).all():
            continue
        pk, _ = find_peaks(seg, prominence=4); tr, _ = find_peaks(-seg, prominence=4)
        n = len(pk) + len(tr)
        dur = (b - a + 1) / fs
        ext = np.sort(np.concatenate([pk, tr]))
        p2t = np.mean(np.abs(np.diff(seg[ext]))) if len(ext) > 1 else np.nan
        out.append(dict(dur_ms=1000 * dur, amp=np.nanmax(np.abs(seg)), hz=n / 2 / dur, beats=n / 2, p2t=p2t))
    return pd.DataFrame(out)


def interp_nan(a):
    a = a.copy()
    for k in range(a.shape[1]):
        s = pd.Series(a[:, k]).interpolate(limit=10, limit_direction="both")
        a[:, k] = s.to_numpy()
    return a


sets = {}
for name, fp in zip(["tethered A", "tethered B"], teth):
    v = pd.read_csv(fp, header=None).to_numpy(float)[:, 1:]
    sets[name] = dict(seg=v, fs=FPS_T, x=tail_angle(v), tethered=True)
free = []
for fp in sorted(out_dir.glob("*_frames.csv")):
    df = pd.read_csv(fp)
    if len(df) < 500 or (df.found == 1).mean() < 0.5 or "seg0_deg" not in df:
        continue
    seg = df[[f"seg{k}_deg" for k in range(15)]].to_numpy(float).copy()
    seg[~((df.found == 1) & (df.body_ok == 1)).to_numpy()] = np.nan
    free.append(dict(name=fp.name[: -len("_frames.csv")], seg=seg, x=tail_angle(seg)))

rows, tab = [], {}
# rule bursts
for name, d in sets.items():
    x = np.nan_to_num(d["x"])
    d["rule"] = rule_bouts(x, d["fs"])
    d["rule_stats"] = burst_stats(x, d["fs"], d["rule"])
fr_stats, fr_n, fr_min, fr_x = [], 0, 0.0, []
for d in free:
    x = d["x"]
    rb = rule_bouts(np.nan_to_num(x), FPS_F)
    st = burst_stats(np.nan_to_num(x), FPS_F, rb)
    fr_stats.append(st); fr_n += len(rb); fr_min += len(x) / FPS_F / 60; fr_x.append(x)
FS = pd.concat(fr_stats, ignore_index=True)
FX = np.concatenate(fr_x)

# Megabouts, tail only
mb = {}
for name, d in sets.items():
    ang = np.radians(interp_nan(d["seg"]))
    td = TailTrackingData.from_posture(tail_angle=ang)
    cfg = TrackingConfig(fps=d["fs"], tracking="tail_tracking")
    mb[name] = {}
    for thr in THRESHOLDS:
        try:
            pl = HeadRestrainedPipeline(cfg)
            pl.tail_segmentation_cfg = TailSegmentationConfig(fps=d["fs"], threshold=thr)
            res = pl.run(td)
            segs = res[1]
            on, off = np.asarray(segs.onset), np.asarray(segs.offset)
            mb[name][thr] = np.column_stack([on, off]) if len(on) else np.zeros((0, 2))
        except Exception as e:
            print(name, thr, "failed:", repr(e)[:300]); mb[name][thr] = None
    print(name, {k: (None if v is None else len(v)) for k, v in mb[name].items()})
# free-swimming Megabouts tail bursts from run_megabouts.py (threshold 10, 20, 40 on the full pipeline)
ivs = pd.read_csv(doc_dir / "megabouts_intervals.csv")


def q(s, p): return float(np.nanpercentile(s, p)) if len(s) else np.nan


def line(label, minutes, n, st):
    return (f"| {label} | {n} | {n / minutes:.1f} | {q(st.dur_ms, 50):.0f} ({q(st.dur_ms, 25):.0f}–{q(st.dur_ms, 75):.0f}) | "
            f"{q(st.amp, 50):.0f} ({q(st.amp, 25):.0f}–{q(st.amp, 75):.0f}) | {q(st.p2t, 50):.0f} | {q(st.hz, 50):.1f} ({q(st.hz, 25):.1f}–{q(st.hz, 75):.1f}) | {q(st.beats, 50):.1f} |")


md = ["# Tethered tail-angle files against the free-swimming recordings", "",
      f"Tethered A: {len(sets['tethered A']['x'])} frames, B: {len(sets['tethered B']['x'])} frames, assumed {FPS_T:.0f} frames/s "
      f"({len(sets['tethered A']['x']) / FPS_T / 60:.1f} and {len(sets['tethered B']['x']) / FPS_T / 60:.1f} min). Free-swimming: {len(free)} recordings, {fr_min:.0f} min at 93 frames/s. "
      "Tail angle = mean of the last 3 segments minus the mean of the first 4. Amplitude = largest deviation from a 0.5 s rolling median inside the burst. "
      "Beat frequency = number of tail extrema (prominence ≥ 4°) / 2 / burst duration.", "",
      "## Bursts by the SchulzeLab rule (her notebook function, unchanged)", "",
      "| data | bursts | per min | duration, ms | amplitude, ° | peak-to-trough, ° | beat frequency, Hz | beats |", "|---|---:|---:|---:|---:|---:|---:|---:|"]
for name, d in sets.items():
    md.append(line(name, len(d["x"]) / d["fs"] / 60, len(d["rule"]), d["rule_stats"]))
md.append(line("free swimming", fr_min, fr_n, FS))
md += ["", "## Quiet tail and overall spread", "", "| data | SD of the tail angle, ° | 5–95 % range, ° | share of frames with |angle − baseline| > 10° |", "|---|---:|---:|---:|"]
for name, d in sets.items():
    x = d["x"]; r = np.abs(x - baseline(np.nan_to_num(x), d["fs"]))
    md.append(f"| {name} | {np.nanstd(x):.1f} | {q(x, 5):.0f} … {q(x, 95):.0f} | {100 * np.mean(r > 10):.1f} % |")
rr = np.concatenate([np.abs(d["x"] - baseline(np.nan_to_num(d["x"]), FPS_F)) for d in free])
md.append(f"| free swimming | {np.nanstd(FX):.1f} | {q(FX, 5):.0f} … {q(FX, 95):.0f} | {100 * np.nanmean(rr > 10):.1f} % |")

md += ["", "## Megabouts (tail only) on the tethered files and on the free-swimming data", "",
       "Tethered: `HeadRestrainedPipeline` with `tail_tracking` at the assumed frame rate; free swimming: the tail part of the full pipeline (from `megabouts_intervals.csv`). "
       "The threshold is Megabouts' tail speed threshold (default 100, set for larval zebrafish at 700 Hz).", "",
       "| data | threshold | bursts | per min | duration, ms | amplitude, ° | peak-to-trough, ° | beat frequency, Hz | beats |", "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
mb_st = {}
for name, d in sets.items():
    x = np.nan_to_num(d["x"])
    for thr in THRESHOLDS:
        iv = mb[name][thr]
        if iv is None:
            md.append(f"| {name} | {thr} | failed | | | | | | |"); continue
        st = burst_stats(x, d["fs"], iv) if len(iv) else pd.DataFrame(columns=["dur_ms", "amp", "p2t", "hz", "beats"])
        mb_st[(name, thr)] = st
        l = line("", len(x) / d["fs"] / 60, len(iv), st).split("|")
        md.append(f"| {name} | {thr} |" + "|".join(l[2:]))
for thr_name, label in [("full_t10", 10), ("full_t20", 20), ("full_t40", 40)]:
    st_l, n, mins = [], 0, 0.0
    for d in free:
        g = ivs[(ivs.method == thr_name) & (ivs.recording == d["name"])]
        fr = np.arange(len(d["x"])) / FPS_F
        iv = np.column_stack([np.searchsorted(fr, g.t_start_s), np.searchsorted(fr, g.t_end_s)]) if len(g) else np.zeros((0, 2))
        st_l.append(burst_stats(np.nan_to_num(d["x"]), FPS_F, iv)); n += len(iv); mins += len(d["x"]) / FPS_F / 60
    S = pd.concat(st_l, ignore_index=True)
    l = line("", mins, n, S).split("|")
    md.append(f"| free swimming | {label} |" + "|".join(l[2:]))
(doc_dir / "tethered_compare.md").write_text("\n".join(md) + "\n", encoding="utf-8")
print("\n".join(md))

# ---- chart ----
fig, ax = plt.subplots(2, 3, figsize=(13, 7))
cols = {"tethered A": BLUE, "tethered B": GREEN, "free swimming": RED}
allst = {"tethered A": sets["tethered A"]["rule_stats"], "tethered B": sets["tethered B"]["rule_stats"], "free swimming": FS}
for key, (a, rng_, lab) in {"dur_ms": (ax[0, 0], (0, 3000), "burst duration (ms)"), "amp": (ax[0, 1], (0, 120), "amplitude (°)"), "hz": (ax[0, 2], (0, 40), "beat frequency (Hz)")}.items():
    for n, st in allst.items():
        a.hist(st[key].clip(*rng_), 40, range=rng_, histtype="step", density=True, color=cols[n], lw=1.6, label=n)
    a.set(xlabel=lab, title=f"Rule bursts: {lab.split(' (')[0]}")
ax[0, 0].legend(frameon=False, fontsize=8)
for i, name in enumerate(["tethered A", "tethered B"]):
    d = sets[name]; t0 = d["rule"][len(d["rule"]) // 2, 0] / d["fs"] - 2 if len(d["rule"]) else 10
    t = np.arange(len(d["x"])) / d["fs"]; m = (t >= t0) & (t < t0 + 8)
    ax[1, i].plot(t[m], d["x"][m], color=cols[name], lw=.8)
    for a_, b_ in d["rule"]:
        if t0 <= a_ / d["fs"] < t0 + 8: ax[1, i].axvspan(a_ / d["fs"], b_ / d["fs"], color=GREY, alpha=.2, lw=0)
    ax[1, i].set(title=f"{name}: tail angle, rule bursts shaded", xlabel="time (s)", ylabel="tail angle (°)")
d = free[len(free) // 2]; rb = rule_bouts(np.nan_to_num(d["x"]), FPS_F)
t = np.arange(len(d["x"])) / FPS_F; t0 = rb[len(rb) // 2, 0] / FPS_F - 2 if len(rb) else 10; m = (t >= t0) & (t < t0 + 8)
ax[1, 2].plot(t[m], d["x"][m], color=RED, lw=.8)
for a_, b_ in rb:
    if t0 <= a_ / FPS_F < t0 + 8: ax[1, 2].axvspan(a_ / FPS_F, b_ / FPS_F, color=GREY, alpha=.2, lw=0)
ax[1, 2].set(title=f"free swimming ({d['name']}): rule bursts shaded", xlabel="time (s)", ylabel="tail angle (°)")
fig.tight_layout(); fig.savefig(doc_dir / "tethered_compare.png", dpi=130)
