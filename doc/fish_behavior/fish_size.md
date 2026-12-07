# Fish size and motion blur

17 recordings, 559959 frames with the fish found.

## Size

| measure (all frames) | median (mm) | 5–95 % | SD |
|---|---:|---:|---:|
| midline length (head to tail tip) | 6.85 | 4.68–10.34 | 1.83 |
| ellipse length (2a) | 7.10 | 5.28–10.14 | 1.50 |
| ellipse width (2b) | 1.50 | 1.33–1.74 | 0.16 |
| area (mm²) | 7.06 | 5.54–8.83 | 1.05 |

Resting (< 5 mm/s) against swimming (> 30 mm/s):

| | resting | swimming |
|---|---:|---:|
| midline length (mm) | 7.08 | 6.30 |
| ellipse length (mm) | 7.29 | 6.56 |
| ellipse width (mm) | 1.48 | 1.61 |
| area (mm²) | 7.10 | 6.90 |

## Per recording (medians)

| recording | min after 15:00 | midline (mm) | ellipse length | ellipse width | area (mm²) |
|---|---:|---:|---:|---:|---:|
| 15_07_59 | 8 | 6.27 | 7.20 | 1.44 | 6.8 |
| 15_08_55 | 9 | 9.25 | 9.09 | 1.33 | 7.4 |
| 15_32_35 | 33 | 5.91 | 6.85 | 1.51 | 6.5 |
| 15_36_29 | 36 | 6.56 | 7.03 | 1.52 | 7.1 |
| 16_11_46 | 72 | 6.14 | 6.68 | 1.51 | 6.6 |
| 16_20_02 | 80 | 7.55 | 7.56 | 1.46 | 7.2 |
| 16_22_55 | 83 | 7.69 | 7.59 | 1.46 | 7.1 |
| 16_27_55 | 88 | 7.27 | 7.52 | 1.49 | 7.5 |
| 16_46_06 | 106 | 7.12 | 7.24 | 1.47 | 7.0 |
| 16_51_25 | 111 | 7.44 | 7.41 | 1.47 | 7.1 |
| 16_52_49 | 113 | 7.11 | 7.31 | 1.49 | 6.8 |
| 16_58_05 | 118 | 7.62 | 7.46 | 1.45 | 7.2 |
| 17_03_02 | 123 | 7.84 | 7.86 | 1.47 | 7.3 |
| 17_07_42 | 128 | 7.07 | 7.12 | 1.49 | 7.1 |
| 17_12_02 | 132 | 6.41 | 6.56 | 1.46 | 6.7 |
| 17_15_47 | 136 | 6.41 | 6.71 | 1.55 | 6.9 |
| 17_40_17 | 160 | 6.18 | 6.61 | 1.49 | 6.5 |

Trend over the afternoon (Spearman, recordings):

- midline: r = -0.02, p = 0.940
- ellipse length: r = -0.30, p = 0.236
- ellipse width: r = 0.23, p = 0.376
- area: r = -0.09, p = 0.736

Within a recording, the 1-minute median midline length varies by an SD of 0.79 mm and the width by 0.03 mm (median over recordings).

## Motion blur: tracking against speed

Speed is that of the ellipse centre. 'Shift' is the distance it moves in one frame (93 frames/s), in px (1 px = 0.136 mm); the blur within the exposure is at most this much.

| speed (mm/s) | frames | shift (px/frame) | ellipse length (mm) | ellipse width (mm) | midline (mm) | area (mm²) | likelihood | eyes seen | tail/body measured |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 0–2 | 195991 | 0.1 | 7.17 | 1.48 | 6.94 | 7.0 | 0.68 | 95 % | 100 % |
| 2–5 | 86757 | 0.3 | 7.54 | 1.47 | 7.34 | 7.2 | 0.65 | 94 % | 100 % |
| 5–10 | 71562 | 0.6 | 7.25 | 1.49 | 7.01 | 7.1 | 0.63 | 93 % | 100 % |
| 10–20 | 69637 | 1.1 | 7.14 | 1.51 | 6.94 | 7.1 | 0.61 | 92 % | 100 % |
| 20–40 | 61338 | 2.3 | 6.91 | 1.54 | 6.70 | 7.0 | 0.58 | 89 % | 100 % |
| 40–60 | 43969 | 3.9 | 6.55 | 1.61 | 6.29 | 6.9 | 0.54 | 81 % | 100 % |
| 60–80 | 22599 | 5.3 | 6.35 | 1.65 | 6.09 | 6.8 | 0.50 | 71 % | 100 % |
| 80–120 | 5797 | 6.9 | 6.37 | 1.65 | 6.13 | 7.0 | 0.48 | 63 % | 100 % |
| 120– | 468 | 11.1 | 6.66 | 1.65 | 6.12 | 7.3 | 0.42 | 42 % | 100 % |
