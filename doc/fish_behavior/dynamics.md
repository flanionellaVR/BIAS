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

