"""Bout detection rule of SchulzeLab: hysteresis on the baseline-subtracted absolute tail angle.

`detect_bouts_hysteresis` is copied unchanged from LS_bout_detection_old.ipynb (cell 2); `rule_bouts` applies it as in the
notebook's cell 4 (rolling median baseline over fs/2 frames, subtract, absolute value).
"""
import numpy as np
import pandas as pd


def detect_bouts_hysteresis(
    x, fs, k_high=2.5, k_low=1.5, enter_ms=100, exit_ms=200,
    min_gap_ms=300, min_dur_ms=100, max_dur_s=15
):
    x = np.asarray(x, dtype=float)
    mu = np.nanmean(x); sd = np.nanstd(x)
    sd = max(sd, 0.5)

    H = mu + k_high*sd
    L = mu + k_low*sd
    enter_n = int(round(enter_ms/1000 * fs))
    exit_n  = int(round(exit_ms /1000 * fs))

    bout = []
    in_bout = False
    count = 0
    start = None

    for i, val in enumerate(x):
        if not in_bout:
            if val > H:
                count += 1
                if count >= enter_n:
                    in_bout = True
                    start = i - enter_n + 1
                    count = 0
        else:
            if val < L:
                count += 1
                if count >= exit_n:
                    end = i - exit_n + 1
                    bout.append((start, end))
                    in_bout = False
                    count = 0
                    start = None

    # merge + duration filter
    merged = []
    gap_n = int(round(min_gap_ms/1000*fs))
    min_n = int(round(min_dur_ms/1000*fs))
    max_n = int(round(max_dur_s*fs))

    for s,e in bout:
        if not merged:
            merged.append([s,e])
        else:
            if s - merged[-1][1] <= gap_n:
                merged[-1][1] = e
            else:
                merged.append([s,e])

    filtered = [(s,e) for s,e in merged if (e-s)>=min_n and (e-s)<=max_n]
    return filtered


def rule_bouts(angle_raw, fs):
    """Frame intervals (start, end) of the bouts in a tail angle (deg per frame, NaN where not measured)."""
    win = max(1, int(round(fs / 2)))
    baseline = pd.Series(angle_raw).rolling(win, center=True, min_periods=1).median().to_numpy()
    angle_bs = np.asarray(angle_raw, dtype=float) - baseline
    b = detect_bouts_hysteresis(x=np.abs(angle_bs), fs=fs)
    return np.array(b, dtype=int).reshape(-1, 2)
