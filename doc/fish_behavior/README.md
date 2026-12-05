# Fish behaviour, recordings of 2026-12-04 from 15:00

19 BIAS recordings (`bias_video_cam_0_date_2026_12_04_time_15_05_01` to `..._17_40_17`, 101 minutes, 93 frames/s, cropped 3590 × 3592 px) were tracked again offline. The tracker is the Fish Track plugin code, run with the plugin settings of `fish_config_12.json`. Behaviour metrics were computed from the tracks. The tools and their full definitions are in [tools/fish_analysis](../../tools/fish_analysis/README.md).

- Two recordings are excluded from the pooled results and charts because the fish was found in fewer than 50 % of their frames:
  - 15:05:01 (found in 23 %; the tracker followed the tank edge);
  - 15:57:00 (only 2 s long).
- The remaining 17 recordings give 100 minutes of tracking, 82.6 m of swimming and 6026 swim bouts.
- Units: 1 px = 0.1356 mm. This assumes that the 4 origin points of the configuration are the inner corners of the 450 × 450 mm tank.

## Main results

| Metric | Value |
|---|---:|
| recordings | 17 |
| tracked time | 100.1 min |
| path | 82.6 m |
| bouts | 6026 (60.2 per min) |
| speed median / 95th / 99th pct / max | 3.6 / 58.4 / 76.3 / 405.9 mm/s |
| bout duration median (5th–95th pct) | 460 ms (225–867) |
| bout distance median (5th–95th pct) | 11.9 mm (4.6–25.0) |
| inter-bout interval median (5th–95th pct) | 0.51 s (0.26–3.32) |
| peak speed per bout median / max | 57.7 / 405.9 mm/s |
| tail beat frequency median (5th–95th pct) | 7.4 Hz (2.1–13.8) |
| heading change per bout, median abs (95th pct) | 12.1° (78.4) |
| left turns of all turns | 47.3 % (1580 left, 1763 right) |
| angular velocity, abs 99th pct / max | 545 / 4052 °/s |
| tail angle, abs median / 95th pct / max | 5.7 / 24.9 / 150.5° |
| distance to the wall, median | 42.2 mm |

Observations:

- **Swimming is clearly bout-like.** The fish swims in bouts of about half a second, about one per 0.5 s while it is active, with nearly full stops between them (below).
- **No turning bias.** Left and right turns are balanced (47 % left). Turns are chained, though: 64–89 % of turns go the same way as the previous one.
- **Activity falls over the afternoon.** Bouts per minute drop from 60–96 before 16:30 to 39–56 after. Rests longer than 10 s become more common: 29 in 17:15:47 alone. 17:40:17 is the exception (96 bouts/min).
- **Place preference.** From 16:11 on, the fish stays almost entirely in the east half of the tank (NE and SE quadrants, 0 % NW/SW in 12 of 13 recordings). Check whether that side differs (light, stimulus, temperature, a wall artefact).
- **Fast events are rare.** 7 escape-like turns (> 90° at > 3000 °/s) and 3 C-bends (head-to-tail curvature > 90°), all in 16:22:55, 16:27:55 and 17:40:17.

![Speed trace](example_speed.png)

![Tracks](tracks.png)

![Occupancy](occupancy.png)

## Distributions (pooled)

| | |
|---|---|
| ![](speed_hist.png) | ![](bout_duration_hist.png) |
| ![](bout_distance_hist.png) | ![](bout_peak_speed_hist.png) |
| ![](ibi_hist.png) | ![](turn_angle_hist.png) |
| ![](bout_ang_vel_hist.png) | ![](tail_beat_hist.png) |
| ![](tail_angle_hist.png) | ![](curvature_hist.png) |
| ![](wall_distance_hist.png) | ![](eye_vergence_hist.png) |

## Over time

![Activity over time](activity_over_time.png)

![Speed over time](speed_p95_over_time.png)

## Tail

![Tail angle trace](example_tail.png)

![Tail during one bout](example_bout_tail.png)

## Per recording

All tables: [report_tables.md](report_tables.md). Data:
- [recordings.csv](recordings.csv): one row per recording, all metrics;
- [bouts.csv](bouts.csv): one row per bout.

The per-frame tracks are in `D:\flanionellaVR\fish_analysis_out` on the lab PC (not in the repo; 50–300 MB per recording).

## Caveats

- **Tail.** A ufmf file stores only boxes around moving pixels; everything else comes from a keyframe background. The faint end of the tail fin can be missing, so tail angles and curvatures are underestimates.
- **Tail beat frequency.** It counts zero crossings at 93 frames/s, so beats faster than about 20 Hz are aliased. The whole-bout median (7.4 Hz) mixes the active phase (median 11.7 Hz) with the slower passive phase (see [details](details/README.md)). Fast beats may be under-sampled or smoothed out, so treat the numbers as lower bounds. The fish is *Danionella*; these values were not compared with published *Danionella* kinematics.
- **Eyes are not reliable.** Each eye is only a few pixels across, so its angle is quantised. The eye distance is constant at 1.0 mm. The 100–200 eye saccades per minute are mostly noise. The vergence values are reported but should not be interpreted.
- **Scale.** Everything in mm depends on the 450 mm assumption for the origin points (set `FISH_TANK_MM` to change it).
- **One configuration for all recordings.** `fish_config_12.json` was used for every recording. Where the crop moved, the offset was found by matching each recording's background to a full-sensor image (match score 0.98–0.996).
- **Bout detection uses fixed thresholds** (5 / 2.5 mm/s, peak > 10 mm/s). Slow creeping below this is counted as "small shifts".
- 17:40:17 has 5 gaps longer than 1 s (88.6 % found).
