# Tail kinematics and the movement update of a bout

5969 of 6026 speed-based bouts (the others lack heading or tail data around the bout). Tail features from the first 15 frames (1/6 s) of the bout. Prediction by random forests, 5-fold cross-validation with whole recordings held out.

## Classes (by angular bin of the heading change)

Forward: |heading change| <= 10°, split at the median peak speed of forward bouts (58 mm/s). Modest 10–30°, vigorous 30–90°, turn > 90° (either side).

| class | bouts | share |
|---|---:|---:|
| vigorous left | 511 | 8.6 % |
| modest left | 928 | 15.5 % |
| slow forward | 1365 | 22.9 % |
| speedy forward | 1365 | 22.9 % |
| modest right | 1097 | 18.4 % |
| vigorous right | 534 | 8.9 % |
| turn | 169 | 2.8 % |

## Tail sign against turn direction

Bouts with a heading change above 10° (3239). Heading change: positive = counter-clockwise = left. Tail angle: head direction minus tail-end direction.

- Spearman correlation of the signed mean tail angle (window) with the heading change: 0.70.
- Same sign: 75 % of these bouts (so opposite sign in 25 %).
- Slope: heading change = 2.28 × mean tail angle +7.7°.
- Signed mean tail angle against the lateral displacement (all bouts): Spearman 0.23.

## How well the tail predicts the update

Chance: balanced accuracy 0.14, largest class 23 % of the bouts. 'Side' = left, straight or right.

| features | accuracy | balanced accuracy | macro F1 | side accuracy | R² heading change | R² forward | R² lateral |
|---|---:|---:|---:|---:|---:|---:|---:|
| tail array, 15 segments (window 1/6 s) | 0.44 | 0.46 | 0.45 | 0.59 | 0.57 | 0.33 | 0.44 |
| tail array, whole bout | 0.38 | 0.38 | 0.36 | 0.54 | 0.39 | 0.26 | 0.30 |
| tail summary (signed mean, peaks, beats, frequency, duration) | 0.40 | 0.40 | 0.39 | 0.54 | 0.48 | 0.66 | 0.29 |
| 4 midline points (3 chords) | 0.37 | 0.40 | 0.38 | 0.53 | 0.49 | 0.27 | 0.31 |
| 3 midline points (2 chords) | 0.35 | 0.38 | 0.36 | 0.51 | 0.48 | 0.25 | 0.29 |
| tail tip only (1 chord) | 0.26 | 0.26 | 0.25 | 0.45 | 0.19 | 0.07 | 0.17 |
| speed only (peak speed, distance, duration) | 0.38 | 0.30 | 0.27 | 0.45 | -0.06 | 0.75 | -0.09 |
| 15 segments + speed | 0.55 | 0.51 | 0.48 | 0.61 | 0.57 | 0.83 | 0.52 |
| 4 points + speed | 0.51 | 0.48 | 0.44 | 0.57 | 0.50 | 0.83 | 0.39 |

Confusion matrix, 15 segments (row = true class, column = predicted, share of the row):

| | vigorous left | modest left | slow forward | speedy forward | modest right | vigorous right | turn |
|---|---:|---:|---:|---:|---:|---:|---:|
| vigorous left | 65 | 13 | 4 | 9 | 2 | 1 | 6 |
| modest left | 13 | 29 | 19 | 29 | 7 | 2 | 1 |
| slow forward | 3 | 9 | 55 | 15 | 13 | 4 | 1 |
| speedy forward | 5 | 18 | 19 | 41 | 14 | 4 | 0 |
| modest right | 1 | 9 | 21 | 22 | 32 | 14 | 1 |
| vigorous right | 2 | 2 | 7 | 10 | 15 | 60 | 4 |
| turn | 30 | 1 | 1 | 2 | 3 | 26 | 37 |

## Clusters from the tail array

Silhouette by number of clusters (k-means on 10 principal components): 2: 0.21, 3: 0.22, 4: 0.20, 5: 0.20, 6: 0.18, 7: 0.18, 8: 0.18, 9: 0.17, 10: 0.17, 11: 0.16, 12: 0.16. Best: k = 3.

| clustering | adjusted Rand index vs the bins | normalised mutual information |
|---|---:|---:|
| k-means k=3 | 0.07 | 0.10 |
| k-means k=7 | 0.05 | 0.09 |
| HDBSCAN on UMAP (4 clusters) | -0.00 | 0.02 |

Clusters (k-means, k = 3):

|   c |   bouts |   heading change median |   |heading change| median |   forward median |   peak speed median |   tail |mean| median |
|----:|--------:|------------------------:|--------------------------:|-----------------:|--------------------:|---------------------:|
|   0 |    1482 |                   -12.6 |                      16.5 |             11.4 |                58.5 |                 13.6 |
|   1 |    3504 |                    -0.1 |                       8.8 |             11   |                56.3 |                  5.2 |
|   2 |     983 |                    18.5 |                      22.8 |             12.4 |                61.5 |                  9.9 |

## Clusters of the movement update itself

k-means on heading change, forward displacement, lateral displacement and peak speed (standardised, clipped at ±180°, -5..40 mm, ±20 mm). Silhouette by k: 2: 0.30, 3: 0.32, 4: 0.32, 5: 0.27, 6: 0.26, 7: 0.27, 8: 0.27, 9: 0.25, 10: 0.25, 11: 0.25, 12: 0.25. Best: k = 4. Agreement of the k = 4 and k = 7 clusters with the angular bins (adjusted Rand): k = 4: 0.24, k = 7: 0.18.

The 15 tail segments predict the k = 4 movement clusters with accuracy 0.65 and balanced accuracy 0.67 (chance 0.25).

|   c |   bouts |   heading change median |   |heading change| median |   forward median |   peak speed median |   tail |mean| median |
|----:|--------:|------------------------:|--------------------------:|-----------------:|--------------------:|---------------------:|
|   0 |    1637 |                     2.6 |                       9.6 |             18.1 |                73.7 |                  6.4 |
|   1 |     683 |                   -43.1 |                      43.1 |              8.6 |                55.1 |                 15.1 |
|   2 |    3147 |                    -1   |                       7.8 |              9.8 |                51.6 |                  6   |
|   3 |     502 |                    61   |                      61   |              7.2 |                55.1 |                 14.8 |
