# Fish behaviour, recordings of 2026-12-04 from 15:00

All findings are also written up as a paper: [fish_behavior_paper.pdf](fish_behavior_paper.pdf), with its Quarto source [fish_behavior_paper.qmd](fish_behavior_paper.qmd).

## What was analysed

- **Recordings:** 19 BIAS recordings of one *Danionella*, `bias_video_cam_0_date_2026_12_04_time_15_05_01` to `..._17_40_17`. Together 101 minutes, 93 frames/s, cropped to 3590 × 3592 px.
- **Tracking:** offline, with the Fish Track plugin code (C++, `tools/fish_analysis/fish_measure`) and the plugin settings of `fish_config_12.json`.
- **Behaviour analysis:** in Python (`tools/fish_analysis/python`, environment from pixi). It replaces the earlier C++ version and gives the same numbers.
- **How to rerun:** in [tools/fish_analysis](../../tools/fish_analysis/README.md), which also defines every measure.
- **Excluded from the pooled results:** two recordings where the fish was found in fewer than 50 % of the frames.
  - 15:05:01 was found in 23 %, because the tracker followed the tank edge.
  - 15:57:00 is only 2 s long.
- **Pooled data:** 17 recordings, 100 minutes of tracking, 82.6 m of swimming, 6026 swim bouts.
- **Units:** 1 px = 0.1356 mm. This assumes the 4 origin points of the configuration are the inner corners of the 450 × 450 mm tank.

## Summary

| Metric | Value |
|---|---:|
| tracked time | 100.1 min |
| path | 82.6 m |
| bouts | 6026 (60.2 per min) |
| speed median / 95th / 99th pct / max | 3.6 / 58.4 / 76.3 / 405.9 mm/s |
| bout duration median (5th–95th pct) | 460 ms (225–867) |
| distance per bout median (5th–95th pct) | 11.9 mm (4.6–25.0) |
| inter-bout interval median (5th–95th pct) | 0.51 s (0.26–3.32) |
| peak speed per bout median / max | 57.7 / 405.9 mm/s |
| tail beat frequency, active / passive phase (median) | 11.7 / 5.5 Hz |
| heading change per bout, median abs (95th pct) | 12.1° (78.4) |
| left turns of all turns | 47.3 % (1580 left, 1763 right) |
| same turn direction as the previous turn | 72 % (51 % if turns were random) |
| angular velocity, abs 99th pct / max | 545 / 4052 °/s |
| distance to the wall, median | 42.2 mm |

**Main observations**

- **Swimming is in bouts.**
  - A bout lasts about half a second and covers about 12 mm.
  - The fish starts a new bout about every 0.5 s and nearly stops in between.
  - Each bout has a short active phase (about 130 ms) with fast tail beats, followed by a longer passive phase (about 320 ms) with slower tail movement.
- **Turns come in runs.** Left and right are balanced overall, but the fish repeats its last turn direction far more often than chance.
  - 72 % of consecutive turns go the same way.
  - 16–19 % of runs are 6 or more turns long, against 2–3 % for random turns.
- **The walls shape the swimming.**
  - Within 10 mm of a wall, turns are larger and bouts are shorter.
  - About 74 % of turns near a wall go away from it.
- **The fish prefers parts of the tank.**
  - It spent most time in the east third, along the east wall.
  - In two long recordings (15:36 and 16:27) it also used the west third.
  - The centre of the tank was almost never visited.
- **Activity falls over the afternoon.** The bout rate decreases with the time of day (Spearman r = −0.51 across recordings). There is no regular oscillation within recordings.
- **Fast events are rare.** There were 7 escape-like turns (> 90° at > 3000 °/s) and 3 C-bends.

## Maps of the tank

- **Cells:** 15 mm; north is up.
- **Colours:** blue is low and red is high, through light yellow (ColorBrewer RdYlBu, which stays readable with red-green colour blindness).
- **Pooling:** all 17 recordings are combined. Grey cells were never visited, or had too little data.
- **Speed maps:** cells need at least 1 s of tracking (or of swimming). Bout maps place each bout in the cell where it started, and need at least 5 bouts per cell.

| | |
|---|---|
| ![](map_occupancy.png) | ![](map_speed.png) |
| ![](map_speed_swimming.png) | ![](map_bout_distance.png) |
| ![](map_bout_peak_speed.png) | ![](map_bout_turn.png) |
| ![](map_bout_rate.png) | |

