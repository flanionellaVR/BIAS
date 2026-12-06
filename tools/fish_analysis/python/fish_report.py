"""Charts, maps and tables of the fish behaviour analysis.

    pixi run python fish_report.py <doc_dir> <prefix> [<prefix> ...]

<prefix> is the output prefix of fish_measure for one recording (<prefix>_frames.csv and
<prefix>_info.txt). Writes into <doc_dir>: recordings.csv, bouts.csv, report_tables.md,
details.md and the charts (*.png).
"""
from __future__ import annotations

import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import pandas as pd  # noqa: E402
from matplotlib.colors import LinearSegmentedColormap, LogNorm  # noqa: E402
from scipy import stats  # noqa: E402

import fish_analysis as fa  # noqa: E402

MIN_FOUND_PCT = 50.0     # recordings with fewer frames with the fish found are not pooled
RUN_BREAK_S = 5.0        # a pause longer than this ends a run of turns
SHUFFLES = 1000
TIME_BIN_S = 30.0
ACF_BIN_S = 10.0
ACF_MIN_REC_S = 600.0
MAP_BIN_MM = 15.0        # cell size of the tank maps
MAP_MIN_S = 1.0          # cells with less time than this are blank in the speed maps
MAP_MIN_BOUTS = 5        # cells with fewer bouts are blank in the bout maps

# ---- style: white surface, recessive axes, blue first, one-hue blue ramp for magnitudes ----
BLUE, ORANGE, GREEN, YELLOW = "#257de0", "#f47230", "#00b894", "#f2a600"
SERIES = [BLUE, ORANGE, GREEN, YELLOW, "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"]
INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"
# heatmaps: blue (low) to red (high) through light yellow; ColorBrewer RdYlBu, readable with red-green colour blindness
RAMP = LinearSegmentedColormap.from_list("blue_red", ["#313695", "#4575b4", "#74add1", "#abd9e9", "#e0f3f8", "#ffffbf",
                                                      "#fee090", "#fdae61", "#f46d43", "#d73027", "#a50026"])
RAMP.set_bad("#d0d0d0")
plt.rcParams.update({
    "figure.facecolor": "white", "axes.facecolor": "white", "savefig.facecolor": "white",
    "axes.edgecolor": INK2, "axes.labelcolor": INK2, "xtick.color": INK2, "ytick.color": INK2,
    "axes.spines.top": False, "axes.spines.right": False, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.8,
    "axes.axisbelow": True, "font.size": 9, "axes.titlesize": 10.5, "axes.titlelocation": "left", "axes.titlecolor": INK,
    "axes.prop_cycle": matplotlib.cycler(color=SERIES), "lines.linewidth": 1.3, "legend.frameon": False, "figure.dpi": 110,
})


def fmt(v, d=1):
    return "-" if v is None or not np.isfinite(v) else f"{v:.{d}f}"


def save(fig, out: Path, name: str, charts: list):
    fig.tight_layout()
    fig.savefig(out / f"{name}.png")
    plt.close(fig)
    charts.append(name)


def hist(values, lo, hi, bins, title, xlabel, out, name, charts, logx=False, note=""):
    v = np.asarray(values, float)
    v = v[np.isfinite(v)]
    fig, ax = plt.subplots(figsize=(5.6, 3.3))
    edges = np.logspace(np.log10(lo), np.log10(hi), bins + 1) if logx else np.linspace(lo, hi, bins + 1)
    inside = v[(v >= lo) & (v < hi)]
    w = np.full(len(inside), 100.0 / max(len(inside), 1))
    ax.hist(inside, edges, weights=w, color=BLUE, edgecolor="white", linewidth=0.6)
    if logx:
        ax.set_xscale("log")
    ax.set(title=title, xlabel=xlabel, ylabel="% of values")
    ax.text(1, 1.02, f"n = {len(inside)}" + (f", {note}" if note else ""), transform=ax.transAxes, ha="right", color=INK2, fontsize=8)
    ax.grid(axis="x", visible=False)
    save(fig, out, name, charts)


def densities(samples: dict, lo, hi, bins, title, xlabel, out, name, charts, ylabel="% of bouts"):
    fig, ax = plt.subplots(figsize=(6.0, 3.2))
    edges = np.linspace(lo, hi, bins + 1)
    mid = 0.5 * (edges[1:] + edges[:-1])
    for k, (lab, v) in enumerate(samples.items()):
        v = np.asarray(v, float)
        v = v[np.isfinite(v) & (v >= lo) & (v < hi)]
        c, _ = np.histogram(v, edges)
        ax.plot(mid, 100.0 * c / max(len(v), 1), color=SERIES[k], label=f"{lab} (n={len(v)})")
    ax.set(title=title, xlabel=xlabel, ylabel=ylabel, ylim=(0, None))
    ax.legend(fontsize=8)
    save(fig, out, name, charts)


def bars(groups, series: dict, title, xlabel, ylabel, out, name, charts):
    fig, ax = plt.subplots(figsize=(6.0, 3.3))
    k = len(series)
    w = 0.8 / k
    xs = np.arange(len(groups))
    for i, (lab, v) in enumerate(series.items()):
        ax.bar(xs - 0.4 + w * (i + 0.5), v, w * 0.92, color=SERIES[i], label=lab)
    ax.set_xticks(xs, groups)
    ax.set(title=title, xlabel=xlabel, ylabel=ylabel)
    ax.grid(axis="x", visible=False)
    if k > 1:
        ax.legend(fontsize=8, ncols=min(k, 4))
    save(fig, out, name, charts)


def tank_axes(ax):
    ax.set_xlim(-fa.HALF, fa.HALF)
    ax.set_ylim(-fa.HALF, fa.HALF)
    ax.set_aspect("equal")
    ax.grid(False)
    ax.set_xlabel("x (mm, east)")
    ax.set_ylabel("y (mm, north)")
    for s in ("top", "right"):
        ax.spines[s].set_visible(True)


# ----------------------------------------------------------------------------------------
def main(doc: Path, prefixes: list[str]):
    doc.mkdir(parents=True, exist_ok=True)
    recs_all = []
    for p in prefixes:
        r = fa.load(p)
        if r is None:
            print(f"skip {p} (too few frames)")
            continue
        fa.analyse(r)
        print(f"{r.name}: {len(r.frames)} frames, {len(r.bouts)} bouts", flush=True)
        recs_all.append(r)
    recs_all.sort(key=lambda r: r.name)
    recs = [r for r in recs_all if r.m["found_pct"] >= MIN_FOUND_PCT]
    excluded = [r.clock for r in recs_all if r.m["found_pct"] < MIN_FOUND_PCT]
    charts: list[str] = []

    pd.DataFrame([{"recording": r.name, **r.m} for r in recs_all]).to_csv(doc / "recordings.csv", index=False, float_format="%.4g")
    bouts = pd.concat([r.bouts for r in recs], ignore_index=True)
    bouts.to_csv(doc / "bouts.csv", index=False, float_format="%.3f")
    frames = pd.concat([r.frames.assign(recording=r.name) for r in recs], ignore_index=True)
    frames["dt"] = frames.groupby("recording")["t"].diff().fillna(0)

    tables(doc, recs_all, recs, bouts, frames, excluded)
    main_charts(doc, recs, bouts, frames, charts)
    maps(doc, recs, bouts, frames, charts)
    details(doc, recs, bouts, charts)
    dynamics(doc, recs, bouts, charts)
    print(f"written {len(recs_all)} recordings ({len(excluded)} excluded), {len(bouts)} bouts, {len(charts)} charts to {doc}")


