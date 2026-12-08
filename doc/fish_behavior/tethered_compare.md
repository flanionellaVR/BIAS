# Tethered tail-angle files against the free-swimming recordings

Tethered A: 82193 frames, B: 72892 frames, assumed 120 frames/s (11.4 and 10.1 min). Free-swimming: 17 recordings, 101 min at 93 frames/s. Tail angle = mean of the last 3 segments minus the mean of the first 4. Amplitude = largest deviation from a 0.5 s rolling median inside the burst. Beat frequency = number of tail extrema (prominence ≥ 4°) / 2 / burst duration.

## Bursts by the SchulzeLab rule (her notebook function, unchanged)

| data | bursts | per min | duration, ms | amplitude, ° | peak-to-trough, ° | beat frequency, Hz | beats |
|---|---:|---:|---:|---:|---:|---:|---:|
| tethered A | 90 | 7.9 | 346 (277–383) | 26 (24–84) | 38 | 19.1 (17.4–20.7) | 6.5 |
| tethered B | 59 | 5.8 | 192 (167–217) | 118 (70–148) | 48 | 10.8 (6.7–13.8) | 2.0 |
| free swimming | 1801 | 17.8 | 161 (129–204) | 31 (25–39) | 36 | 11.1 (8.2–13.7) | 1.5 |

## Quiet tail and overall spread

| data | SD of the tail angle, ° | 5–95 % range, ° | share of frames with |angle − baseline| > 10° |
|---|---:|---:|---:|
| tethered A | 10.7 | -6 … 4 | 8.0 % |
| tethered B | 16.4 | -8 … 20 | 3.2 % |
| free swimming | 12.0 | -15 … 20 | 12.4 % |

## Megabouts (tail only) on the tethered files and on the free-swimming data

Tethered: `HeadRestrainedPipeline` with `tail_tracking` at the assumed frame rate; free swimming: the tail part of the full pipeline (from `megabouts_intervals.csv`). The threshold is Megabouts' tail speed threshold (default 100, set for larval zebrafish at 700 Hz).

| data | threshold | bursts | per min | duration, ms | amplitude, ° | peak-to-trough, ° | beat frequency, Hz | beats |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| tethered A | 100 | 3 | 0.3 | 100 (100–104) | 138 (128–155) | 138 | 13.8 (9.4–14.4) | 1.5 |
| tethered A | 40 | 41 | 3.6 | 142 (117–167) | 110 (95–132) | 83 | 15.0 (12.9–18.0) | 2.0 |
| tethered A | 20 | 200 | 17.5 | 150 (117–183) | 25 (22–38) | 40 | 15.8 (14.1–17.1) | 2.5 |
| tethered A | 10 | 216 | 18.9 | 208 (167–377) | 24 (22–28) | 36 | 18.3 (16.7–20.0) | 4.0 |
| tethered B | 100 | 1 | 0.1 | 142 (142–142) | 161 (161–161) | 50 | 21.2 (21.2–21.2) | 3.0 |
| tethered B | 40 | 38 | 3.8 | 146 (127–190) | 132 (114–153) | 61 | 12.2 (8.1–15.7) | 2.0 |
| tethered B | 20 | 73 | 7.2 | 175 (117–267) | 96 (56–143) | 48 | 9.1 (4.9–12.5) | 1.5 |
| tethered B | 10 | 142 | 14.0 | 175 (117–315) | 48 (17–97) | 45 | 5.0 (3.0–9.1) | 1.0 |
| free swimming | 10 | 6051 | 59.8 | 215 (161–280) | 12 (3–25) | 25 | 4.1 (0.0–8.9) | 1.0 |
| free swimming | 20 | 4753 | 47.0 | 161 (118–204) | 11 (3–25) | 28 | 3.6 (0.0–8.9) | 0.5 |
| free swimming | 40 | 1186 | 11.7 | 118 (97–140) | 5 (2–22) | 32 | 0.0 (0.0–6.2) | 0.0 |