- **Occupancy:** the share of time is highest along the east wall, centre to south, and the middle of the tank is empty.
- **Speed:** the mean speed is lower where the fish lingers (the east third) and higher in rarely visited cells. This is partly a selection effect, because the fish passes through those cells while swimming and does not rest there. While swimming, the speed is similar across the tank: 20–35 mm/s in most cells.
- **Distance per bout:** about 12–17 mm in most cells. Bouts that start right at the east and south walls are shorter (5–10 mm).

![](map_occupancy_per_recording.png)

![](tracks.png)

## Speed and bouts

![](example_speed.png)

| | |
|---|---|
| ![](speed_hist.png) | ![](bout_duration_hist.png) |
| ![](bout_distance_hist.png) | ![](bout_peak_speed_hist.png) |
| ![](ibi_hist.png) | ![](bout_ang_vel_hist.png) |

## Active and passive phase of a bout

Each bout is split at its speed peak:
- **active:** from the onset to the peak, while the fish accelerates;
- **passive:** from the peak to the end, while it slows down.

| | active | passive |
|---|---:|---:|
| duration, median (5–95 %) | 128 ms (54–257) | 322 ms (118–707) |
| distance, median (5–95 %) | 4.3 mm (1.3–12.0) | 7.2 mm (2.7–14.7) |
| tail beats, median (mean) | 1.5 (1.6) | 1.5 (1.9) |
| tail beat frequency, median (5–95 %) | 11.7 Hz (0–18.6) | 5.5 Hz (1–13) |

- **The passive phase covers most of the distance:** 63 % of the bout distance.
- **The passive phase is not a pure glide.** In 82 % of bouts the tail is still bent more than 10° after the speed peak, and only 4 % of bouts have no full tail beat in the passive phase.
- **Long bouts are long in both phases.** Active and passive distance are correlated (Spearman r = 0.55).
- **Tail beats per whole bout:** most bouts have 2–4 full beats.

| tail beats | 0 | 1 | 2 | 3 | 4 | 5 | 6 | ≥ 7 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| share of bouts | 4 % | 11 % | 21 % | 25 % | 18 % | 11 % | 6 % | 6 % |

| | |
|---|---|
| ![](phase_beat_hz.png) | ![](tail_beats_per_bout.png) |
| ![](phase_duration.png) | ![](phase_distance.png) |
| ![](phase_active_vs_passive.png) | ![](example_bout_tail.png) |

![](example_tail.png)

## Turns

A turn is a bout that changes the heading by more than 10°. The sign of the heading change agrees with the turn of the path between bouts in 83 % of turns, so "left" is counter-clockwise seen from above.

**Not every bout turns.**

| heading change per bout | share of bouts |
|---|---:|
| below 5° | 24 % |
| below 10° (forward bouts) | 44 % |
| 10–30° | 34 % |
| 30–90° | 19 % |
| above 90° | 4 % |

**Runs of turns in the same direction.** Forward bouts are skipped, and a pause longer than 5 s ends a run. The control puts each recording's turns in random order.

| turns in a row | left runs | random | right runs | random |
|---|---:|---:|---:|---:|
| 1 | 42 % | 55 % | 40 % | 51 % |
| 2 | 18 % | 24 % | 19 % | 25 % |
| 3 | 12 % | 11 % | 10 % | 12 % |
| 4 | 7 % | 5 % | 8 % | 6 % |
| 5 | 5 % | 2 % | 4 % | 3 % |
| 6 or more | 16 % | 2 % | 19 % | 3 % |

- **The tendency fades over about 6 turns.** The share of turns in the same direction as k turns earlier is 72, 66, 61, 57, 55 and 51 % for k = 1 to 6, against 50 % by chance.
- **The pattern holds when forward bouts end a run** (the strict count): 80 % of consecutive turns are in the same direction, against 51 % for random turns.

**Left and right turn angles.**
- The medians are 24.6° (left) and 23.5° (right).
- Left turns have more large turns: the 95th percentile is 104° against 88°.
- The difference is small (Kolmogorov–Smirnov D = 0.074). The p values (KS p = 0.0002, Mann–Whitney p = 0.02) overstate the certainty, because the bouts of one fish are not independent.