# ----------------------------------------------------------------------------------------
def tables(doc, recs_all, recs, bouts, frames, excluded):
    def label(r):
        return r.clock + (" (excluded)" if r.m["found_pct"] < MIN_FOUND_PCT else "")

    def table(title, cols):
        s = f"### {title}\n\n| Recording | " + " | ".join(c[0] for c in cols) + " |\n|---|" + "---:|" * len(cols) + "\n"
        for r in recs_all:
            s += f"| {label(r)} | " + " | ".join(fmt(r.m.get(k, np.nan), d) for _, k, d in cols) + " |\n"
        return s + "\n"

    md = [
        table("Tracking", [("duration (s)", "duration_s", 1), ("frames/s", "fps", 1), ("fish found (%)", "found_pct", 1), ("gaps > 1 s", "gaps_over_1s", 0),
                           ("longest gap (s)", "longest_gap_s", 1), ("jumps removed", "jumps_removed", 0), ("body length (mm)", "body_length_mm", 1)]),
        table("Speed", [("median (mm/s)", "speed_median_mm_s", 1), ("mean", "speed_mean_mm_s", 1), ("95th pct", "speed_p95_mm_s", 1), ("99th pct", "speed_p99_mm_s", 1),
                        ("max", "speed_max_mm_s", 1), ("min", "speed_min_mm_s", 1), ("max (BL/s)", "speed_max_bl_s", 1), ("path (m)", "path_m", 1),
                        ("tortuosity 10 s", "tortuosity_10s_median", 2), ("moving (%)", "moving_pct", 1)]),
        table("Swim bouts", [("bouts", "bouts", 0), ("per min", "bout_rate_per_min", 1), ("duration median (ms)", "bout_duration_median_ms", 0),
                             ("distance median (mm)", "bout_distance_median_mm", 1), ("peak speed median (mm/s)", "bout_peak_speed_median_mm_s", 1),
                             ("IBI median (s)", "ibi_median_s", 2), ("tail beat median (Hz)", "tail_beat_hz_median", 1), ("active phase (Hz)", "active_hz_median", 1),
                             ("passive phase (Hz)", "passive_hz_median", 1), ("small shifts /min", "micro_movements_per_min", 1)]),
        table("Turns and saccades", [("left", "turns_left", 0), ("right", "turns_right", 0), ("forward", "forward_bouts", 0), ("left share (%)", "left_turn_share_pct", 1),
                                     ("same direction as previous (%)", "turn_chaining_same_dir_pct", 1), ("turn median, abs (deg)", "turn_abs_median_deg", 1),
                                     ("> 90 deg", "large_turns", 0), ("escape-like", "escape_like_turns", 0), ("body saccades /min", "body_saccades_per_min", 1),
                                     ("ang. vel. 99th pct, abs (deg/s)", "ang_vel_abs_p99_deg_s", 0)]),
        table("Tail and body shape", [("tail median, abs (deg)", "tail_angle_abs_p50_deg", 1), ("tail 95th pct, abs", "tail_angle_abs_p95_deg", 1),
                                      ("tail max, abs", "tail_angle_abs_max_deg", 1), ("curvature 95th pct, abs (deg)", "curvature_abs_p95_deg", 1),
                                      ("local curvature 95th pct (rad/mm)", "curvature_local_max_p95_per_mm", 2), ("tail tip offset 95th pct (mm)", "tail_tip_lateral_abs_p95_mm", 1),
                                      ("C-bends", "c_bends", 0)]),
        table("Eyes (not reliable, see caveats)", [("measured (%)", "eyes_measured_pct", 1), ("left median (deg)", "eye_left_median_deg", 1), ("right median (deg)", "eye_right_median_deg", 1),
                                                   ("vergence median (deg)", "eye_vergence_median_deg", 1), ("eye distance (mm)", "eye_distance_median_mm", 2), ("eye saccades /min", "eye_saccades_per_min", 1)]),
        table("Rest", [("rests > 1 s", "rests_over_1s", 0), ("> 10 s", "rests_over_10s", 0), ("> 60 s", "rests_over_60s", 0), ("longest (s)", "longest_rest_s", 1)]),
        table("Place in the tank", [("wall distance median (mm)", "wall_dist_median_mm", 1), ("< 10 mm from wall (%)", "near_wall_10mm_pct", 1), ("< 20 mm (%)", "near_wall_20mm_pct", 1),
                                    ("along the wall, of < 20 mm (%)", "along_wall_pct_of_near", 1), ("central quarter (%)", "centre_quarter_pct", 1),
                                    ("NE (%)", "quadrant_NE_pct", 1), ("NW (%)", "quadrant_NW_pct", 1), ("SE (%)", "quadrant_SE_pct", 1), ("SW (%)", "quadrant_SW_pct", 1)]),
    ]
    sp = frames["speed"].to_numpy()
    q = lambda v, p: np.nanquantile(np.asarray(v, float), p)  # noqa: E731
    tracked = sum(r.m["tracked_s"] for r in recs)
    dh = bouts["heading_change_deg"]
    nl, nr = (bouts["direction"] == "left").sum(), (bouts["direction"] == "right").sum()
    pooled = [
        ("recordings", f"{len(recs)}"), ("tracked time", f"{tracked / 60:.1f} min"), ("path", f"{sum(r.m['path_m'] for r in recs):.1f} m"),
        ("bouts", f"{len(bouts)} ({60 * len(bouts) / tracked:.1f} per min)"),
        ("speed median / 95th / 99th pct / max", f"{q(sp, .5):.1f} / {q(sp, .95):.1f} / {q(sp, .99):.1f} / {np.nanmax(sp):.1f} mm/s"),
        ("bout duration median (5th-95th pct)", f"{q(bouts.duration_ms, .5):.0f} ms ({q(bouts.duration_ms, .05):.0f}-{q(bouts.duration_ms, .95):.0f})"),
        ("bout distance median (5th-95th pct)", f"{q(bouts.distance_mm, .5):.1f} mm ({q(bouts.distance_mm, .05):.1f}-{q(bouts.distance_mm, .95):.1f})"),
        ("inter-bout interval median (5th-95th pct)", f"{q(bouts.ibi_s, .5):.2f} s ({q(bouts.ibi_s, .05):.2f}-{q(bouts.ibi_s, .95):.2f})"),
        ("peak speed per bout median / max", f"{q(bouts.peak_speed_mm_s, .5):.1f} / {bouts.peak_speed_mm_s.max():.1f} mm/s"),
        ("tail beat frequency, whole bout / active / passive phase (median)", f"{q(bouts.tail_beat_hz, .5):.1f} / {q(bouts.active_hz, .5):.1f} / {q(bouts.passive_hz, .5):.1f} Hz"),
        ("heading change per bout, median abs (95th pct)", f"{q(dh.abs(), .5):.1f} deg ({q(dh.abs(), .95):.1f})"),
        ("left turns of all turns", f"{100 * nl / (nl + nr):.1f} % ({nl} left, {nr} right)"),
        ("angular velocity, abs 99th pct / max", f"{q(frames.ang_vel.abs(), .99):.0f} / {frames.ang_vel.abs().max():.0f} deg/s"),
        ("tail angle, abs median / 95th pct / max", f"{q(frames["tail"].abs(), .5):.1f} / {q(frames["tail"].abs(), .95):.1f} / {frames["tail"].abs().max():.1f} deg"),
        ("distance to the wall, median", f"{q(frames.wall_dist, .5):.1f} mm"),
    ]
    md.append("### All recordings together\n\n" + (f"Without the recordings where the fish was found in fewer than {MIN_FOUND_PCT:.0f} % of the frames ({', '.join(excluded)}).\n\n" if excluded else "")
              + "| Metric | Value |\n|---|---:|\n" + "".join(f"| {k} | {v} |\n" for k, v in pooled))
    (doc / "report_tables.md").write_text("".join(md), encoding="utf-8")


