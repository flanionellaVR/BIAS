# Bout details (follow-up to issue #56)

Made with `tools/fish_analysis/fish_bout_details.exe doc/fish_behavior`. It reads `../bouts.csv`: 6026 bouts in 17 recordings of *Danionella*. All numbers are in [details.md](details.md).

## Turn direction: runs of turns

A turn is a bout that changes the heading by more than 10°. The heading sign was first checked against the path of the fish between bouts. They agree in 83 % of turns, so "left" really is counter-clockwise seen from above.

**Turns are not alternating. The fish keeps turning the same way.**
- With forward bouts skipped, 72 % of consecutive turns go the same direction. A fish without memory would give 51 % (shuffled control: the same turns of each recording in random order).
- Runs of 6 or more turns in a row:
  - 16 % of left runs and 19 % of right runs;
  - shuffled: 2 % and 4 %.
- The mean run is 2.6 left or 2.7 right turns; shuffled it is 1.8.
- The memory fades over about 6 turns: the share of turns in the same direction as k turns earlier is 72, 66, 61, 57, 55 and 51 % for k = 1 to 6.
- In the strict count, a forward bout ends a run. Then 80 % of pairs are the same direction (shuffled 51 %). Runs are shorter there because forward bouts are frequent.
- Left and right behave the same: run lengths are nearly equal for both.

| | |
|---|---|
| ![](turn_runs_skip_forward.png) | ![](turn_runs.png) |
| ![](turn_same_direction_by_lag.png) | |

## Does the fish always turn?

No.

| heading change per bout | share of bouts |
|---|---:|
| below 5° | 24 % |
| below 10° (forward bouts) | 44 % |
| 10–30° | 34 % |
| 30–90° | 19 % |
| above 90° | 4 % |

![](abs_turn_hist.png)

## Turn angles: left and right

| | turns | median | 75th pct | 95th pct |
|---|---:|---:|---:|---:|
| left | 1580 | 24.6° | 48.2° | 104° |
| right | 1761 | 23.5° | 39.3° | 89° |

Typical turns are the same size in both directions. Left turns have a heavier tail of large turns, and right turns are a bit more frequent. The difference in the distributions is small but significant (Kolmogorov–Smirnov D = 0.074, p < 0.001). With 17 recordings of probably one fish, this may be individual or setup-specific (e.g. the east-side preference).

![](turn_angle_left_right.png)

## By distance to the wall

| wall distance | turns | median turn | distance per bout | turning away from the wall |
|---|---:|---:|---:|---:|
| 0–10 mm | 53 % | 31.6° | 9.0 mm | 74 % |
| 10–20 mm | 57 % | 25.4° | 11.7 mm | 62 % |
| 20–40 mm | 57 % | 23.8° | 12.4 mm | 63 % |
| 40–80 mm | 57 % | 23.1° | 12.5 mm | |
| > 80 mm | 56 % | 22.2° | 12.6 mm | |

- **Close to the wall (< 10 mm), turns are larger and bouts are shorter, slower and cover less distance.** The bouts there last 385 ms against 490 ms and peak at 48 against 60 mm/s.
- **Near a wall, the fish mostly turns away from it.** "Turning away" counts turns that start within 40 mm of a wall while the fish is heading towards it or along it. 74 % of these turns go away from the wall within 10 mm of it, and about 62 % at 10–40 mm.
- The share of bouts that turn hardly depends on the wall distance.
- So does the left/right balance: 44–50 % left at every distance.

| | |
|---|---|
| ![](wall_turn_angle.png) | ![](wall_bout_distance.png) |
| ![](wall_turn_angle_dist.png) | |

## Active and passive phase

Each bout is split at its speed peak:
- **active:** from the onset to the peak, while the fish accelerates;
- **passive:** from the peak to the end, while it slows down.

| | active | passive |
|---|---:|---:|
| duration, median (5–95 %) | 128 ms (54–257) | 322 ms (118–707) |
| distance, median (5–95 %) | 4.3 mm (1.3–12.0) | 7.2 mm (2.7–14.7) |
| tail beats, median (mean) | 1.5 (1.6) | 1.5 (1.9) |
| tail beat frequency, median (5–95 %) | 11.7 Hz (0–18.6) | 5.5 Hz (1–13) |

- **The active phase is short, about 130 ms, with fast tail beats of about 12 Hz.** The beat frequencies there spread from 10 to 16 Hz. Very fast beats may be under-sampled at 93 frames/s.
- **The passive phase is 2.5 times longer and covers more distance:** 63 % of the bout distance.
- **The passive phase is not a pure glide.**
  - The tail keeps moving, more slowly, at about 5.5 Hz.
  - In 86 % of bouts the tail is still bent more than 10° after the speed peak.
  - Only 4 % of bouts have no full tail beat in the passive phase.
  - Part of this can be the tail coming back to straight, and ufmf noise on a thin tail. A tail-based split could be added (for example the end of large tail bends).
- **Tail beats per whole bout:** most bouts have 2–4 full beats.

| tail beats | 0 | 1 | 2 | 3 | 4 | 5 | 6 | ≥ 7 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| share of bouts | 4 % | 11 % | 21 % | 25 % | 18 % | 11 % | 6 % | 6 % |

| | |
|---|---|
| ![](phase_beat_hz.png) | ![](tail_beats_per_bout.png) |
| ![](phase_duration.png) | ![](phase_distance.png) |

## Change over time

Bouts are grouped in 30 s bins across the afternoon:
- **distance per bout:** fairly stable at 10–17 mm;
- **bout rate:** drops over the afternoon;
- **bout duration:** stable;
- **heading change:** stable.

![](time_bout_distance.png)
![](time_bout_rate.png)
![](time_bout_duration.png)
![](time_bout_turn.png)

**Periodic changes.** For the three recordings longer than 10 minutes, I computed the autocorrelation of the per-bout measures. The bins are 10 s and the linear trend is removed first. A regular oscillation, such as longer bouts every 5 minutes, would show as a repeating peak in the autocorrelation.

There is no clear regular oscillation:
- Most lags stay within the 95 % bound.
- The largest values beyond 1 min are 0.15–0.45, at lags that differ between measures and recordings (4.3–9.2 min).
- In 17:15:47, bout duration reaches 0.45 at 9.2 min. That lag is near the end of the testable range, where few bin pairs remain, so it needs a longer recording to confirm.
- Slow drifts in activity (on the scale of minutes) are visible in the time plots, but they do not repeat at a fixed period.

| | |
|---|---|
| ![](acf_15_36_29.png) | ![](acf_16_27_55.png) |
| ![](acf_17_15_47.png) | |