| | |
|---|---|
| ![](turn_runs_skip_forward.png) | ![](turn_runs.png) |
| ![](turn_same_direction_by_lag.png) | ![](turn_angle_left_right.png) |
| ![](turn_angle_hist.png) | ![](abs_turn_hist.png) |

## Distance to the wall

| wall distance | bouts | turns | left of turns | median turn | distance per bout | duration | peak speed | turning away from the wall |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 0–10 mm | 794 | 53 % | 48 % | 31.4° | 9.1 mm | 385 ms | 48 mm/s | 74 % (n = 240) |
| 10–20 mm | 593 | 57 % | 50 % | 25.6° | 11.6 mm | 460 ms | 57 mm/s | 62 % (n = 177) |
| 20–40 mm | 1344 | 57 % | 49 % | 23.7° | 12.4 mm | 471 ms | 59 mm/s | 63 % (n = 387) |
| 40–80 mm | 2281 | 57 % | 47 % | 23.1° | 12.5 mm | 493 ms | 59 mm/s | |
| > 80 mm | 880 | 56 % | 44 % | 22.2° | 12.6 mm | 487 ms | 60 mm/s | |

"Turning away" covers turns that start within 40 mm of a wall while the fish is heading towards it or along it.

| | |
|---|---|
| ![](wall_turn_angle.png) | ![](wall_bout_distance.png) |
| ![](wall_turn_angle_dist.png) | ![](wall_bout_distance_dist.png) |
| ![](wall_distance_hist.png) | |

## Change over time

- **Across recordings,** each recording's median was correlated with its time of day:
  - bout rate falls (Spearman r = −0.51, p = 0.035);
  - the turn per bout grows (r = 0.50, p = 0.04);
  - distance per bout (r = 0.37) and bout duration (r = −0.37) show no clear trend (p > 0.1).
- **Within the three recordings longer than 10 min,** I looked for repeating cycles. The autocorrelation of distance, turn and duration per bout was computed in 10 s bins, with the linear trend removed.
  - There is no clear regular oscillation, such as longer bouts every 5 minutes.
  - Most lags stay within the 95 % bound.
  - The largest values beyond 1 min (0.16–0.45) fall at lags that differ between measures and recordings (4.3–9.2 min).

| | |
|---|---|
| ![](time_bout_distance.png) | ![](time_bout_turn.png) |
| ![](time_bout_duration.png) | ![](time_bout_rate.png) |
| ![](activity_over_time.png) | ![](speed_p95_over_time.png) |

| | |
|---|---|
| ![](acf_15_36_29.png) | ![](acf_16_27_55.png) |
| ![](acf_17_15_47.png) | |

## Bout and inter-bout dynamics

All numbers are in [dynamics.md](dynamics.md), and one row per inter-bout period is in [inter_bout.csv](inter_bout.csv). Acceleration is the central difference of the smoothed speed. In the profile charts, lines are medians and bands span the 25th to 75th percentile.

**Speed at the start and end of a bout.** 65 % of bouts start straight out of the previous bout, without a full stop in between.
- Bouts that start from rest begin at a median 3.9 mm/s and end at 2.9 mm/s. These values sit near the 5 and 2.5 mm/s thresholds by definition.
- Bouts that follow another bout without a stop begin at a median 10.6 mm/s and end at 9.0 mm/s, against a median peak of 58 mm/s.

![](bout_start_end_speed.png)

**Velocity and acceleration.**
- The median bout peaks at 24 % of its duration, and about 120 ms after the onset.
- Acceleration peaks at 0.57 m/s² about 35 ms after the onset. The steepest slowing, −0.2 m/s², comes at about 200 ms.
- After a bout, the fish keeps gliding at 1–3 mm/s for about 0.3 s. It then settles near 0.5 mm/s, which is mostly tracking jitter.
- Inter-bout periods last a median 0.30 s (25th–75th percentile 0.12–1.18 s).

![](profile_time.png)

![](profile_normalised.png)

![](example_speed_acceleration.png)

**Turning during the inter-bout period.** This is the net heading change from 3 frames after a bout to 3 frames before the next one. Those frames already count towards the bouts' own heading change. 1605 periods were long enough to measure.
- 18 % of inter-bout periods contain a turn above 10° (median 15.5°; 52 % left). Half of all periods change the heading by less than 2°.
- The turn share grows with the length of the period:

  | period length | share with a turn |
  |---|---:|
  | below 0.5 s | almost none |
  | 0.5–1 s | 18 % |
  | 1–5 s | 36 % |
  | above 5 s | 55 % |