# ----------------------------------------------------------------------------------------
def main_charts(doc, recs, bouts, frames, charts):
    sp = frames["speed"]
    hist(sp[sp > 0], 0.1, 500, 60, "Speed (all tracked frames)", "speed (mm/s, log scale)", doc, "speed_hist", charts, logx=True, note=f"bout onset {fa.BOUT_ON:g} mm/s")
    hist(bouts.duration_ms, 0, 1500, 60, "Bout duration", "duration (ms)", doc, "bout_duration_hist", charts)
    hist(bouts.distance_mm, 0, 40, 80, "Distance per bout", "distance (mm)", doc, "bout_distance_hist", charts)
    hist(bouts.peak_speed_mm_s, 0, 150, 75, "Peak speed per bout", "peak speed (mm/s)", doc, "bout_peak_speed_hist", charts)
    hist(bouts.ibi_s, 0.1, 30, 60, "Inter-bout interval (start to start)", "interval (s, log scale)", doc, "ibi_hist", charts, logx=True)
    hist(bouts.heading_change_deg, -180, 180, 72, "Heading change per bout (+ left, - right)", "heading change (deg)", doc, "turn_angle_hist", charts)
    hist(bouts.peak_ang_vel_deg_s, 0, 3000, 60, "Peak angular velocity per bout", "angular velocity (deg/s)", doc, "bout_ang_vel_hist", charts)
    hist(bouts.tail_beat_hz, 0, 30, 30, "Tail beat frequency per bout (whole bout)", "frequency (Hz)", doc, "tail_beat_hist", charts)
    hist(frames["tail"], -90, 90, 90, "Tail angle (all frames with the body measured)", "tail angle (deg, + bent to the right)", doc, "tail_angle_hist", charts)
    hist(frames.curv_signed, -120, 120, 80, "Body curvature, head to tail", "curvature (deg)", doc, "curvature_hist", charts)
    hist(frames.eye_l - frames.eye_r, -60, 60, 60, "Eye vergence (left minus right eye angle; unreliable)", "vergence (deg)", doc, "eye_vergence_hist", charts)
    hist(frames.wall_dist, 0, 225, 45, "Distance to the nearest wall (all frames)", "distance (mm)", doc, "wall_distance_hist", charts)

    # tracks, small multiples coloured by speed
    cols = 5
    rows = int(np.ceil(len(recs) / cols))
    fig, axs = plt.subplots(rows, cols, figsize=(cols * 2.6, rows * 2.8))
    for ax in axs.flat:
        ax.axis("off")
    for ax, r in zip(axs.flat, recs):
        f = r.frames
        ax.axis("on")
        ax.scatter(f.x, f.y, c=np.sqrt(np.clip(f.speed, 0, 100) / 100), cmap=RAMP, s=0.15, linewidths=0, rasterized=True)
        ax.set_xlim(-fa.HALF, fa.HALF), ax.set_ylim(-fa.HALF, fa.HALF), ax.set_aspect("equal")
        ax.set_xticks([]), ax.set_yticks([]), ax.grid(False)
        for s in ax.spines.values():
            s.set_visible(True), s.set_color(INK2)
        ax.set_title(f"{r.clock}  {r.m['duration_s']:.0f} s  {r.m['path_m']:.1f} m", fontsize=8.5)
    fig.suptitle("Tracks in the 450 mm tank (north up; darker = faster)", x=0.01, ha="left", fontsize=10.5)
    save(fig, doc, "tracks", charts)

    # activity over time: bout rate and moving share per minute, across the afternoon
    fig, ax = plt.subplots(figsize=(8.6, 3.0))
    for r in recs:
        b = r.bouts
        if not len(b):
            continue
        edges = np.arange(0, r.m["duration_s"] + 60, 60)
        c, _ = np.histogram(b.t_start_s, edges)
        ax.plot(r.start_min + (edges[:-1] + 30) / 60, c, color=BLUE)
    ax.set(title="Bouts per minute over the afternoon (1 min bins)", xlabel="minutes since 15:00", ylabel="bouts per minute", ylim=(0, None))
    save(fig, doc, "activity_over_time", charts)

    fig, ax = plt.subplots(figsize=(8.6, 3.0))
    for r in recs:
        f = r.frames
        g = f.groupby((f.t // 60).astype(int))["speed"]
        ax.plot(r.start_min + (g.quantile(0.95).index + 0.5), g.quantile(0.95).values, color=BLUE)
    ax.set(title="95th percentile of speed per minute", xlabel="minutes since 15:00", ylabel="speed (mm/s)", ylim=(0, None))
    save(fig, doc, "speed_p95_over_time", charts)

    # example traces: 20 s with many bouts in the longest recording, bouts shaded
    r = max(recs, key=lambda r: r.m["duration_s"])
    f, b = r.frames, r.bouts
    starts = b.t_start_s.to_numpy()
    counts = [np.sum((starts >= s) & (starts < s + 20)) for s in np.arange(0, f.t.iloc[-1] - 20, 5)]
    t0 = 5 * int(np.argmax(counts))
    sel = (f.t >= t0) & (f.t < t0 + 20)
    for name, col, yl, title in (("example_speed", "speed", "speed (mm/s)", "Speed"), ("example_tail", "tail", "tail angle (deg)", "Tail angle")):
        fig, ax = plt.subplots(figsize=(8.6, 3.0))
        ax.plot(f.t[sel], f[col][sel], color=BLUE, linewidth=1.0)
        on = b[(b.t_start_s >= t0) & (b.t_start_s < t0 + 20)].t_start_s
        lo, hi = ax.get_ylim()
        ax.plot(on, np.full(len(on), lo + 0.02 * (hi - lo)), linestyle="none", marker="|", markersize=9, color=ORANGE, label="bout onset")
        ax.legend(fontsize=8, loc="upper left")
        ax.set(title=f"{title}, {r.clock}, 20 s with many bouts", xlabel="time in recording (s)", ylabel=yl)
        save(fig, doc, name, charts)
    # one bout, tail angle and speed in two stacked panels sharing time
    bb = b[(b.t_start_s >= t0) & (b.tail_beats >= 3)].iloc[0] if ((b.t_start_s >= t0) & (b.tail_beats >= 3)).any() else b.iloc[0]
    sel = (f.t >= bb.t_start_s - 0.15) & (f.t <= bb.t_end_s + 0.15)
    fig, (a1, a2) = plt.subplots(2, 1, figsize=(6.0, 4.2), sharex=True)
    a1.plot(f.t[sel] - bb.t_start_s, f.speed[sel], color=BLUE, marker="o", markersize=2.5)
    a1.axvline(bb.active_ms / 1000, color=INK2, linewidth=0.8, linestyle="--")
    a1.set(title=f"One bout, {r.clock} at {bb.t_start_s:.1f} s (dashed: speed peak = end of active phase)", ylabel="speed (mm/s)")
    a2.plot(f.t[sel] - bb.t_start_s, f["tail"][sel], color=ORANGE, marker="o", markersize=2.5)
    a2.axvline(bb.active_ms / 1000, color=INK2, linewidth=0.8, linestyle="--")
    a2.set(xlabel="time from bout onset (s)", ylabel="tail angle (deg)")
    save(fig, doc, "example_bout_tail", charts)


# ----------------------------------------------------------------------------------------
def maps(doc, recs, bouts, frames, charts):
    edges = np.arange(-fa.HALF, fa.HALF + MAP_BIN_MM / 2, MAP_BIN_MM)
    ok = np.isfinite(frames.x) & np.isfinite(frames.y)
    fx, fy, dt = frames.x[ok], frames.y[ok], frames.dt[ok]
    time, _, _ = np.histogram2d(fx, fy, [edges, edges], weights=dt)
    total = time.sum()

    def show(grid, title, label, name, norm=None, vmin=None, vmax=None, note=""):
        fig, ax = plt.subplots(figsize=(5.4, 4.6))
        im = ax.pcolormesh(edges, edges, grid.T, cmap=RAMP, norm=norm, vmin=None if norm else vmin, vmax=None if norm else vmax, shading="flat")
        tank_axes(ax)
        ax.set_title(title)
        cb = fig.colorbar(im, ax=ax, shrink=0.85)
        cb.set_label(label, color=INK2)
        cb.outline.set_visible(False)
        if note:
            ax.text(0, -0.2, note, transform=ax.transAxes, fontsize=7.5, color=INK2, va="top")
        save(fig, doc, name, charts)

    share = np.where(time > 0, 100.0 * time / total, np.nan)
    show(share, "Where the fish was: share of time", "% of tracked time per cell (log scale)", "map_occupancy",
         norm=LogNorm(vmin=max(np.nanmin(share), 1e-3), vmax=np.nanmax(share)), note=f"{MAP_BIN_MM:g} mm cells, all {len(recs)} recordings pooled; grey: never visited")

    sp = frames.speed[ok]
    good = np.isfinite(sp)
    ssum, _, _ = np.histogram2d(fx[good], fy[good], [edges, edges], weights=(sp * dt)[good])
    tsum, _, _ = np.histogram2d(fx[good], fy[good], [edges, edges], weights=dt[good])
    mean_speed = np.where(tsum >= MAP_MIN_S, ssum / np.maximum(tsum, 1e-9), np.nan)
    show(mean_speed, "Mean speed per area (all time, rests included)", "mean speed (mm/s)", "map_speed", vmin=0,
         note=f"cells with at least {MAP_MIN_S:g} s of tracking")
    mv = good & frames.in_bout[ok].to_numpy()
    ssum, _, _ = np.histogram2d(fx[mv], fy[mv], [edges, edges], weights=(sp * dt)[mv])
    tsum, _, _ = np.histogram2d(fx[mv], fy[mv], [edges, edges], weights=dt[mv])
    swim_speed = np.where(tsum >= MAP_MIN_S, ssum / np.maximum(tsum, 1e-9), np.nan)
    show(swim_speed, "Mean speed per area while swimming (bout frames only)", "mean speed in bouts (mm/s)", "map_speed_swimming", vmin=0,
         note=f"cells with at least {MAP_MIN_S:g} s of swimming")

    b = bouts[np.isfinite(bouts.x_mm)]
    cnt, _, _ = np.histogram2d(b.x_mm, b.y_mm, [edges, edges])
    dsum, _, _ = np.histogram2d(b.x_mm, b.y_mm, [edges, edges], weights=b.distance_mm)
    dmean = np.where(cnt >= MAP_MIN_BOUTS, dsum / np.maximum(cnt, 1), np.nan)
    show(dmean, "Distance moved per bout, by where the bout started", "mean distance per bout (mm)", "map_bout_distance", vmin=0,
         note=f"cells with at least {MAP_MIN_BOUTS} bouts")
    psum, _, _ = np.histogram2d(b.x_mm, b.y_mm, [edges, edges], weights=b.peak_speed_mm_s)
    show(np.where(cnt >= MAP_MIN_BOUTS, psum / np.maximum(cnt, 1), np.nan), "Peak speed per bout, by where the bout started", "mean peak speed (mm/s)",
         "map_bout_peak_speed", vmin=0, note=f"cells with at least {MAP_MIN_BOUTS} bouts")
    bt = b[b.heading_change_deg.notna()]
    c2, _, _ = np.histogram2d(bt.x_mm, bt.y_mm, [edges, edges])
    tsum2, _, _ = np.histogram2d(bt.x_mm, bt.y_mm, [edges, edges], weights=bt.heading_change_deg.abs())
    show(np.where(c2 >= MAP_MIN_BOUTS, tsum2 / np.maximum(c2, 1), np.nan), "Turn per bout, by where the bout started", "mean heading change, abs (deg)",
         "map_bout_turn", vmin=0, note=f"cells with at least {MAP_MIN_BOUTS} bouts")
    rate = np.where(time >= MAP_MIN_S, 60.0 * cnt / np.maximum(time, 1e-9), np.nan)
    show(rate, "Bout rate per area", "bouts per minute spent in the cell", "map_bout_rate", vmin=0, note=f"cells with at least {MAP_MIN_S:g} s of tracking")

    # per-recording occupancy
    cols = 5
    rows = int(np.ceil(len(recs) / cols))
    fig, axs = plt.subplots(rows, cols, figsize=(cols * 2.6, rows * 2.8))
    for ax in axs.flat:
        ax.axis("off")
    for ax, r in zip(axs.flat, recs):
        f = r.frames
        k = np.isfinite(f.x)
        d = f.t.diff().fillna(0)
        g, _, _ = np.histogram2d(f.x[k], f.y[k], [edges, edges], weights=d[k])
        g = np.where(g > 0, 100 * g / g.sum(), np.nan)
        ax.axis("on")
        ax.pcolormesh(edges, edges, g.T, cmap=RAMP, norm=LogNorm(vmin=1e-2, vmax=10), shading="flat")
        ax.set_xlim(-fa.HALF, fa.HALF), ax.set_ylim(-fa.HALF, fa.HALF), ax.set_aspect("equal")
        ax.set_xticks([]), ax.set_yticks([]), ax.grid(False)
        for s in ax.spines.values():
            s.set_visible(True), s.set_color(INK2)
        ax.set_title(f"{r.clock}  {r.m['duration_s']:.0f} s", fontsize=8.5)
    fig.suptitle("Share of time per 15 mm cell, each recording (log scale 0.01-10 %; grey: not visited)", x=0.01, ha="left", fontsize=10.5)
    save(fig, doc, "map_occupancy_per_recording", charts)


# ----------------------------------------------------------------------------------------
def details(doc, recs, bouts, charts):
    md = []
    rng = np.random.default_rng(1)
    by = {r.name: r.bouts.reset_index(drop=True) for r in recs if len(r.bouts)}
    dirn = {"left": 1, "right": -1, "forward": 0, "unknown": 9}

    # direction check: sign of heading change against the turn of the path between bouts
    agree = compared = 0
    for b in by.values():
        x, y, t, d, dh = b.x_mm.to_numpy(), b.y_mm.to_numpy(), b.t_start_s.to_numpy(), b.direction.map(dirn).to_numpy(), b.heading_change_deg.to_numpy()
        for i in range(2, len(b)):
            if d[i - 1] in (0, 9):
                continue
            ax_, ay_, bx_, by_ = x[i - 1] - x[i - 2], y[i - 1] - y[i - 2], x[i] - x[i - 1], y[i] - y[i - 1]
            if np.hypot(ax_, ay_) < 3 or np.hypot(bx_, by_) < 3 or t[i] - t[i - 2] > 4:
                continue
            compared += 1
            agree += (ax_ * by_ - ay_ * bx_ > 0) == (dh[i - 1] > 0)
    md.append(f"## Direction check\n\nThe sign of the heading change per bout agrees with the turn of the path between consecutive bouts (y up, counter-clockwise = left) "
              f"in {100 * agree / compared:.1f} % of {compared} turns, so positive heading change is a left turn.\n\n")

    # runs of turns
    def sequences(skip_forward):
        seqs = []
        for name, b in by.items():
            cur, last = [], np.nan
            for row in b.itertuples():
                d = dirn[row.direction]
                pause = np.isfinite(last) and row.t_start_s - last > RUN_BREAK_S
                last = row.t_end_s
                if pause or d == 9 or (d == 0 and not skip_forward):
                    if cur:
                        seqs.append((name, cur))
                    cur = []
                if d in (1, -1):
                    cur.append(d)
            if cur:
                seqs.append((name, cur))
        return seqs

    def run_hist(seqs, direction):
        h = np.zeros(6)
        for _, s in seqs:
            i = 0
            while i < len(s):
                j = i
                while j < len(s) and s[j] == s[i]:
                    j += 1
                if s[i] == direction:
                    h[min(j - i, 6) - 1] += 1
                i = j
        return h

    def same_share(seqs):
        same = sum(sum(1 for i in range(1, len(s)) if s[i] == s[i - 1]) for _, s in seqs)
        pairs = sum(len(s) - 1 for _, s in seqs)
        return 100 * same / max(pairs, 1), pairs

    labels = ["1", "2", "3", "4", "5", "6+"]
    md.append(f"## Runs of turns in the same direction\n\nTurns: bouts with a heading change above {fa.TURN_MIN_DEG:g} deg. A run ends at a turn the other way, at a pause over "
              f"{RUN_BREAK_S:g} s and, in the strict count, at a forward bout. Shuffled: each recording's turns in random order, put back into the same sequence lengths "
              f"({SHUFFLES} shuffles); this keeps the left/right balance and is what a fish without memory of its last turn would do.\n\n")
    for skip in (False, True):
        seqs = sequences(skip)
        L, R = run_hist(seqs, 1), run_hist(seqs, -1)
        obs, pairs = same_share(seqs)
        pool = {}
        for name, s in seqs:
            pool.setdefault(name, []).extend(s)
        LS, RS, ss = np.zeros(6), np.zeros(6), 0.0
        for _ in range(SHUFFLES):
            sh_pool = {k: list(rng.permutation(v)) for k, v in pool.items()}
            pos = {k: 0 for k in pool}
            sh = []
            for name, s in seqs:
                sh.append((name, sh_pool[name][pos[name]:pos[name] + len(s)]))
                pos[name] += len(s)
            LS += run_hist(sh, 1) / SHUFFLES
            RS += run_hist(sh, -1) / SHUFFLES
            ss += same_share(sh)[0] / SHUFFLES
        p = lambda h: 100 * h / h.sum()  # noqa: E731
        mean_len = lambda h: float(np.sum(np.arange(1, 7) * h) / h.sum())  # noqa: E731
        md.append(f"### {'Forward bouts skipped' if skip else 'Strict (a forward bout ends a run)'}\n\n"
                  f"Consecutive turns in the same direction: **{obs:.1f} %** of {pairs} pairs (shuffled: {ss:.1f} %). "
                  f"Mean run length (6+ counted as 6): left {mean_len(L):.2f}, right {mean_len(R):.2f} (shuffled {mean_len(LS):.2f}, {mean_len(RS):.2f}).\n\n"
                  "| run length | left runs | % of left runs | shuffled % | right runs | % of right runs | shuffled % |\n|---|---:|---:|---:|---:|---:|---:|\n"
                  + "".join(f"| {labels[i]} | {L[i]:.0f} | {p(L)[i]:.1f} | {p(LS)[i]:.1f} | {R[i]:.0f} | {p(R)[i]:.1f} | {p(RS)[i]:.1f} |\n" for i in range(6)) + "\n")
        bars(labels, {"left": p(L), "left shuffled": p(LS), "right": p(R), "right shuffled": p(RS)},
             "Runs of turns in the same direction" + (" (forward bouts skipped)" if skip else " (strict)"), "turns in a row", "% of runs",
             doc, "turn_runs_skip_forward" if skip else "turn_runs", charts)
    seqs = sequences(True)
    allturns = np.concatenate([s for _, s in seqs])
    pl = np.mean(allturns == 1)
    chance = 100 * (pl ** 2 + (1 - pl) ** 2)
    lag = []
    for k in range(1, 11):
        same = sum(np.sum(np.array(s[k:]) == np.array(s[:-k])) for _, s in seqs if len(s) > k)
        pairs = sum(len(s) - k for _, s in seqs if len(s) > k)
        lag.append(100 * same / pairs)
    md.append("Same direction as the turn k turns before (forward bouts skipped): " + ", ".join(f"k={k + 1} {v:.1f} %" for k, v in enumerate(lag)) + f" (chance {chance:.1f} %).\n\n")
    fig, ax = plt.subplots(figsize=(6.0, 3.2))
    ax.plot(range(1, 11), lag, color=BLUE, marker="o", markersize=4, label="observed")
    ax.axhline(chance, color=INK2, linestyle="--", linewidth=1, label="chance")
    ax.set(title="Same turn direction as k turns earlier", xlabel="k (turns back, forward bouts skipped)", ylabel="% same direction", ylim=(40, 100))
    ax.legend(fontsize=8)
    save(fig, doc, "turn_same_direction_by_lag", charts)

    # does every bout turn?
    a = bouts.heading_change_deg.abs().dropna().to_numpy()
    sh = lambda lo, hi: 100 * np.mean((a >= lo) & (a < hi))  # noqa: E731
    md.append(f"## Does every bout turn?\n\n| heading change per bout | share of bouts |\n|---|---:|\n| below 5 deg | {sh(0, 5):.1f} % |\n| below 10 deg (forward bouts) | {sh(0, 10):.1f} % |\n"
              f"| 10-30 deg | {sh(10, 30):.1f} % |\n| 30-90 deg | {sh(30, 90):.1f} % |\n| above 90 deg | {sh(90, 1e9):.1f} % |\n\nMedian {np.median(a):.1f} deg of {len(a)} bouts.\n\n")
    hist(a, 0, 120, 60, "Heading change per bout, absolute", "heading change, abs (deg)", doc, "abs_turn_hist", charts)

    # left vs right angles
    left = bouts.heading_change_deg[bouts.direction == "left"].to_numpy()
    right = -bouts.heading_change_deg[bouts.direction == "right"].to_numpy()
    ks = stats.ks_2samp(left, right)
    mw = stats.mannwhitneyu(left, right)
    row = lambda n_, v: f"| {n_} | {len(v)} | {np.median(v):.1f} | {np.mean(v):.1f} | {np.quantile(v, .25):.1f} | {np.quantile(v, .75):.1f} | {np.quantile(v, .95):.1f} |\n"  # noqa: E731
    md.append("## Turn angles, left and right\n\n| | turns | median (deg) | mean | 25th pct | 75th pct | 95th pct |\n|---|---:|---:|---:|---:|---:|---:|\n"
              + row("left", left) + row("right", right)
              + f"\nKolmogorov-Smirnov: D = {ks.statistic:.3f}, p = {ks.pvalue:.2g}. Mann-Whitney U: p = {mw.pvalue:.2g}. "
              "Bouts are pooled over recordings and not independent, so the p values overstate the certainty.\n\n")
    densities({"left": left, "right": right}, 10, 130, 24, "Turn angle of left and right turns", "turn angle (deg)", doc, "turn_angle_left_right", charts)

    # by wall distance
    wb = [0, 10, 20, 40, 80, 230]
    wn = ["0-10", "10-20", "20-40", "40-80", ">80"]
    rows, turn_med, dist_med = [], [], []
    for k in range(5):
        sel = bouts[(bouts.wall_dist_mm >= wb[k]) & (bouts.wall_dist_mm < wb[k + 1]) & (bouts.direction != "unknown")]
        turns = sel[sel.direction.isin(["left", "right"])]
        aw = awn = 0
        if k < 3:
            for name, b in by.items():
                x, y, t = b.x_mm.to_numpy(), b.y_mm.to_numpy(), b.t_start_s.to_numpy()
                for i in range(1, len(b)):
                    w = b.wall_dist_mm[i]
                    if not (wb[k] <= w < wb[k + 1]) or b.direction[i] not in ("left", "right") or t[i] - t[i - 1] >= 3:
                        continue
                    tx, ty = x[i] - x[i - 1], y[i] - y[i - 1]
                    if np.hypot(tx, ty) < 2:
                        continue
                    dx, dy = fa.HALF - abs(x[i]), fa.HALF - abs(y[i])
                    nx, ny = (np.sign(x[i]), 0.0) if dx < dy else (0.0, np.sign(y[i]))
                    if tx * nx + ty * ny < 0:
                        continue
                    wall_left = tx * ny - ty * nx > 0
                    awn += 1
                    aw += wall_left != (b.direction[i] == "left")
        tm, dm = turns.heading_change_deg.abs().median(), sel.distance_mm.median()
        turn_med.append(tm)
        dist_med.append(dm)
        rows.append(f"| {wn[k]} | {len(sel)} | {100 * len(turns) / max(len(sel), 1):.1f} | {100 * (turns.direction == 'left').mean():.1f} | {tm:.1f} | {dm:.1f} | "
                    f"{sel.active_mm.median():.1f} | {sel.passive_mm.median():.1f} | {sel.duration_ms.median():.0f} | {sel.peak_speed_mm_s.median():.1f} | "
                    + (f"{100 * aw / awn:.1f} (n={awn})" if awn else "-") + " |\n")
    md.append("## By distance to the wall\n\nDistance from the bout start to the nearest wall. Turning away: of the turns starting within 40 mm of a wall while travelling towards it "
              "or along it, the share that turns away from the wall.\n\n| wall distance (mm) | bouts | turns (%) | left of turns (%) | turn median, abs (deg) | distance median (mm) | "
              "active distance median | passive distance median | duration median (ms) | peak speed median (mm/s) | turning away (%) |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n"
              + "".join(rows) + "\n")
    bars(wn, {"median turn": turn_med}, "Turn angle by distance to the wall", "distance to the nearest wall (mm)", "median turn, abs (deg)", doc, "wall_turn_angle", charts)
    bars(wn, {"median distance": dist_med}, "Distance per bout by distance to the wall", "distance to the nearest wall (mm)", "median distance per bout (mm)", doc, "wall_bout_distance", charts)
    tb = bouts[bouts.direction.isin(["left", "right"])]
    densities({f"{wn[k]} mm": tb.heading_change_deg.abs()[(tb.wall_dist_mm >= wb[k]) & (tb.wall_dist_mm < wb[k + 1])] for k in range(5)}, 10, 130, 12,
              "Turn angle by distance to the wall", "turn angle (deg)", doc, "wall_turn_angle_dist", charts, ylabel="% of turns")
    densities({f"{wn[k]} mm": bouts.distance_mm[(bouts.wall_dist_mm >= wb[k]) & (bouts.wall_dist_mm < wb[k + 1])] for k in range(5)}, 0, 30, 30,
              "Distance per bout by distance to the wall", "distance per bout (mm)", doc, "wall_bout_distance_dist", charts)

    # active and passive phase
    q = lambda c, p: np.nanquantile(bouts[c].to_numpy(float), p)  # noqa: E731
    rng3 = lambda c, d: f"{q(c, .5):.{d}f} ({q(c, .05):.{d}f}-{q(c, .95):.{d}f})"  # noqa: E731
    share_act = 100 * bouts.active_mm / bouts.distance_mm.replace(0, np.nan)
    md.append("## Active and passive phase of a bout\n\nActive: from the bout onset to the speed peak (the fish accelerates). Passive: from the peak to the end (it slows down). "
              f"Tail beats: half the sign changes of the tail angle around its median within the phase (changes within +-{fa.TAIL_JITTER_DEG:g} deg ignored).\n\n"
              "| | active | passive |\n|---|---:|---:|\n"
              f"| duration median (5th-95th pct), ms | {rng3('active_ms', 0)} | {rng3('passive_ms', 0)} |\n"
              f"| distance median (5th-95th pct), mm | {rng3('active_mm', 1)} | {rng3('passive_mm', 1)} |\n"
              f"| tail beats per bout, median (mean) | {q('active_beats', .5):.1f} ({bouts.active_beats.mean():.2f}) | {q('passive_beats', .5):.1f} ({bouts.passive_beats.mean():.2f}) |\n"
              f"| tail beat frequency median (5th-95th pct), Hz | {rng3('active_hz', 1)} | {rng3('passive_hz', 1)} |\n\n"
              f"Share of the bout distance covered in the active phase: median {share_act.median():.1f} %. "
              f"Bouts with no full tail beat in the passive phase: {100 * (bouts.passive_beats < 0.5).mean():.1f} %. "
              f"Bouts with the tail still bent more than {fa.TAIL_ACTIVE_DEG:g} deg from its median after the speed peak: {100 * (bouts.tail_end_ms > bouts.active_ms).mean():.1f} %; "
              f"the last such frame comes a median {bouts.tail_end_ms.median():.0f} ms after the onset.\n\n")
    tbh = np.bincount(np.minimum(bouts.tail_beats.to_numpy(int), 7), minlength=8) / len(bouts) * 100
    md.append("Full tail beats per bout: " + ", ".join(f"{'>=' if k == 7 else ''}{k}: {v:.1f} %" for k, v in enumerate(tbh)) + ".\n\n")
    densities({"active": bouts.active_ms, "passive": bouts.passive_ms}, 0, 800, 40, "Duration of the active and passive phase", "duration (ms)", doc, "phase_duration", charts)
    densities({"active": bouts.active_mm, "passive": bouts.passive_mm}, 0, 25, 50, "Distance in the active and passive phase", "distance (mm)", doc, "phase_distance", charts)
    densities({"active": bouts.active_hz, "passive": bouts.passive_hz}, 0, 30, 30, "Tail beat frequency in the active and passive phase", "tail beat frequency (Hz)", doc, "phase_beat_hz", charts)
    g = [str(k) if k < 7 else ">=7" for k in range(8)]
    hb = lambda c: np.bincount(np.minimum(bouts[c].dropna().to_numpy().astype(int), 7), minlength=8) / bouts[c].notna().sum() * 100  # noqa: E731
    bars(g, {"whole bout": tbh, "active": hb("active_beats"), "passive": hb("passive_beats")}, "Tail beats per bout", "full tail beats", "% of bouts", doc, "tail_beats_per_bout", charts)
    fig, ax = plt.subplots(figsize=(5.4, 4.0))
    ax.scatter(bouts.active_mm, bouts.passive_mm, s=2, color=BLUE, alpha=0.3, linewidths=0)
    ax.set(title="Passive against active distance per bout", xlabel="active distance (mm)", ylabel="passive distance (mm)", xlim=(0, 25), ylim=(0, 25))
    r_ = stats.spearmanr(bouts.active_mm, bouts.passive_mm, nan_policy="omit")
    ax.text(0.98, 0.95, f"Spearman r = {r_.statistic:.2f}", transform=ax.transAxes, ha="right", color=INK2, fontsize=8)
    save(fig, doc, "phase_active_vs_passive", charts)
    md.append(f"Passive against active distance per bout: Spearman r = {r_.statistic:.2f}.\n\n")

    # change over time
    md.append(f"## Change over time\n\nBouts in {TIME_BIN_S:g} s bins over the afternoon (x: minutes since 15:00); each point is the mean of the bouts in the bin (at least 5).\n\n")
    series = {"distance_mm": ("Distance per bout", "mean distance per bout (mm)", "time_bout_distance"),
              "abs_turn": ("Heading change per bout", "mean heading change, abs (deg)", "time_bout_turn"),
              "duration_ms": ("Bout duration", "mean bout duration (ms)", "time_bout_duration"),
              "rate": ("Bouts per minute", "bouts per minute", "time_bout_rate")}
    for col, (title, yl, name) in series.items():
        fig, ax = plt.subplots(figsize=(8.6, 3.0))
        for r in recs:
            b = r.bouts.assign(abs_turn=r.bouts.heading_change_deg.abs()) if len(r.bouts) else None
            if b is None:
                continue
            binn = (b.t_start_s // TIME_BIN_S).astype(int)
            gr = b.groupby(binn)
            if col == "rate":
                v = gr.size() * 60 / TIME_BIN_S
            else:
                v = gr[col].mean().where(gr.size() >= 5)
            ax.plot(r.start_min + (v.index + 0.5) * TIME_BIN_S / 60, v.values, color=BLUE)
        ax.set(title=f"{title} over the afternoon ({TIME_BIN_S:g} s bins)", xlabel="minutes since 15:00", ylabel=yl, ylim=(0, None))
        save(fig, doc, name, charts)
    # correlation with clock time across recordings
    per = pd.DataFrame([{"t": r.start_min + r.m["duration_s"] / 120, "rate": r.m["bout_rate_per_min"], "dist": r.m["bout_distance_median_mm"],
                         "dur": r.m["bout_duration_median_ms"], "turn": r.m["turn_abs_median_deg"]} for r in recs])
    md.append("Across recordings, Spearman correlation of the recording's median with its time of day: "
              + ", ".join(f"{lab} r = {stats.spearmanr(per.t, per[c]).statistic:.2f} (p = {stats.spearmanr(per.t, per[c]).pvalue:.2g})"
                          for c, lab in (("rate", "bout rate"), ("dist", "distance per bout"), ("dur", "bout duration"), ("turn", "turn per bout"))) + ".\n\n")

    md.append(f"### Periodic changes\n\nAutocorrelation of the per-bin means ({ACF_BIN_S:g} s bins, linear trend removed) in recordings of at least {ACF_MIN_REC_S / 60:g} min, up to half the "
              "recording. Without a periodic change it stays within +-2/sqrt(bins) (95 % bound); a change with period P shows as a peak at lag P.\n\n"
              "| recording | measure | bins | 95 % bound | largest beyond 1 min (lag) | lags beyond the bound (of those beyond 1 min) |\n|---|---|---:|---:|---|---:|\n")
    for r in recs:
        b = r.bouts
        if r.m["duration_s"] < ACF_MIN_REC_S or not len(b):
            continue
        nb = int(b.t_start_s.max() // ACF_BIN_S)
        binn = (b.t_start_s // ACF_BIN_S).astype(int)
        fig, ax = plt.subplots(figsize=(8.6, 3.0))
        for k, (col, lab) in enumerate((("distance_mm", "distance"), ("abs_turn", "abs turn"), ("duration_ms", "duration"))):
            bb = b.assign(abs_turn=b.heading_change_deg.abs())
            gr = bb.groupby(binn)[col]
            s = gr.mean().where(gr.count() >= 2).reindex(range(nb)).to_numpy()
            fin = np.isfinite(s)
            idx = np.arange(nb)
            sl, ic = np.polyfit(idx[fin], s[fin], 1)
            s = s - (ic + sl * idx)
            s = s - np.nanmean(s)
            var = np.nanmean(s ** 2)
            lags = np.arange(1, nb // 2 + 1)
            acf = np.array([np.nanmean(s[:-L] * s[L:]) / var for L in lags])
            bound = 2 / np.sqrt(fin.sum())
            beyond = lags * ACF_BIN_S > 60
            best = int(np.nanargmax(np.where(beyond, acf, -np.inf)))
            md.append(f"| {r.clock} | {lab} per bout | {fin.sum()} | {bound:.2f} | {acf[best]:.2f} ({lags[best] * ACF_BIN_S / 60:.1f} min) | "
                      f"{int(np.sum(np.abs(acf[beyond]) > bound))} of {int(beyond.sum())} |\n")
            ax.plot(lags * ACF_BIN_S / 60, acf, color=SERIES[k], label=lab)
        ax.axhspan(-bound, bound, color=GRID, alpha=0.7, linewidth=0, label="95 % bound")
        ax.set(title=f"Autocorrelation of per-bout measures, {r.clock} ({ACF_BIN_S:g} s bins, trend removed)", xlabel="lag (min)", ylabel="autocorrelation", ylim=(-0.6, 1))
        ax.legend(fontsize=8, ncols=4)
        save(fig, doc, f"acf_{r.name}", charts)
    md.append("\n")
    (doc / "details.md").write_text("".join(md), encoding="utf-8")


# ----------------------------------------------------------------------------------------
NORM_PTS = 51            # samples of a time-normalised bout or inter-bout period
IBP_TURN_DEG = 10.0      # an inter-bout period with a larger net heading change is a turn
IBP_PAD = 3              # frames left out at both ends of an inter-bout period (the bout's heading window)


def _resample(v, n=NORM_PTS):
    v = np.asarray(v, float)
    if len(v) < 2 or not np.isfinite(v).all():
        return None
    return np.interp(np.linspace(0, 1, n), np.linspace(0, 1, len(v)), v)


def _band(ax, x, rows, color, label):
    a = np.array(rows, float)
    med = np.nanmedian(a, 0)
    lo, hi = np.nanpercentile(a, 25, 0), np.nanpercentile(a, 75, 0)
    ax.fill_between(x, lo, hi, color=color, alpha=0.18, linewidth=0)
    ax.plot(x, med, color=color, label=label)


def dynamics(doc, recs, bouts, charts):
    """Speed at bout start and end, velocity and acceleration of bouts and inter-bout periods,
    and turning during the inter-bout periods."""
    md = ["## Speed at the start and end of a bout\n\n"]
    b = bouts.copy()
    # a bout that starts right where the previous one ended was split off a swim episode
    prev_end = b.groupby("recording")["i_end"].shift()
    b["split_start"] = (b.i_start - prev_end) <= 1
    nxt_start = b.groupby("recording")["i_start"].shift(-1)
    b["split_end"] = (nxt_start - b.i_end) <= 1
    md.append("Speed of the first and last frame of each bout. A bout from rest starts when the speed crosses 5 mm/s "
              "and ends when it falls below 2.5 mm/s, so these speeds sit near the thresholds by definition; "
              "bouts split off a longer swim episode start or end at the speed minimum between two peaks.\n\n"
              "| | bouts | median (mm/s) | 25th pct | 75th pct | 95th pct |\n|---|---:|---:|---:|---:|---:|\n")
    for lab, v in (("start, from rest", b.start_speed_mm_s[~b.split_start]), ("start, split", b.start_speed_mm_s[b.split_start]),
                   ("end, to rest", b.end_speed_mm_s[~b.split_end]), ("end, split", b.end_speed_mm_s[b.split_end])):
        v = v.dropna()
        md.append(f"| {lab} | {len(v)} | {fmt(v.median())} | {fmt(v.quantile(.25))} | {fmt(v.quantile(.75))} | {fmt(v.quantile(.95))} |\n")
    md.append(f"\nPeak speed median {fmt(b.peak_speed_mm_s.median())} mm/s. Split starts: {100 * b.split_start.mean():.1f} % of bouts.\n\n")
    densities({"start, from rest": b.start_speed_mm_s[~b.split_start], "start, split": b.start_speed_mm_s[b.split_start],
               "end, to rest": b.end_speed_mm_s[~b.split_end], "end, split": b.end_speed_mm_s[b.split_end]},
              0, 40, 40, "Speed at the first and last frame of a bout", "speed (mm/s)", doc, "bout_start_end_speed", charts)

    # ---- profiles ----
    xb = np.linspace(0, 1, NORM_PTS)
    abs_t = np.arange(-0.2, 1.0001, 0.01)
    ibp_t = np.arange(0, 3.0001, 0.01)
    B = dict(v=[], a=[], va=[], aa=[])
    I = dict(v=[], a=[], va=[], aa=[], dur=[])
    ibp = []
    for r in recs:
        f = r.frames
        t = f["t"].to_numpy()
        v = f["speed"].to_numpy()
        h = f["heading"].to_numpy()
        acc = np.full(len(v), np.nan)
        acc[1:-1] = (v[2:] - v[:-2]) / (t[2:] - t[:-2]) / 1000.0  # m/s^2
        rb = r.bouts
        if not len(rb):
            continue
        for k, q in enumerate(rb.itertuples()):
            a, e = int(q.i_start), int(q.i_end)
            rv, ra = _resample(v[a:e + 1]), _resample(acc[a:e + 1])
            if rv is not None and ra is not None:
                B["v"].append(rv), B["a"].append(ra)
            m = (t >= t[a] - 0.2) & (t <= t[a] + 1.0)
            if np.isfinite(v[m]).all() and m.sum() > 10:
                B["va"].append(np.interp(abs_t, t[m] - t[a], v[m])), B["aa"].append(np.interp(abs_t, t[m] - t[a], acc[m]))
            if k + 1 >= len(rb):
                continue
            n_ = int(rb.i_start.iloc[k + 1])
            if n_ - e <= 1:
                continue  # split, no inter-bout period
            seg = slice(e, n_ + 1)
            rv, ra = _resample(v[seg]), _resample(acc[seg])
            dur = t[n_] - t[e]
            if rv is not None and ra is not None:
                I["v"].append(rv), I["a"].append(ra), I["dur"].append(dur)
            m = (t >= t[e]) & (t <= t[e] + 3.0)
            if np.isfinite(v[m]).all() and m.sum() > 10:
                iv = np.interp(ibp_t, t[m] - t[e], v[m])
                ia = np.interp(ibp_t, t[m] - t[e], acc[m])
                iv[ibp_t > dur] = np.nan
                ia[ibp_t > dur] = np.nan
                I["va"].append(iv), I["aa"].append(ia)
            # heading during the inter-bout period
            u, w = e + IBP_PAD, n_ - IBP_PAD
            if w - u < 3 or not np.isfinite(h[u:w + 1]).all():
                continue
            hh = h[u:w + 1] - h[u]
            dh = hh[-1]
            row = dict(recording=r.name, dur_s=dur, dh=dh, prev_turn=q.heading_change_deg,
                       next_turn=rb.heading_change_deg.iloc[k + 1], t_half=np.nan, t_half_s=np.nan)
            if abs(dh) > IBP_TURN_DEG:
                j = int(np.argmax(hh * np.sign(dh) >= 0.5 * abs(dh)))
                row["t_half_s"] = t[u + j] - t[e]
                row["t_half"] = row["t_half_s"] / dur
            ibp.append(row)
    ibp = pd.DataFrame(ibp)

    md.append("## Velocity and acceleration of bouts and inter-bout periods\n\n"
              "Speed is the smoothed speed of the analysis; acceleration its central difference (m/s²). Lines: median, bands: 25th to 75th percentile. "
              "Inter-bout period: from the last frame of one bout to the first frame of the next (split bouts have none).\n\n")
    fig, axs = plt.subplots(2, 2, figsize=(9.6, 5.6), sharex="col")
    _band(axs[0, 0], xb, B["v"], BLUE, "bout")
    _band(axs[0, 1], xb, I["v"], ORANGE, "inter-bout period")
    _band(axs[1, 0], xb, B["a"], BLUE, "bout")
    _band(axs[1, 1], xb, I["a"], ORANGE, "inter-bout period")
    axs[0, 0].set(title=f"Bout, time-normalised (n={len(B['v'])})", ylabel="speed (mm/s)")
    axs[0, 1].set(title=f"Inter-bout period, time-normalised (n={len(I['v'])})")
    axs[1, 0].set(ylabel="acceleration (m/s²)", xlabel="fraction of the bout")
    axs[1, 1].set(xlabel="fraction of the inter-bout period")
    for ax in axs[1]:
        ax.axhline(0, color=INK2, linewidth=0.6)
    save(fig, doc, "profile_normalised", charts)

    fig, axs = plt.subplots(2, 2, figsize=(9.6, 5.6), sharex="col")
    _band(axs[0, 0], abs_t, B["va"], BLUE, "bout")
    _band(axs[1, 0], abs_t, B["aa"], BLUE, "bout")
    _band(axs[0, 1], ibp_t, I["va"], ORANGE, "inter-bout")
    _band(axs[1, 1], ibp_t, I["aa"], ORANGE, "inter-bout")
    cnt = np.sum(np.isfinite(np.array(I["va"])), 0)
    axs[0, 0].set(title=f"Aligned at the bout onset (n={len(B['va'])})", ylabel="speed (mm/s)")
    axs[0, 1].set(title=f"Aligned at the bout end, until the next onset (n={cnt[0]}; {cnt[100]} at 1 s, {cnt[-1]} at 3 s)")
    axs[1, 0].set(xlabel="time from the bout onset (s)", ylabel="acceleration (m/s²)")
    axs[1, 1].set(xlabel="time from the bout end (s)")
    for ax in axs[1]:
        ax.axhline(0, color=INK2, linewidth=0.6)
    for ax in axs[:, 0]:
        ax.axvline(0, color=INK2, linewidth=0.6)
    save(fig, doc, "profile_time", charts)

    Bv, Ba, Iv, Ia = (np.array(B["v"]), np.array(B["a"]), np.array(I["v"]), np.array(I["a"]))
    pk = np.nanmedian(Bv, 0)
    md.append("| | median | at 25 % | at 50 % | at 75 % |\n|---|---:|---:|---:|---:|\n")
    for lab, arr, unit in (("bout speed (mm/s)", Bv, 1), ("bout acceleration (m/s²)", Ba, 2),
                           ("inter-bout speed (mm/s)", Iv, 1), ("inter-bout acceleration (m/s²)", Ia, 3)):
        med = np.nanmedian(arr, 0)
        md.append(f"| {lab} | {fmt(np.nanmedian(arr), unit)} | {fmt(med[12], unit)} | {fmt(med[25], unit)} | {fmt(med[37], unit)} |\n")
    md.append(f"\nMedian bout profile peaks at {100 * xb[int(np.argmax(pk))]:.0f} % of the bout. "
              f"Largest median acceleration {fmt(np.nanmax(np.nanmedian(Ba, 0)), 2)} m/s², largest median deceleration {fmt(np.nanmin(np.nanmedian(Ba, 0)), 2)} m/s². "
              f"Inter-bout period median {fmt(np.median(I['dur']), 2)} s (25th-75th pct {fmt(np.percentile(I['dur'], 25), 2)}-{fmt(np.percentile(I['dur'], 75), 2)} s).\n\n")

    # example trace
    r = max(recs, key=lambda r: len(r.bouts))
    f = r.frames
    t0 = float(r.bouts.t_start_s.iloc[len(r.bouts) // 2]) - 1.0
    m = (f.t >= t0) & (f.t <= t0 + 10)
    tt, vv = f.t[m].to_numpy() - t0, f.speed[m].to_numpy()
    aa = np.gradient(vv, tt) / 1000.0
    fig, axs = plt.subplots(2, 1, figsize=(9.6, 4.4), sharex=True)
    rb = r.bouts[(r.bouts.t_end_s >= t0) & (r.bouts.t_start_s <= t0 + 10)]
    for ax in axs:
        for q in rb.itertuples():
            ax.axvspan(q.t_start_s - t0, q.t_end_s - t0, color=BLUE, alpha=0.10, linewidth=0)
            ax.axvline(q.t_start_s - t0, color=BLUE, linewidth=0.6, alpha=0.6)
    axs[0].plot(tt, vv, color=INK)
    axs[1].plot(tt, aa, color=INK)
    axs[1].axhline(0, color=INK2, linewidth=0.6)
    axs[0].set(title=f"Speed and acceleration, 10 s of {r.clock} (shaded: bouts, lines: onsets)", ylabel="speed (mm/s)")
    axs[1].set(xlabel="time (s)", ylabel="acceleration (m/s²)")
    save(fig, doc, "example_speed_acceleration", charts)

    # ---- turning during the inter-bout period ----
    md.append("## Turning during the inter-bout period\n\n")
    if len(ibp):
        turned = ibp.dh.abs() > IBP_TURN_DEG
        md.append(f"Net heading change from {IBP_PAD} frames after the end of a bout to {IBP_PAD} frames before the next onset "
                  f"(the frames the bout's own heading change already counts are left out); {len(ibp)} inter-bout periods. "
                  f"A change above {IBP_TURN_DEG:g} deg is a turn. When: the time the heading first reaches half its net change.\n\n")
        md.append("| net heading change, abs | share of inter-bout periods |\n|---|---:|\n")
        ad = ibp.dh.abs()
        for lab, sel in (("below 2 deg", ad < 2), ("2-5 deg", (ad >= 2) & (ad < 5)), ("5-10 deg", (ad >= 5) & (ad <= 10)),
                         ("10-30 deg", (ad > 10) & (ad <= 30)), ("above 30 deg", ad > 30)):
            md.append(f"| {lab} | {100 * sel.mean():.1f} % |\n")
        tu = ibp[turned]
        md.append(f"\nTurned: **{100 * turned.mean():.1f} %** (left {100 * (tu.dh > 0).mean():.0f} % of those), median {fmt(tu.dh.abs().median())} deg "
                  f"(all periods: median abs {fmt(ad.median())} deg).\n\n")
        md.append("| inter-bout period | periods | turned (%) | abs change median (deg) | half change reached, median (s after bout end) | ... (fraction of the period) |\n|---|---:|---:|---:|---:|---:|\n")
        bins = [(0, 0.25), (0.25, 0.5), (0.5, 1), (1, 2), (2, 5), (5, np.inf)]
        for lo, hi in bins:
            s = ibp[(ibp.dur_s >= lo) & (ibp.dur_s < hi)]
            st = s[s.dh.abs() > IBP_TURN_DEG]
            lab = f"{lo:g}-{hi:g} s" if np.isfinite(hi) else f">{lo:g} s"
            md.append(f"| {lab} | {len(s)} | {fmt(100 * (s.dh.abs() > IBP_TURN_DEG).mean())} | {fmt(s.dh.abs().median())} | "
                      f"{fmt(st.t_half_s.median(), 2)} | {fmt(st.t_half.median(), 2)} |\n")
        pt = tu[tu.prev_turn.abs() > fa.TURN_MIN_DEG]
        nt = tu[tu.next_turn.abs() > fa.TURN_MIN_DEG]
        md.append(f"\nOf the inter-bout turns after a turning bout, {100 * (np.sign(pt.dh) == np.sign(pt.prev_turn)).mean():.0f} % continue in the direction of that bout (n={len(pt)}); "
                  f"of those before a turning bout, {100 * (np.sign(nt.dh) == np.sign(nt.next_turn)).mean():.0f} % go the way the next bout turns (n={len(nt)}). "
                  f"Spearman r between the inter-bout heading change and the previous bout's heading change: {stats.spearmanr(ibp.dh, ibp.prev_turn, nan_policy='omit')[0]:.2f}.\n\n")
        md.append("Caveat: the heading at rest comes from the fitted ellipse and jitters by a few degrees; changes of a few degrees are within that noise.\n\n")

        fig, axs = plt.subplots(1, 3, figsize=(11.4, 3.3))
        ax = axs[0]
        e = np.linspace(-60, 60, 61)
        c, _ = np.histogram(ibp.dh.clip(-60, 60), e)
        ax.bar(0.5 * (e[1:] + e[:-1]), 100 * c / len(ibp), width=1.8, color=BLUE)
        ax.axvspan(-IBP_TURN_DEG, IBP_TURN_DEG, color=GRID, alpha=0.6, linewidth=0)
        ax.set(title="Net heading change in the inter-bout period", xlabel="deg (positive: left; clipped at ±60)", ylabel="% of periods")
        ax = axs[1]
        e = np.linspace(0, 1, 21)
        c, _ = np.histogram(tu.t_half.dropna().clip(0, 1), e)
        ax.bar(0.5 * (e[1:] + e[:-1]), 100 * c / max(len(tu), 1), width=0.045, color=BLUE)
        ax.set(title=f"When the turn happens (n={len(tu)})", xlabel="fraction of the inter-bout period at half the change", ylabel="% of turns")
        ax = axs[2]
        e = np.linspace(0, 3, 31)
        c, _ = np.histogram(tu.t_half_s.dropna().clip(0, 3), e)
        ax.bar(0.5 * (e[1:] + e[:-1]), 100 * c / max(len(tu), 1), width=0.09, color=BLUE)
        ax.set(title="... in seconds", xlabel="time after the bout end (s, clipped at 3)", ylabel="% of turns")
        for ax in axs:
            ax.grid(axis="x", visible=False)
        save(fig, doc, "ibp_turn", charts)

        fig, ax = plt.subplots(figsize=(5.6, 3.6))
        dd = ibp.dur_s.clip(0.05, 30)
        ax.scatter(dd, ibp.dh.clip(-90, 90), s=3, color=BLUE, alpha=0.35, linewidths=0, rasterized=True)
        ax.set_xscale("log")
        ax.axhspan(-IBP_TURN_DEG, IBP_TURN_DEG, color=GRID, alpha=0.6, linewidth=0)
        ax.set(title="Inter-bout heading change against period length", xlabel="inter-bout period (s, log)", ylabel="net heading change (deg, clipped ±90)")
        save(fig, doc, "ibp_turn_vs_duration", charts)
        ibp.to_csv(doc / "inter_bout.csv", index=False, float_format="%.3f")
    md += long_rests(doc, recs, charts)
    (doc / "dynamics.md").write_text("".join(md), encoding="utf-8")


LONG_REST_S = 5.0        # inter-bout periods longer than this are long rests


def long_rests(doc, recs, charts):
    """The longest inter-bout periods: how long, where, what happens during them, before and after."""
    rows = []
    for r in recs:
        f, rb = r.frames, r.bouts
        if len(rb) < 2:
            continue
        t, x, y, h = (f[c].to_numpy() for c in ("t", "x", "y", "heading"))
        for k in range(len(rb) - 1):
            p, q = rb.iloc[k], rb.iloc[k + 1]
            e, n_ = int(p.i_end), int(q.i_start)
            if n_ - e <= 1:
                continue
            u, w = e + IBP_PAD, n_ - IBP_PAD
            ok = w > u and np.isfinite([x[u], y[u], x[w], y[w]]).all()
            seg = np.isfinite(x[e:n_ + 1])
            rows.append(dict(
                recording=r.name, clock=r.clock, start_min=r.start_min + t[e] / 60, t_s=t[e], dur_s=t[n_] - t[e],
                x=x[e], y=y[e], wall=float(fa.wall_distance(x[e], y[e])) if np.isfinite(x[e]) else np.nan,
                drift_mm=float(np.hypot(x[w] - x[u], y[w] - y[u])) if ok else np.nan,
                dh=float(h[w] - h[u]) if ok and np.isfinite([h[u], h[w]]).all() else np.nan,
                tracked=float(seg.mean()),
                prev_dist=p.distance_mm, prev_peak=p.peak_speed_mm_s, prev_turn=abs(p.heading_change_deg), prev_dur=p.duration_ms,
                next_dist=q.distance_mm, next_peak=q.peak_speed_mm_s, next_turn=abs(q.heading_change_deg), next_dur=q.duration_ms,
                next_beats=q.tail_beats))
    R = pd.DataFrame(rows)
    if not len(R):
        return []
    R.to_csv(doc / "rests.csv", index=False, float_format="%.3f")
    L = R[R.dur_s > LONG_REST_S]
    S = R[R.dur_s <= 1.0]
    tot = sum(r.m["duration_s"] for r in recs)
    md = [f"## The longest inter-bout periods\n\nAll {len(R)} inter-bout periods (one row each in [rests.csv](rests.csv)); long rests: longer than {LONG_REST_S:g} s.\n\n"]
    q = R.dur_s.quantile([.5, .9, .99])
    md.append(f"Median {q[.5]:.2f} s, 90th pct {q[.9]:.1f} s, 99th pct {q[.99]:.1f} s, longest {R.dur_s.max():.0f} s. "
              f"Long rests: {len(L)} ({100 * len(L) / len(R):.1f} % of periods) take {L.dur_s.sum() / 60:.1f} min, "
              f"{100 * L.dur_s.sum() / tot:.0f} % of the {tot / 60:.0f} min recorded; periods over 30 s: {int((R.dur_s > 30).sum())} "
              f"({100 * R.dur_s[R.dur_s > 30].sum() / tot:.0f} % of the time).\n\n")

    # survival on log-log, with an exponential of the same mean for comparison
    d = np.sort(R.dur_s.to_numpy())
    surv = 1 - np.arange(len(d)) / len(d)
    tail = d[d > 1]
    lam = 1 / np.mean(tail - 1)
    # power-law exponent of the tail above 1 s (maximum likelihood)
    alpha = 1 + len(tail) / np.sum(np.log(tail / 1.0))
    fig, ax = plt.subplots(figsize=(5.8, 3.8))
    ax.loglog(d, surv, color=BLUE, label="measured")
    xx = np.logspace(0, np.log10(d.max()), 100)
    p1 = (d > 1).mean()
    ax.loglog(xx, p1 * np.exp(-lam * (xx - 1)), color=ORANGE, linestyle="--", label="exponential (same mean above 1 s)")
    ax.loglog(xx, p1 * xx ** (1 - alpha), color=GREEN, linestyle=":", label=f"power law, exponent {alpha:.2f}")
    ax.set(title="How long the inter-bout periods last", xlabel="inter-bout period (s)", ylabel="share of periods at least this long", ylim=(1 / len(d) / 2, 1.2))
    ax.legend(fontsize=8)
    save(fig, doc, "rest_survival", charts)
    ks_exp = stats.kstest(tail - 1, "expon", args=(0, 1 / lam))
    md.append(f"Above 1 s ({len(tail)} periods) the durations fall off much more slowly than an exponential with the same mean "
              f"(KS D = {ks_exp.statistic:.2f}); a power law with exponent {alpha:.2f} follows the tail better. Long rests are not just "
              f"an unlucky run of a constant chance to start a bout: the longer the fish has rested, the less likely it is to start one in the next second.\n\n")

    md.append("### The 20 longest\n\n| recording | at (min into it) | length (s) | wall distance (mm) | drift (mm) | heading change (deg) | next bout: distance (mm) | peak (mm/s) | abs turn (deg) |\n"
              "|---|---:|---:|---:|---:|---:|---:|---:|---:|\n")
    for z in R.nlargest(20, "dur_s").itertuples():
        md.append(f"| {z.clock} | {z.t_s / 60:.1f} | {z.dur_s:.0f} | {fmt(z.wall)} | {fmt(z.drift_mm)} | {fmt(z.dh)} | {fmt(z.next_dist)} | {fmt(z.next_peak)} | {fmt(z.next_turn)} |\n")

    md.append(f"\n### Long rests against short ones\n\nMedians; short: up to 1 s. p: Mann-Whitney U (periods pooled, not independent).\n\n"
              "| | short (n={}) | long (n={}) | p |\n|---|---:|---:|---:|\n".format(len(S), len(L)))
    for col, lab, dg in (("wall", "wall distance at the rest (mm)", 1), ("drift_mm", "drift during the rest (mm)", 2),
                         ("prev_dist", "bout before: distance (mm)", 1), ("prev_peak", "bout before: peak speed (mm/s)", 1),
                         ("prev_turn", "bout before: abs turn (deg)", 1), ("next_dist", "bout after: distance (mm)", 1),
                         ("next_peak", "bout after: peak speed (mm/s)", 1), ("next_turn", "bout after: abs turn (deg)", 1),
                         ("next_dur", "bout after: duration (ms)", 0), ("next_beats", "bout after: tail beats", 1)):
        a, b = S[col].dropna(), L[col].dropna()
        pv = stats.mannwhitneyu(a, b).pvalue if len(a) > 3 and len(b) > 3 else np.nan
        md.append(f"| {lab} | {fmt(a.median(), dg)} | {fmt(b.median(), dg)} | {pv:.2g} |\n")
    near = (L.wall < 20).mean()
    md.append(f"\n{100 * near:.0f} % of long rests are within 20 mm of a wall (all periods: {100 * (R.wall < 20).mean():.0f} %). "
              f"Heading drift during long rests: median abs {fmt(L.dh.abs().median())} deg, {fmt((L.dh.abs() / L.dur_s).median(), 2)} deg/s.\n\n")

    # where and when
    fig, axs = plt.subplots(1, 2, figsize=(10.4, 4.4))
    ax = axs[0]
    ax.scatter(R.x, R.y, s=2, color=GRID, linewidths=0, label="all periods", rasterized=True)
    sc = ax.scatter(L.x, L.y, s=6 + 2 * np.sqrt(L.dur_s), c=np.log10(L.dur_s), cmap=RAMP, linewidths=0, label=f"long rests (> {LONG_REST_S:g} s)")
    tank_axes(ax)
    ax.set_title("Where the long rests happen")
    cb = fig.colorbar(sc, ax=ax, shrink=0.8)
    cb.set_label("rest length (s, log10)", color=INK2)
    cb.outline.set_visible(False)
    ax.legend(fontsize=7.5, loc="lower left")
    ax = axs[1]
    per = []
    for r in recs:
        rr = R[R.recording == r.name]
        per.append((r.start_min, 100 * rr.dur_s[rr.dur_s > LONG_REST_S].sum() / r.m["duration_s"], r.m["duration_s"]))
    per = np.array(per)
    ax.scatter(per[:, 0], per[:, 1], s=10 + per[:, 2] / 20, color=BLUE)
    rho = stats.spearmanr(per[:, 0], per[:, 1])
    ax.set(title=f"Time in long rests per recording (Spearman r = {rho[0]:.2f})", xlabel="recording start (min since 15:00)", ylabel="% of the recording in long rests")
    save(fig, doc, "rest_long_where_when", charts)
    md.append(f"Share of each recording spent in long rests against its time of day: Spearman r = {rho[0]:.2f} (p = {rho[1]:.2g}).\n\n")

    # what follows: next bout against the preceding rest length
    fig, axs = plt.subplots(1, 3, figsize=(11.4, 3.3))
    edges = np.array([0, 0.25, 0.5, 1, 2, 5, 10, 30, 1e9])
    labs = ["<0.25", "0.25-0.5", "0.5-1", "1-2", "2-5", "5-10", "10-30", ">30"]
    g = pd.cut(R.dur_s, edges, labels=labs)
    for ax, (col, lab) in zip(axs, (("next_dist", "distance (mm)"), ("next_peak", "peak speed (mm/s)"), ("next_turn", "abs turn (deg)"))):
        med = R.groupby(g, observed=False)[col].median()
        q1 = R.groupby(g, observed=False)[col].quantile(.25)
        q3 = R.groupby(g, observed=False)[col].quantile(.75)
        xs = np.arange(len(labs))
        ax.fill_between(xs, q1, q3, color=BLUE, alpha=0.18, linewidth=0)
        ax.plot(xs, med, color=BLUE, marker="o", markersize=4)
        ax.set_xticks(xs, labs, rotation=45, fontsize=7.5)
        ax.set(title=f"Next bout: {lab}", xlabel="preceding rest (s)")
    save(fig, doc, "rest_next_bout", charts)
    rn = stats.spearmanr(R.dur_s, R.next_peak, nan_policy="omit")[0]
    rt = stats.spearmanr(R.dur_s, R.next_turn, nan_policy="omit")[0]
    rd = stats.spearmanr(R.dur_s, R.next_dist, nan_policy="omit")[0]
    rp = stats.spearmanr(R.dur_s, R.prev_dist, nan_policy="omit")[0]
    md.append(f"Spearman r of the rest length with the next bout's peak speed {rn:.2f}, distance {rd:.2f}, abs turn {rt:.2f}; "
              f"with the previous bout's distance {rp:.2f}.\n\n")
    return md


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    main(Path(sys.argv[1]), sys.argv[2:])
