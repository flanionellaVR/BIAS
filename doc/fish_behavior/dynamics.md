## Speed at the start and end of a bout

Speed of the first and last frame of each bout. A bout from rest starts when the speed crosses 5 mm/s and ends when it falls below 2.5 mm/s, so these speeds sit near the thresholds by definition; bouts split off a longer swim episode start or end at the speed minimum between two peaks.

| | bouts | median (mm/s) | 25th pct | 75th pct | 95th pct |
|---|---:|---:|---:|---:|---:|
| start, from rest | 2083 | 3.9 | 3.1 | 5.0 | 7.5 |
| start, split | 3943 | 10.6 | 6.8 | 15.2 | 22.5 |
| end, to rest | 2083 | 2.9 | 2.6 | 3.3 | 5.0 |
| end, split | 3943 | 9.0 | 5.4 | 13.2 | 19.9 |

Peak speed median 57.7 mm/s. Split starts: 65.4 % of bouts.

## Velocity and acceleration of bouts and inter-bout periods

Speed is the smoothed speed of the analysis; acceleration its central difference (m/s²). Lines: median, bands: 25th to 75th percentile. Inter-bout period: from the last frame of one bout to the first frame of the next (split bouts have none).

| | median | at 25 % | at 50 % | at 75 % |
|---|---:|---:|---:|---:|
| bout speed (mm/s) | 20.5 | 46.7 | 26.3 | 12.2 |
| bout acceleration (m/s²) | -0.04 | 0.06 | -0.12 | -0.08 |
| inter-bout speed (mm/s) | 1.5 | 1.8 | 1.2 | 0.9 |
| inter-bout acceleration (m/s²) | -0.002 | -0.009 | -0.004 | 0.001 |

Median bout profile peaks at 24 % of the bout. Largest median acceleration 0.52 m/s², largest median deceleration -0.12 m/s². Inter-bout period median 0.30 s (25th-75th pct 0.12-1.18 s).

## Turning during the inter-bout period