- The heading reaches half of its net change at a median 0.3–0.5 of the period, so mostly in the first half. In seconds, the peak is about 0.5 s after the end of the bout.
- 61 % of these turns continue the direction of the bout before them; that bout and the turn are weakly correlated (Spearman r = 0.10). Only 52 % turn the way the next bout turns, which is no better than chance.
- **Caveat:** at rest, the heading comes from the fitted ellipse and jitters by a few degrees. Slow drift over long rests may be partly noise, so the 10° threshold is deliberately well above the jitter.

| | |
|---|---|
| ![](ibp_turn.png) | ![](ibp_turn_vs_duration.png) |

## The longest inter-bout periods

All numbers, including a table of the 20 longest, are in [dynamics.md](dynamics.md). One row per inter-bout period is in [rests.csv](rests.csv). A long rest is an inter-bout period longer than 5 s.

- **Rare but long.** 170 long rests make up 8 % of the 2066 inter-bout periods, but 27 % of the recorded time. The longest lasted 22 s.
- **The pause length is not random.** Above 1 s, the durations fall off far more slowly than an exponential (KS D = 0.12). A power law with exponent 1.9 fits better. So the longer the fish has rested, the less likely it is to start a bout in the next moment.
- **More long rests later in the day.** The share of a recording spent in long rests grows with the time of day, from 0 % before 15:40 to 40–60 % after 16:45 (Spearman r = 0.66, p = 0.004). This matches the falling bout rate.
- **Where.** Long rests happen where the fish spends its time, along the east wall. They are no closer to the wall than the short pauses (median 37 mm against 40 mm).
- **During the rest.** The fish drifts a median 0.75 mm and its heading changes by 11° (about 1°/s).
- **After the rest.** The first bout after a long rest turns more than after a short pause (median 31° against 13°, p < 10⁻¹²). It is slightly slower (48 against 51 mm/s). The bout before a long rest looks like any other bout.

![](rest_survival.png)

![](rest_long_where_when.png)

![](rest_next_bout.png)

## Tail, body shape and eyes

| | |
|---|---|
| ![](tail_angle_hist.png) | ![](curvature_hist.png) |
| ![](tail_beat_hist.png) | ![](eye_vergence_hist.png) |

## Tables and data

- [report_tables.md](report_tables.md): per recording, covering tracking, speed, bouts, turns and saccades, tail and body shape, eyes, rest, and place in the tank.
- [details.md](details.md): all numbers of the turn, wall, phase and time analyses.
- [dynamics.md](dynamics.md): bout start and end speed, velocity and acceleration profiles, turning between bouts; [inter_bout.csv](inter_bout.csv): one row per inter-bout period.
- [recordings.csv](recordings.csv): one row per recording, with all metrics.
- [bouts.csv](bouts.csv): one row per bout.
- The per-frame tracks are on the lab PC in `D:\flanionellaVR\fish_analysis_out`, not in the repository (50–300 MB per recording).

## Caveats

- **Tail.** A ufmf file stores only boxes around moving pixels, and the rest of the image comes from a keyframe. The faint end of the tail fin can be missing, so tail angles and curvatures are underestimates.
- **Tail beat frequency.** Beats are counted from sign changes at 93 frames/s, so beats faster than about 20 Hz are aliased and fast beats may be smoothed out. Treat these frequencies as lower bounds. They were not compared with published *Danionella* kinematics.
- **Eyes are not reliable.** Each eye is only a few pixels across, so its angle is quantised, and the eye distance is constant at about 1 mm. The eye saccade counts in the tables are mostly noise.
- **Scale.** All mm values depend on the 450 mm assumption for the origin points; set `FISH_TANK_MM` to change it.
- **One configuration.** `fish_config_12.json` was used for every recording. Where the crop moved, its offset was found by matching each recording's background to a full-sensor image (match 0.98–0.996).
- **Fixed bout thresholds.** Bouts start above 5 mm/s, end below 2.5 mm/s, and must peak above 10 mm/s. Slower creeping counts as "small shifts".
- **Statistics.** All results come from one fish, and bouts are pooled across recordings. The p values treat bouts as independent, which they are not.
