# Megabouts and the tail rule against the speed-based bouts

17 recordings, 6026 speed-based bouts, 93 frames/s. Megabouts 0.1.2 with its default settings, run on the 15-segment tail angles (resampled to 10 by Megabouts), the ellipse centre and the tracker's heading. The tail angle of each segment is the direction of the midline segment against the heading.

## Bouts found

| method | bouts | per min | speed-based bouts with an overlap (recall) | bouts that overlap a speed-based bout (precision) |
|---|---:|---:|---:|---:|
| Megabouts tail, default threshold 100 | 0 | 0.0 | 0 % | 0 % |
| Megabouts tail, threshold 10 | 6051 | 60.0 | 92 % | 89 % |
| Megabouts tail, threshold 20 | 4753 | 47.1 | 69 % | 87 % |
| Megabouts tail, threshold 40 | 1186 | 11.8 | 19 % | 94 % |
| Megabouts, heading only | 6595 | 65.4 | 100 % | 89 % |
| SchulzeLab rule, tail angle | 1788 | 17.7 | 38 % | 100 % |
| SchulzeLab rule, tail-tip angle | 1710 | 16.9 | 37 % | 100 % |

## Timing of the matched bouts (method minus speed-based, ms)

| method | onset median (25–75 %) | end median (25–75 %) | duration, speed-based | duration, method |
|---|---:|---:|---:|---:|
| Megabouts tail, default threshold 100 | nan (nan – nan) | nan (nan – nan) | nan | nan |
| Megabouts tail, threshold 10 | -11 (-22 – 11) | -246 (-417 – -129) | 471 | 214 |
| Megabouts tail, threshold 20 | 0 (-11 – 22) | -279 (-441 – -171) | 471 | 161 |
| Megabouts tail, threshold 40 | 22 (10 – 53) | -310 (-471 – -214) | 461 | 107 |
| Megabouts, heading only | -22 (-43 – -11) | -118 (-257 – -43) | 462 | 353 |
| SchulzeLab rule, tail angle | 32 (-32 – 171) | -257 (-441 – -65) | 482 | 161 |
| SchulzeLab rule, tail-tip angle | 42 (-32 – 171) | -246 (-413 – -32) | 461 | 161 |

## Turn direction

Megabouts' sign is the side of the first tail half-beat, ours the sign of the heading change (turns above 10° only; positive = counter-clockwise). Whether a positive Megabouts sign is left or right depends on its angle convention, so both readings are shown.

| method | matched turns | same sign | opposite sign |
|---|---:|---:|---:|
| Megabouts tail, threshold 10 | 3163 | 29 % | 71 % |
| Megabouts tail, threshold 20 | 2512 | 30 % | 70 % |
| Megabouts tail, threshold 40 | 803 | 37 % | 63 % |
| Megabouts, heading only | 3340 | 28 % | 72 % |

## Megabouts categories (tail, threshold 20)

Megabouts' classifier was trained on larval zebrafish tails (10 segments from the swim bladder to the tail tip, 700 Hz). Danionella, our tail geometry and 93 frames/s are outside its training data, so the categories are shown for completeness and are not used for conclusions.

| category | bouts | share |
|---|---:|---:|
| 0 | 13 | 0.3 % |
| 1 | 250 | 5.3 % |
| 2 | 463 | 9.7 % |
| 4 | 244 | 5.1 % |
| 5 | 3403 | 71.6 % |
| 6 | 240 | 5.0 % |
| 7 | 7 | 0.1 % |
| 8 | 45 | 0.9 % |
| 9 | 6 | 0.1 % |
| 10 | 1 | 0.0 % |
| 11 | 14 | 0.3 % |
| 12 | 67 | 1.4 % |