Net heading change from 3 frames after the end of a bout to 3 frames before the next onset (the frames the bout's own heading change already counts are left out); 1605 inter-bout periods. A change above 10 deg is a turn. When: the time the heading first reaches half its net change.

| net heading change, abs | share of inter-bout periods |
|---|---:|
| below 2 deg | 49.0 % |
| 2-5 deg | 18.8 % |
| 5-10 deg | 14.1 % |
| 10-30 deg | 16.9 % |
| above 30 deg | 1.1 % |

Turned: **18.0 %** (left 52 % of those), median 15.5 deg (all periods: median abs 2.2 deg).

| inter-bout period | periods | turned (%) | abs change median (deg) | half change reached, median (s after bout end) | ... (fraction of the period) |
|---|---:|---:|---:|---:|---:|
| 0-0.25 s | 500 | 0.4 | 0.5 | 0.06 | 0.52 |
| 0.25-0.5 s | 301 | 3.7 | 1.3 | 0.19 | 0.48 |
| 0.5-1 s | 246 | 17.5 | 3.1 | 0.32 | 0.47 |
| 1-2 s | 201 | 35.8 | 6.2 | 0.56 | 0.40 |
| 2-5 s | 190 | 36.3 | 7.0 | 1.01 | 0.30 |
| >5 s | 167 | 55.1 | 10.7 | 2.61 | 0.34 |

Of the inter-bout turns after a turning bout, 61 % continue in the direction of that bout (n=166); of those before a turning bout, 52 % go the way the next bout turns (n=216). Spearman r between the inter-bout heading change and the previous bout's heading change: 0.10.

Caveat: the heading at rest comes from the fitted ellipse and jitters by a few degrees; changes of a few degrees are within that noise.

## The longest inter-bout periods

All 2066 inter-bout periods (one row each in [rests.csv](rests.csv)); long rests: longer than 5 s.

Median 0.31 s, 90th pct 3.9 s, 99th pct 14.5 s, longest 22 s. Long rests: 170 (8.2 % of periods) take 27.2 min, 27 % of the 101 min recorded; periods over 30 s: 0 (0 % of the time).

Above 1 s (573 periods) the durations fall off much more slowly than an exponential with the same mean (KS D = 0.12); a power law with exponent 1.87 follows the tail better. Long rests are not just an unlucky run of a constant chance to start a bout: the longer the fish has rested, the less likely it is to start one in the next second.

### The 20 longest

| recording | at (min into it) | length (s) | wall distance (mm) | drift (mm) | heading change (deg) | next bout: distance (mm) | peak (mm/s) | abs turn (deg) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 17:12:02 | 0.3 | 22 | 49.4 | 1.3 | 20.1 | 9.4 | 45.8 | 17.2 |
| 16:58:05 | 3.8 | 22 | 31.1 | 1.5 | -22.8 | 3.3 | 36.8 | 17.2 |
| 17:15:47 | 19.0 | 20 | 59.9 | 0.1 | 1.3 | 9.8 | 49.0 | 7.2 |
| 16:58:05 | 1.8 | 19 | 32.1 | 0.8 | 18.5 | 6.8 | 34.9 | 26.8 |
| 17:12:02 | 0.8 | 19 | 46.5 | 0.4 | 11.7 | 12.5 | 50.8 | 0.9 |
| 17:15:47 | 13.7 | 18 | 30.8 | 2.8 | -29.0 | 10.3 | 51.3 | 31.7 |
| 17:15:47 | 8.5 | 18 | 13.4 | 2.1 | -4.6 | 16.6 | 61.2 | 39.2 |
| 16:46:06 | 1.1 | 18 | 35.5 | 1.1 | -24.1 | 11.3 | 32.9 | 83.6 |
| 17:03:02 | 3.8 | 17 | 26.5 | 1.3 | 1.1 | 8.2 | 40.0 | 4.2 |
| 16:27:55 | 14.4 | 17 | 17.8 | 0.3 | -3.7 | 5.1 | 25.7 | 72.5 |
| 16:58:05 | 2.7 | 17 | 50.9 | 0.1 | -15.4 | 16.8 | 55.6 | 18.0 |
| 16:27:55 | 15.1 | 16 | 49.8 | 0.6 | -18.3 | 16.5 | 69.7 | 28.8 |
| 17:15:47 | 6.1 | 16 | 69.8 | 1.0 | 18.2 | 18.5 | 52.3 | 13.4 |
| 16:46:06 | 2.2 | 16 | 22.0 | 0.6 | -10.4 | 6.4 | 29.8 | 79.8 |
| 16:27:55 | 6.2 | 15 | 13.5 | 1.5 | 0.8 | 6.0 | 27.6 | 51.1 |
| 17:15:47 | 2.9 | 15 | 32.2 | 0.8 | 14.4 | 11.3 | 55.8 | 5.0 |
| 17:15:47 | 17.6 | 15 | 93.5 | 0.8 | 0.2 | 17.1 | 58.9 | 7.4 |
| 16:46:06 | 0.2 | 15 | 7.4 | 1.2 | -14.0 | 9.5 | 42.4 | 16.0 |
| 16:27:55 | 5.2 | 15 | 18.5 | 0.8 | 21.1 | 7.2 | 27.9 | 97.1 |
| 16:52:49 | 1.3 | 15 | 65.0 | 2.5 | -57.6 | 10.3 | 49.3 | 46.4 |

### Long rests against short ones

Medians; short: up to 1 s. p: Mann-Whitney U (periods pooled, not independent).

| | short (n=1493) | long (n=170) | p |
|---|---:|---:|---:|
| wall distance at the rest (mm) | 40.4 | 36.9 | 0.91 |
| drift during the rest (mm) | 0.22 | 0.75 | 8.1e-38 |
| bout before: distance (mm) | 10.2 | 11.4 | 0.0029 |
| bout before: peak speed (mm/s) | 49.1 | 50.5 | 0.3 |
| bout before: abs turn (deg) | 11.1 | 10.3 | 0.52 |
| bout after: distance (mm) | 10.1 | 11.2 | 0.021 |
| bout after: peak speed (mm/s) | 51.3 | 48.2 | 0.00055 |
| bout after: abs turn (deg) | 13.1 | 30.7 | 4.5e-13 |
| bout after: duration (ms) | 493 | 482 | 0.34 |
| bout after: tail beats | 3.0 | 3.0 | 0.27 |

24 % of long rests are within 20 mm of a wall (all periods: 28 %). Heading drift during long rests: median abs 10.9 deg, 1.11 deg/s.

Share of each recording spent in long rests against its time of day: Spearman r = 0.66 (p = 0.0042).

Spearman r of the rest length with the next bout's peak speed -0.25, distance -0.12, abs turn 0.27; with the previous bout's distance 0.01.

