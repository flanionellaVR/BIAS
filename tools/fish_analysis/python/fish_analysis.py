"""Behaviour metrics of one tracked recording.

Reads the per-frame table (<prefix>_frames.csv) and the info file (<prefix>_info.txt) written by
fish_measure (C++, it runs the Fish Track plugin code), and computes kinematics, swim bouts and
per-recording metrics. Python port of fish_behavior.cpp with the same settings.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
import pandas as pd

# ---- settings (same as fish_behavior.cpp) ----
MAX_GAP_FRAMES = 5         # gaps of the track up to this are interpolated
SMOOTH_FRAMES = 5          # centred moving mean of position and heading (about 54 ms at 93 fps)
MAX_STEP_SPEED = 600.0     # mm/s; faster steps are tracking jumps
BOUT_ON = 5.0              # mm/s; a bout starts above this (dip of the speed histogram between rest and swimming)
BOUT_OFF = 2.5             # mm/s; ... and ends below this
BOUT_MIN_S = 0.04          # shorter excursions are dropped
BOUT_MERGE_S = 0.03        # bouts closer than this are joined
SPLIT_SHARE = 0.4          # split a swim episode at a speed minimum below this share of the lower neighbouring peak
MICRO_PEAK = 10.0          # mm/s; bouts that never reach this are small shifts, not swim bouts
TURN_MIN_DEG = 10.0        # a bout that changes the heading by more is a turn (positive: left)
LARGE_TURN_DEG = 90.0
ESCAPE_ANG_VEL = 3000.0    # deg/s, peak angular velocity of an escape-like turn
SACCADE_ANG_VEL = 600.0    # deg/s; body saccade: angular velocity above this ...
SACCADE_MIN_DEG = 15.0     # ... with at least this heading change
C_BEND_DEG = 90.0          # head-to-tail curvature of a C-bend
REST_S = (1.0, 10.0, 60.0)
WALL_NEAR_MM = (10.0, 20.0)
EYE_SACCADE_DEG = 10.0
EYE_SACCADE_S = 0.05
TAIL_JITTER_DEG = 3.0      # tail angle changes smaller than this around the median are not beats
TAIL_ACTIVE_DEG = 10.0     # tail bent more than this from its median counts as tail activity
TANK_MM = 450.0
HALF = TANK_MM / 2


def wall_distance(x, y):
    return np.minimum(HALF - np.abs(x), HALF - np.abs(y))


@dataclass
class Recording:
    name: str                      # HH_MM_SS
    clock: str                     # HH:MM:SS
    mm_per_px: float
    frames: pd.DataFrame           # per frame: t, found, x, y (mm, smoothed), heading, speed, ang_vel, in_bout, ...
    bouts: pd.DataFrame = field(default_factory=pd.DataFrame)
    m: dict = field(default_factory=dict)

    @property
    def start_min(self) -> float:  # minutes since 15:00
        h, mi, s = (int(v) for v in self.name.split("_"))
        return (h - 15) * 60 + mi + s / 60


def load(prefix: str | Path) -> Recording | None:
    prefix = Path(prefix)
    info = {}
    for line in Path(f"{prefix}_info.txt").read_text().splitlines():
        parts = line.split()
        if parts:
            info[parts[0]] = parts[1:]
    mm = float(info["mm_per_px"][0])
    ox, oy = (float(v) for v in info["origin_px"][:2])
    df = pd.read_csv(f"{prefix}_frames.csv")
    if len(df) < 200:
        return None
    name = prefix.name
    rec = Recording(name, name.replace("_", ":"), mm, pd.DataFrame())
    found = df["found"].to_numpy() == 1
    f = pd.DataFrame({"frame": df["frame"], "t": df["t"].astype(float), "found": found})
    # the centre of the ellipse: steadier than the eye midpoint (the tracker's position)
    f["x_raw"] = np.where(found, (df["cx_px"] - ox) * mm, np.nan)
    f["y_raw"] = np.where(found, (oy - df["cy_px"]) * mm, np.nan)
    f["h_raw"] = np.where(found, df["heading_deg"], np.nan)
    body = df["body_ok"].to_numpy() == 1
    eyes = df["eyes_ok"].to_numpy() == 1
    f["body_ok"] = body
    f["body_len_mm"] = np.where(body, df["body_len_px"] * mm, np.nan)
    f["tail"] = np.where(body, df["tail_angle_deg"], np.nan)
    f["curv_signed"] = np.where(body, df["curv_signed_deg"], np.nan)
    f["curv_max_per_mm"] = np.where(body, df["curv_max_per_px"] / mm, np.nan)
    f["tail_lat_mm"] = np.where(body, df["tail_lateral_px"] * mm, np.nan)
    f["eye_l"] = np.where(eyes, df["eye_left_deg"], np.nan)
    f["eye_r"] = np.where(eyes, df["eye_right_deg"], np.nan)
    f["eye_dist_mm"] = np.where(eyes, df["eye_dist_px"] * mm, np.nan)
    rec.frames = f
    return rec


def _wrap180(d):
    return (np.asarray(d) + 180.0) % 360.0 - 180.0


def analyse(rec: Recording) -> None:
    f = rec.frames
    n = len(f)
    t = f["t"].to_numpy()
    x = f["x_raw"].to_numpy().copy()
    y = f["y_raw"].to_numpy().copy()
    h = f["h_raw"].to_numpy().copy()
    found = f["found"].to_numpy()

    # gaps: count, longest, interpolate short ones between two found frames
    gaps = long_gaps = 0
    longest = 0.0
    i = 0
    while i < n:
        if found[i]:
            i += 1
            continue
        j = i
        while j < n and not found[j]:
            j += 1
        gaps += 1
        length = (t[j] if j < n else t[-1]) - (t[i - 1] if i > 0 else t[0])
        long_gaps += length > 1.0
        longest = max(longest, length)
        if i > 0 and j < n and j - i <= MAX_GAP_FRAMES:
            fr = (t[i:j] - t[i - 1]) / (t[j] - t[i - 1])
            x[i:j] = x[i - 1] + fr * (x[j] - x[i - 1])
            y[i:j] = y[i - 1] + fr * (y[j] - y[i - 1])
            h[i:j] = h[i - 1] + fr * _wrap180(h[j] - h[i - 1])
        i = j

    # jumps: a step faster than MAX_STEP_SPEED removes the frame after it
    jumps = 0
    for i in range(1, n):
        if np.isfinite(x[i]) and np.isfinite(x[i - 1]):
            if np.hypot(x[i] - x[i - 1], y[i] - y[i - 1]) / (t[i] - t[i - 1]) > MAX_STEP_SPEED:
                jumps += 1
                x[i] = y[i] = h[i] = np.nan

    # unwrap the heading within segments
    for i in range(1, n):
        if np.isfinite(h[i]) and np.isfinite(h[i - 1]):
            h[i] = h[i - 1] + _wrap180(h[i] - h[i - 1])

    # centred moving mean; NaN if any frame of the window is missing
    def smooth(v):
        s = pd.Series(v).rolling(SMOOTH_FRAMES, center=True, min_periods=SMOOTH_FRAMES).mean()
        return s.to_numpy()

    xs, ys, hs = smooth(x), smooth(y), smooth(h)
    sp = np.full(n, np.nan)
    av = np.full(n, np.nan)
    dt2 = t[2:] - t[:-2]
    sp[1:-1] = np.hypot(xs[2:] - xs[:-2], ys[2:] - ys[:-2]) / dt2
    av[1:-1] = (hs[2:] - hs[:-2]) / dt2
    dtf = np.diff(t, prepend=t[0])
    tracked = float(np.sum(dtf[np.isfinite(sp)]))
    bl = float(np.nanmedian(f["body_len_mm"])) if f["body_ok"].any() else np.nan

    # ---- bouts: hysteresis on the speed ----
    raw = []
    i = 0
    while i < n:
        if not sp[i] > BOUT_ON:
            i += 1
            continue
        a = b = i
        while a > 0 and sp[a - 1] > BOUT_OFF:
            a -= 1
        while b + 1 < n and sp[b + 1] > BOUT_OFF:
            b += 1
        raw.append([a, b])
        i = b + 1
    merged = []
    for q in raw:
        if merged and t[q[0]] - t[merged[-1][1]] < BOUT_MERGE_S:
            merged[-1][1] = q[1]
        else:
            merged.append(list(q))
    # split at deep minima between two peaks
    episodes = []
    for a0, e0 in merged:
        a = a0
        peak_before, have_min, min_v, min_at = 0.0, False, np.inf, a0
        for i in range(a0, e0 + 1):
            v = sp[i]
            if not np.isfinite(v):
                continue
            if not have_min:
                if v > peak_before:
                    peak_before = v
                elif peak_before > BOUT_ON and v < SPLIT_SHARE * peak_before:
                    have_min, min_v, min_at = True, v, i
            else:
                if v < min_v:
                    min_v, min_at = v, i
                if v > BOUT_ON and min_v < SPLIT_SHARE * min(peak_before, v) and i > min_at + 2:
                    episodes.append((a, min_at))
                    a, peak_before, have_min, min_v = min_at + 1, v, False, np.inf
        episodes.append((a, e0))
    episodes = [(a, e) for a, e in episodes if t[e] - t[a] >= BOUT_MIN_S]

    tail = f["tail"].to_numpy()
    body = f["body_ok"].to_numpy()
    in_bout = np.zeros(n, bool)
    rows = []
    micro = 0
    prev_start = np.nan
    seg_d = np.hypot(np.diff(xs), np.diff(ys))  # seg_d[i]: from frame i to i+1

    def dist(u, v):
        d = seg_d[u:v]
        return float(np.nansum(d))

    def half_beats(u, v, med):
        ta = tail[u:v + 1][body[u:v + 1]] - med
        ta = ta[np.abs(ta) >= TAIL_JITTER_DEG]
        return int(np.sum(np.sign(ta[1:]) != np.sign(ta[:-1]))) if len(ta) > 1 else 0, int(body[u:v + 1].sum())

    for a, e in episodes:
        seg = sp[a:e + 1]
        peak = np.nanmax(seg) if np.isfinite(seg).any() else 0.0
        if peak < MICRO_PEAK:
            micro += 1
            continue
        in_bout[a:e + 1] = True
        dur = t[e] - t[a]
        ha, hb = max(a - 3, 0), min(n - 1, e + 3)
        dh = hs[hb] - hs[ha] if np.isfinite(hs[ha]) and np.isfinite(hs[hb]) else np.nan
        ta = tail[a:e + 1][body[a:e + 1]]
        med = float(np.median(ta)) if len(ta) else np.nan
        ch, nok = half_beats(a, e, med) if np.isfinite(med) else (0, 0)
        pk = a + int(np.nanargmax(seg)) if np.isfinite(seg).any() else a
        ca, na = half_beats(a, pk, med) if np.isfinite(med) else (0, 0)
        cp, np_ = half_beats(pk, e, med) if np.isfinite(med) else (0, 0)
        d_act, d_pas = t[pk] - t[a], t[e] - t[pk]
        bent = np.where(body[a:e + 1] & (np.abs(tail[a:e + 1] - med) > TAIL_ACTIVE_DEG))[0] if np.isfinite(med) else []
        maxtail = np.nanmax(np.abs(ta)) if len(ta) else 0.0
        rows.append(dict(
            recording=rec.name, t_start_s=t[a], t_end_s=t[e], duration_ms=dur * 1000, distance_mm=dist(a, e),
            peak_speed_mm_s=peak, mean_speed_mm_s=float(np.nanmean(seg)), heading_change_deg=dh,
            peak_ang_vel_deg_s=float(np.nanmax(np.abs(av[a:e + 1]))) if np.isfinite(av[a:e + 1]).any() else 0.0,
            max_tail_deg=maxtail, tail_beats=ch // 2,
            tail_beat_hz=0.5 * ch / dur if dur > 0 and len(ta) > 5 else np.nan,
            ibi_s=t[a] - prev_start, x_mm=xs[a], y_mm=ys[a],
            wall_dist_mm=float(wall_distance(xs[a], ys[a])) if np.isfinite(xs[a]) else np.nan,
            active_ms=d_act * 1000, passive_ms=d_pas * 1000, active_mm=dist(a, pk), passive_mm=dist(pk, e),
            active_beats=0.5 * ca if np.isfinite(med) else np.nan, passive_beats=0.5 * cp if np.isfinite(med) else np.nan,
            active_hz=0.5 * ca / d_act if np.isfinite(med) and d_act > 0.02 and na > 2 else np.nan,
            passive_hz=0.5 * cp / d_pas if np.isfinite(med) and d_pas > 0.02 and np_ > 2 else np.nan,
            tail_end_ms=(t[a + bent[-1]] - t[a]) * 1000 if len(bent) else np.nan,
            start_speed_mm_s=sp[a], end_speed_mm_s=sp[e], i_start=a, i_peak=pk, i_end=e,
        ))
        prev_start = t[a]
    bouts = pd.DataFrame(rows)
    if len(bouts):
        d = bouts["heading_change_deg"]
        bouts["direction"] = np.select([d > TURN_MIN_DEG, d < -TURN_MIN_DEG, d.notna()], ["left", "right", "forward"], "unknown")
    rec.bouts = bouts

    f["x"], f["y"], f["heading"], f["speed"], f["ang_vel"], f["in_bout"] = xs, ys, hs, sp, av, in_bout
    f["wall_dist"] = wall_distance(xs, ys)

    # ---- body saccades ----
    sacc_amp, sacc_dur = [], []
    i = 0
    while i < n:
        if not abs(av[i]) > SACCADE_ANG_VEL:
            i += 1
            continue
        j = i
        while j + 1 < n and abs(av[j + 1]) > SACCADE_ANG_VEL and (av[j + 1] > 0) == (av[i] > 0):
            j += 1
        a0, b0 = max(i - 1, 0), min(j + 1, n - 1)
        amp = hs[b0] - hs[a0]
        if np.isfinite(amp) and abs(amp) >= SACCADE_MIN_DEG:
            sacc_amp.append(amp)
            sacc_dur.append(t[j] - t[i] + (t[1] - t[0]))
        i = j + 1

    # ---- rests ----
    rests = (bouts["t_start_s"].to_numpy()[1:] - bouts["t_end_s"].to_numpy()[:-1]) if len(bouts) > 1 else np.array([])

    # ---- C-bends ----
    cs = f["curv_signed"].to_numpy()
    c = np.abs(cs[body]) > C_BEND_DEG
    c_bends = int(np.sum(c[1:] & ~c[:-1]) + (c[0] if len(c) else 0))

    # ---- eyes ----
    el, er = f["eye_l"].to_numpy(), f["eye_r"].to_numpy()
    conj = pd.Series(0.5 * (el + er)).rolling(5, center=True, min_periods=3).median().to_numpy()
    lag = max(1, int(round(EYE_SACCADE_S / max(1e-3, (t[-1] - t[0]) / (n - 1)))))
    eye_sacc = 0
    i = lag
    while i < n:
        if np.isfinite(conj[i]) and np.isfinite(conj[i - lag]) and abs(conj[i] - conj[i - lag]) > EYE_SACCADE_DEG:
            eye_sacc += 1
            i += 2 * lag
        i += 1

    # ---- place ----
    ok = np.isfinite(xs)
    ok[0] = False
    wd = wall_distance(xs, ys)
    placed = dtf[ok].sum()
    near = [dtf[ok & (wd < w)].sum() for w in WALL_NEAR_MM]
    centre = dtf[ok & (np.abs(xs) < HALF / 2) & (np.abs(ys) < HALF / 2)].sum()
    quad = {"NE": ok & (xs >= 0) & (ys >= 0), "NW": ok & (xs < 0) & (ys >= 0), "SE": ok & (xs >= 0) & (ys < 0), "SW": ok & (xs < 0) & (ys < 0)}
    nearm = ok & (wd < WALL_NEAR_MM[1]) & np.isfinite(hs)
    xwall = HALF - np.abs(xs) < HALF - np.abs(ys)
    hd = np.abs(hs) % 180.0
    to_axis = np.where(xwall, np.abs(hd - 90.0), np.minimum(hd, 180.0 - hd))
    along = dtf[nearm & (to_axis < 30.0)].sum()

    # ---- path, tortuosity ----
    path = float(np.nansum(seg_d))
    idx = np.where(np.isfinite(xs))[0]
    net = float(np.hypot(xs[idx[-1]] - xs[idx[0]], ys[idx[-1]] - ys[idx[0]])) if len(idx) else np.nan
    tort = []
    w0 = t[0]
    while w0 + 10.0 <= t[-1]:
        sel = np.where((t >= w0) & (t < w0 + 10.0))[0]
        sel = sel[sel > 0]
        p = np.nansum(seg_d[sel - 1])
        fin = sel[np.isfinite(xs[sel])]
        if len(fin) and p > 20.0:
            s = np.hypot(xs[fin[-1]] - xs[fin[0]], ys[fin[-1]] - ys[fin[0]])
            if s > 1.0:
                tort.append(p / s)
        w0 += 10.0

    # ---- turns ----
    left = right = fwd = large = escape = same = pairs = 0
    prev_dir, prev_end = 0, np.nan
    for b in bouts.itertuples():
        if not np.isfinite(b.heading_change_deg):
            prev_dir = 0
            continue
        d = 1 if b.heading_change_deg > TURN_MIN_DEG else -1 if b.heading_change_deg < -TURN_MIN_DEG else 0
        left += d == 1
        right += d == -1
        fwd += d == 0
        if abs(b.heading_change_deg) > LARGE_TURN_DEG:
            large += 1
            escape += b.peak_ang_vel_deg_s > ESCAPE_ANG_VEL
        if d and prev_dir and np.isfinite(prev_end) and b.t_start_s - prev_end < 2.0:
            pairs += 1
            same += d == prev_dir
        if d:
            prev_dir = d
        prev_end = b.t_end_s

    q = lambda v, p: float(np.nanquantile(v, p)) if np.isfinite(np.asarray(v, float)).any() else np.nan  # noqa: E731
    per_min = lambda k: 60.0 * k / tracked if tracked > 0 else np.nan  # noqa: E731
    dur = t[-1] - t[0]
    ab = lambda col: bouts[col].to_numpy(float) if len(bouts) else np.array([np.nan])  # noqa: E731
    tl = np.abs(f["tail"].to_numpy())
    m = dict(
        duration_s=dur, frames=n, fps=(n - 1) / dur, found_pct=100.0 * found.mean(), gaps=gaps, gaps_over_1s=long_gaps,
        longest_gap_s=longest, jumps_removed=jumps, tracked_s=tracked, body_length_mm=bl,
        speed_mean_mm_s=float(np.nanmean(sp)), speed_median_mm_s=q(sp, .5), speed_p05_mm_s=q(sp, .05),
        speed_p95_mm_s=q(sp, .95), speed_p99_mm_s=q(sp, .99), speed_min_mm_s=q(sp, 0), speed_max_mm_s=q(sp, 1),
        speed_max_bl_s=q(sp, 1) / bl, speed_median_bl_s=q(sp, .5) / bl,
        micro_movements=micro, micro_movements_per_min=per_min(micro),
        bouts=len(bouts), bout_rate_per_min=per_min(len(bouts)),
        bout_duration_median_ms=q(ab("duration_ms"), .5), bout_duration_p95_ms=q(ab("duration_ms"), .95),
        bout_distance_median_mm=q(ab("distance_mm"), .5), bout_distance_p95_mm=q(ab("distance_mm"), .95),
        bout_peak_speed_median_mm_s=q(ab("peak_speed_mm_s"), .5), bout_peak_speed_max_mm_s=q(ab("peak_speed_mm_s"), 1),
        ibi_median_s=q(ab("ibi_s"), .5), ibi_p05_s=q(ab("ibi_s"), .05), ibi_p95_s=q(ab("ibi_s"), .95),
        tail_beat_hz_median=q(ab("tail_beat_hz"), .5), active_hz_median=q(ab("active_hz"), .5), passive_hz_median=q(ab("passive_hz"), .5),
        bout_max_tail_median_deg=q(ab("max_tail_deg"), .5),
        moving_pct=100.0 * dtf[in_bout].sum() / tracked if tracked > 0 else np.nan,
        turns_left=left, turns_right=right, forward_bouts=fwd,
        left_turn_share_pct=100.0 * left / (left + right) if left + right else np.nan,
        turn_chaining_same_dir_pct=100.0 * same / pairs if pairs else np.nan, turn_pairs=pairs,
        turn_abs_median_deg=q(np.abs(ab("heading_change_deg")), .5), turn_abs_p95_deg=q(np.abs(ab("heading_change_deg")), .95),
        large_turns=large, escape_like_turns=escape,
        ang_vel_abs_median_deg_s=q(np.abs(av), .5), ang_vel_abs_p99_deg_s=q(np.abs(av), .99), ang_vel_abs_max_deg_s=q(np.abs(av), 1),
        body_saccades=len(sacc_amp), body_saccades_per_min=per_min(len(sacc_amp)),
        body_saccade_amp_median_deg=q(np.abs(sacc_amp), .5) if sacc_amp else np.nan,
        body_saccade_dur_median_ms=q(sacc_dur, .5) * 1000 if sacc_dur else np.nan,
        tail_angle_abs_p50_deg=q(tl, .5), tail_angle_abs_p95_deg=q(tl, .95), tail_angle_abs_max_deg=q(tl, 1),
        curvature_abs_p50_deg=q(np.abs(cs), .5), curvature_abs_p95_deg=q(np.abs(cs), .95),
        curvature_local_max_p95_per_mm=q(f["curv_max_per_mm"], .95), tail_tip_lateral_abs_p95_mm=q(np.abs(f["tail_lat_mm"]), .95),
        c_bends=c_bends,
        eyes_measured_pct=100.0 * np.isfinite(el).mean(), eye_left_median_deg=q(el, .5), eye_right_median_deg=q(er, .5),
        eye_vergence_median_deg=q(el - er, .5), eye_vergence_p95_deg=q(el - er, .95), eye_distance_median_mm=q(f["eye_dist_mm"], .5),
        eye_saccades=eye_sacc, eye_saccades_per_min=per_min(eye_sacc),
        **{f"rests_over_{r:g}s": int(np.sum(rests >= r)) for r in REST_S},
        longest_rest_s=float(rests.max()) if len(rests) else np.nan,
        path_m=path / 1000.0, net_displacement_mm=net, tortuosity_10s_median=q(tort, .5) if tort else np.nan,
        wall_dist_median_mm=q(wd[ok], .5),
        near_wall_10mm_pct=100.0 * near[0] / placed, near_wall_20mm_pct=100.0 * near[1] / placed,
        centre_quarter_pct=100.0 * centre / placed,
        along_wall_pct_of_near=100.0 * along / dtf[nearm].sum() if dtf[nearm].sum() > 0 else np.nan,
        **{f"quadrant_{k}_pct": 100.0 * dtf[v].sum() / placed for k, v in quad.items()},
    )
    rec.m = m
