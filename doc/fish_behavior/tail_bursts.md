# Tail bursts inside speed-based bouts

Tail bursts: Megabouts tail pipeline with threshold 10 (the setting that matched the speed-based bouts best), heading-only Megabouts bouts, and the SchulzeLab rule (copied from her notebook). A burst belongs to a speed-based bout if it starts inside it (50 ms of tolerance before the start).

| method | speed-based bouts | with 0 bursts | with 1 | with 2 | with 3 or more | bursts | bursts outside any speed-based bout |
|---|---:|---:|---:|---:|---:|---:|---:|
| Megabouts tail (threshold 10) | 6026 | 638 | 3448 | 1744 | 196 | 6051 | 66 |
| Megabouts heading only | 6026 | 469 | 2710 | 2697 | 150 | 6595 | 419 |
| SchulzeLab rule | 6026 | 4138 | 1887 | 1 | 0 | 1788 | 134 |

## The second burst of a speed-based bout (Megabouts tail, threshold 10)

2154 pairs of consecutive bursts inside one speed-based bout (1940 bouts, 32 % of all).

- Gap between the end of the first burst and the start of the second: median 86 ms (25–75 %: 32–161).
- Speed between the bursts: median trough 14 mm/s, against a median peak of 62 mm/s of the first and 61 mm/s of the second burst.
- The second burst raises the speed by at least 10 mm/s over the trough in 91 % of the pairs (median rise 45 mm/s). In the others the speed does not separate the two bursts.
- Heading change over the second burst alone: median |change| 7.1° (25–75 %: 3.3–15.4°); 38 % exceed 10°. Whole speed-based bouts with a single burst: median 11.9°.
- Pairs where the speed does separate the bursts (1958): median |heading change| of the second burst 7.4°; where it does not (196): 5.2°.

## Tail bursts without a speed-based bout

66 Megabouts tail bursts (threshold 10) start outside every speed-based bout. Their peak speed has a median of 40 mm/s (speed-based bouts: 58 mm/s); the heading change has a median |change| of 8.1°; 62 % reach 20 mm/s.
