# Heading: agreement with the swimming direction and 180° flips

17 recordings, re-tracked with the current `fish_measure`. Swimming direction = velocity of the ellipse centre (5-frame mean). Frames with a speed above 20 mm/s only: the fish swims forward there, so a heading that points more than 90° away from the velocity is wrong.

## Frames where the fish swims fast

| heading cue | frames | pointing opposite (> 90°) | median deviation |
|---|---:|---:|---:|
| current | 135445 | 0.04 % | 7.1° |
| eyes | 110984 | 0.03 % | 6.7° |
| centroid | 135445 | 55.42 % | 161.9° |
| centroid, trusted | 135445 | 11.39 % | 8.4° |
| centroid, full vector | 135445 | 55.00 % | 121.7° |

The same frames for every cue (only frames with the eyes seen, 110984 frames):

| heading cue | pointing opposite (> 90°) | median deviation |
|---|---:|---:|
| current | 0.03 % | 7.0° |
| eyes | 0.03 % | 6.7° |
| centroid | 56.47 % | 163.6° |
| centroid, trusted | 11.70 % | 8.2° |
| centroid, full vector | 56.08 % | 127.9° |

## Where the current heading and the weighted centroid disagree

- Of 135445 fast frames, the two cues point in opposite directions in 75077 (55.43 %).
- In those frames the weighted centroid agrees with the swimming direction in 37 (0 %), the current heading in 75040 (100 %).

## Flips from one frame to the next (heading jumps by more than 135°)

| heading cue | flips | per minute | at > 20 mm/s | at rest (< 5 mm/s) |
|---|---:|---:|---:|---:|
| centroid | 170508 | 1700.33 | 48802 | 84151 |
| centroid, trusted | 56118 | 559.62 | 15923 | 28432 |
| current | 5 | 0.05 | 4 | 1 |

## Turns above 90° per bout

5972 bouts. Heading change from the mean of 3 frames before the bout to the mean of 3 frames after it.

| cue | bouts with a change > 90° | share |
|---|---:|---:|
| current | 169 | 2.8 % |
| centroid | 2225 | 37.3 % |
| centroid, trusted | 986 | 16.5 % |

- Of the 169 bouts with a current heading change above 90°, 5 (3 %) contain a one-frame heading jump of more than 135°.
- 12 (7 %) have a change below 60° with the trusted centroid heading.
