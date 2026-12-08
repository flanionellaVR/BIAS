# Fish behaviour analysis of BIAS recordings

Offline tools that track the fish in BIAS `.ufmf` recordings again and compute behaviour metrics from the track. The results of the recordings of 2026-12-04 are in [doc/fish_behavior/](../../doc/fish_behavior/README.md).

Tracking is done by `fish_measure` (C++, because it runs the plugin's tracker code). The behaviour analysis is done in Python: `python/`, with its environment from pixi. The C++ `fish_behavior` and `fish_bout_details` were the first version. Their definitions and settings are the same, and on the 2026-12-04 data they give the same bouts and metrics, but they are no longer used for the report.

| File | What it does |
|---|---|
| `python/fish_analysis.py` | Loads one recording's `_frames.csv` and `_info.txt` and computes kinematics, swim bouts (with active and passive phase) and all per-recording metrics. |
| `python/fish_report.py` | Runs `fish_analysis` on all recordings. Writes the tables (`report_tables.md`, `details.md`), the data (`recordings.csv`, `bouts.csv`), the charts and the tank maps (occupancy, speed, distance, peak speed, turn and bout rate per area). |
| `python/fish_size.py` | Fish length and width (midline, ellipse), their change over time, and tracking quality against speed (motion blur). Writes `fish_size.md`, `.csv`, charts. |
| `python/fish_heading.py` | Compares heading cues (current heading, eye vector, weighted centroid) with the swimming direction and counts 180° flips. Needs the frames tables with the `wc_*` columns. |
| `megabouts/run_megabouts.py` | Runs Megabouts (own pixi environment, numpy 1.26) and the SchulzeLab rule on the frames tables and compares the bouts with the speed-based ones. |
| `megabouts/ls_rule.py` | The hysteresis bout rule of SchulzeLab, copied unchanged from her notebook. |
| `python/bout_classes.py` | Movement classes per bout (heading change, displacement, peak speed), tail features over 1/6 s, prediction of the class from the tail, UMAP/t-SNE and fan plots. |
| `python/tail_bursts.py` | Tail bursts (Megabouts, rule) inside the speed-based bouts. Needs `doc/fish_behavior/megabouts_intervals.csv` from `run_megabouts.py`. |
| `python/pixi.toml` | Python environment: `pixi run report <doc_dir> <prefix>...`. |
| `fish_measure.cpp` | Tracks the fish in one `.ufmf` with the Fish Track code (`src/plugin/fishtrack/fish_tracker.cpp`) and the plugin settings of a BIAS configuration file. Per frame it also measures the midline of the body and the two eyes. Writes `<prefix>_frames.csv`, `<prefix>_info.txt`, `<prefix>_background.png`, `<prefix>_qc.jpg`. |
| `fish_behavior.cpp` | Reads the tables of one or more recordings and writes the metrics (`report_tables.md`, `recordings.csv`, `bouts.csv`) and charts (`.png`). |
| `fish_bout_details.cpp` | Reads `bouts.csv` and answers follow-up questions: runs of turns in the same direction (against a shuffled control), left and right turn angles, effects of the wall distance, active and passive bout phase, change over time and autocorrelation. Writes `<doc_dir>/details/`. |
| `run_all.ps1` | Runs `fish_measure` over all recordings of a folder in a time range, several at a time. |
| `ufmf_reader.hpp` | Reads BIAS `.ufmf` files (variable box size). |
| `plot.hpp` | Small static charts drawn with OpenCV. |

The frames table also has `wc_along_px`, `wc_across_px` (intensity-weighted centre of the body from the ellipse centre, along and across the heading) and `seg0_deg` to `seg14_deg` (direction of each of 15 equal midline segments from the head tip to the tail tip against the heading, positive counter-clockwise). The older midline columns still use 10 segments.

## Build

Only OpenCV is needed (no Qt, no camera SDK):

```powershell
cmake -S tools/fish_analysis -B tools/fish_analysis/build -DOpenCV_DIR=D:\flanionellaVR\opencv\build
cmake --build tools/fish_analysis/build --config Release
```

`opencv_world*.dll` has to be on the `PATH` when the tools run.

## Run

```powershell
# 1. track every recording from 15:00 on (about 1 to 5 minutes per recording, 5 at a time)
.\tools\fish_analysis\run_all.ps1 -Videos C:\Users\labadmin\Videos -Since 2026_12_04_time_15_00_00 `
    -Config C:\Users\labadmin\Desktop\fish_config_12.json -SensorBackground C:\Users\labadmin\Desktop\fish11.png `
    -Out D:\flanionellaVR\fish_analysis_out -Parallel 5

# 2. metrics, charts and maps of all tracked recordings (Python, environment from pixi)
$p = Get-ChildItem D:\flanionellaVR\fish_analysis_out -Filter *_frames.csv | ForEach-Object { $_.FullName -replace '_frames\.csv$','' }
cd tools\fish_analysis\python
pixi run report ..\..\..\doc\fish_behavior @p

# 3. the paper (doc/fish_behavior/fish_behavior_paper.qmd, numbers written in by hand) to PDF with Quarto and Typst
pixi run paper
```

## How fish_measure works

1. **Background.** The per-pixel median of 31 frames spread over the recording.
2. **Where the crop lies on the sensor.** With `cropCamera` the recording is a part of the sensor. Its background is matched (normalised cross-correlation, first at 1/8 size, then at full size) with a background image of the whole sensor. The ROI and the origin points of the configuration are in sensor pixels and are shifted by this offset.
3. **Scale.** The 4 origin points are taken as the inner corners of the 450 × 450 mm tank: mm per pixel = 450 / mean side length (0.1356 mm/px for `fish_config_12.json`). Set `FISH_TANK_MM` for another tank size. With 3 origin points (circle ROI) the circle's diameter is the tank size.
4. **Tracking.** `FishTracker::track` on every frame, with the frame's time stamp from the file, exactly as in the plugin.
5. **Body.** The frame and the background are cut out around the fish, turned so that the head points right (3.5 semi-axes behind the centre, 2 in front, 2 to each side). The pixels that differ from the background by more than the tracker's threshold, closed by 3 × 3, form the body (the connected part nearest the centre). Its midline is the difference-weighted mean across the body in each column, smoothed over 5 columns, and resampled into 10 segments of equal length from the head tip:
   - body length: length of the midline;
   - tail angle: direction of the head (first 3 segments) minus direction of the tail end (last 2), positive when the tail is bent to the fish's right;
   - curvature: signed sum of the turns between the segments (head to tail), the sum of their absolute values, and the largest local curvature (turn / segment length);
   - tail tip offset: distance of the tail tip from the line of the head.
6. **Eyes.** In the front 35 % of the body, pixels at least 0.6 of the largest difference there; the two largest such spots side by side across the body are the eyes. Each eye's angle is the orientation of its spot (second moments) against the body axis, positive counter-clockwise; vergence is left minus right.

Positions in the table are given twice: the tracker's position (the midpoint of the eyes) and the centre of the ellipse, in sensor pixels; `x_mm`, `y_mm` are the eye midpoint from the origin with y up. The behaviour analysis uses the centre of the ellipse, which is steadier.

## How the behaviour analysis works

All settings are constants at the top of `python/fish_analysis.py` (bouts, turns, saccades) and `python/fish_report.py` (runs of turns, maps, time bins). Further analyses, all written by `fish_report.py`: runs of turns in the same direction against a shuffled control, left and right turn angles, effects of the wall distance (including turning away from the wall), the active (onset to speed peak) and passive (peak to end) phase of each bout, change over time, and autocorrelation in the long recordings. `dynamics.md` covers the speed at the first and last frame of each bout, the velocity and acceleration profiles of bouts and inter-bout periods (time-normalised and in seconds), and the net heading change during each inter-bout period: its size, and when half of it is reached.

- **Gaps** of up to 5 frames are interpolated. Steps faster than 600 mm/s are tracking jumps and start a new segment.
- **Smoothing.** The position and the heading are smoothed with a centred moving mean over 5 frames (54 ms at 93 frames/s). Speed and angular velocity are central differences of the smoothed values.
- **Swim bouts.** A bout starts when the speed exceeds 5 mm/s and ends when it falls below 2.5 mm/s. 5 mm/s is the dip in the speed histogram between rest and swimming. Bouts less than 30 ms apart are joined; bouts shorter than 40 ms are dropped. A swim episode without a full stop is split at speed minima below 40 % of the lower of the peaks around them. Bouts whose peak speed stays below 10 mm/s are counted as small shifts, not as bouts.
- **Per bout:** duration, distance, peak and mean speed, heading change (3 frames before the onset to 3 frames after the end), peak angular velocity, largest tail angle, tail beats (sign changes of the tail angle around its median, ignoring ±3°, divided by two) and beat frequency, interval from the previous bout start (IBI).
- **Turns.** A bout with a heading change above 10° is a turn (left if positive). Above 90° it is a large turn; a large turn with a peak angular velocity above 3000 °/s is escape-like. Turn chaining is the share of consecutive turns (less than 2 s apart) in the same direction.
- **Body saccades.** Runs where the angular velocity stays above 600 °/s in one direction and the heading changes by at least 15°.
- **C-bends.** Frames where the head-to-tail curvature exceeds 90° (counted once per run).
- **Eye saccades.** The conjugate eye angle (mean of both eyes, median over 5 frames) changes by more than 10° within 50 ms.
- **Rest.** Intervals between bouts longer than 1, 10 and 60 s.
- **Place.** Distance to the nearest wall of the 450 × 450 mm square; time within 10 and 20 mm of a wall, in the central quarter of the area, and in each quadrant; near a wall, the share of time the heading is within 30° of parallel to it.
- **Tortuosity.** Path length over the straight distance, in 10 s windows with at least 20 mm of path.
- Recordings where the fish was found in fewer than 50 % of the frames appear in the tables but not in the pooled results and charts.
