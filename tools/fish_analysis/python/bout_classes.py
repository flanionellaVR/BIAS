"""How well does the tail map to the movement update of a bout? Movement classes, tail features, embedding, fan plot.

usage: pixi run python bout_classes.py <fish_analysis_out2> <doc_dir>

Input: the frames tables of the current fish_measure (15 midline segment angles) and doc_dir/bouts.csv (speed-based bouts).
Per bout (movement update, from the ellipse centre and the tracker's heading):
  heading change   signed, positive = counter-clockwise (left), mean of 3 frames before the bout start to 3 frames after its end
  forward / lateral displacement  from the position before the bout to the position after it, in the heading before the bout
  peak speed       from bouts.csv
Movement classes by angular bin (|heading change|): forward <= 10 deg (slow / speedy: below / above the median peak speed),
modest left / right 10-30, vigorous left / right 30-90, turn > 90.
Tail features over a window of 15 frames (1/6 s) from the bout start:
  array     per segment the signed mean and the RMS of the angle (15 + 15)
  summary   signed mean tail angle, left and right peak, beat count, active-phase frequency, active duration
  4 / 3 points  the same from the chords between 4 (0, 5, 10, 15) or 3 (0, 8, 15) nodes of the midline, the sort of data a plugin could give
Writes bout_classes.md, bout_classes.csv, bout_classes_*.png into <doc_dir>.
"""
import sys
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.lines import Line2D
from sklearn.ensemble import RandomForestClassifier, RandomForestRegressor
from sklearn.model_selection import GroupKFold, cross_val_predict
from sklearn.metrics import balanced_accuracy_score, accuracy_score, f1_score, confusion_matrix, r2_score, mean_absolute_error
from sklearn.preprocessing import StandardScaler
from sklearn.decomposition import PCA
from sklearn.cluster import KMeans, HDBSCAN
from sklearn.metrics import silhouette_score, adjusted_rand_score, normalized_mutual_info_score
from sklearn.manifold import TSNE
import umap

out_dir, doc_dir = Path(sys.argv[1]), Path(sys.argv[2])
BLUE, RED, GREY, GREEN = "#2c7bb6", "#d7191c", "#999999", "#1a9641"
WIN = 15            # frames, 1/6 s at 93 frames/s
SEG = [f"seg{k}_deg" for k in range(15)]
CLASSES = ["vigorous left", "modest left", "slow forward", "speedy forward", "modest right", "vigorous right", "turn"]
CCOL = {"vigorous left": "#08519c", "modest left": "#6baed6", "slow forward": "#bdbdbd", "speedy forward": "#636363",
        "modest right": "#fb6a4a", "vigorous right": "#a50f15", "turn": "#33a02c"}
rng = 0


def wrap180(d):
    return (np.asarray(d) + 180.0) % 360.0 - 180.0


def cmean(deg):
    return np.degrees(np.angle(np.mean(np.exp(1j * np.radians(deg)))))


def chords(seg_deg, nodes):
    """Angle of the straight line between consecutive nodes (equal segment lengths: the circular mean of the segment angles)."""
    out = []
    for a, b in zip(nodes[:-1], nodes[1:]):
        r = np.radians(seg_deg[:, a:b])
        out.append(np.degrees(np.arctan2(np.nanmean(np.sin(r), axis=1), np.nanmean(np.cos(r), axis=1))))
    return np.column_stack(out)


def window_feats(A):
    """Signed mean and RMS per column over the rows of A."""
    return np.concatenate([np.nanmean(A, axis=0), np.sqrt(np.nanmean(A ** 2, axis=0))])


bouts = pd.read_csv(doc_dir / "bouts.csv")
rows, feat = [], {k: [] for k in ["array", "pts4", "pts3", "tip", "summary", "whole_array"]}
for fp in sorted(out_dir.glob("*_frames.csv")):
    pre = fp.name[: -len("_frames.csv")]
    b = bouts[bouts.recording == pre]
    if b.empty:
        continue
    info = {l.split()[0]: l.split()[1:] for l in (out_dir / f"{pre}_info.txt").read_text().splitlines() if l.split()}
    mm = float(info["mm_per_px"][0])
    df = pd.read_csv(fp)
    found = df.found.to_numpy() == 1
    t = df.t.to_numpy()
    x = np.where(found, df.cx_px * mm, np.nan); y = np.where(found, -df.cy_px * mm, np.nan)
    h = np.where(found, df.heading_deg, np.nan)
    ok = found & (df.body_ok.to_numpy() == 1)
    S = np.array(df[SEG].to_numpy(dtype=float)); S[~ok] = np.nan
    tail = np.where(ok, df.tail_angle_deg, np.nan)
    for r in b.itertuples():
        ia, ib = int(np.searchsorted(t, r.t_start_s)), int(np.searchsorted(t, r.t_end_s))
        if ia < 3 or ib + 3 >= len(t):
            continue
        hb, ha = h[ia - 3:ia], h[ib:ib + 3]
        xb, yb, xa, ya = x[ia - 3:ia], y[ia - 3:ia], x[ib:ib + 3], y[ib:ib + 3]
        if not (np.isfinite(hb).all() and np.isfinite(ha).all() and np.isfinite(xb).all() and np.isfinite(xa).all()):
            continue
        h0 = cmean(hb); dh = float(wrap180(cmean(ha) - h0))
        dx, dy = xa.mean() - xb.mean(), ya.mean() - yb.mean()
        u = np.array([np.cos(np.radians(h0)), np.sin(np.radians(h0))])
        fwd, lat = dx * u[0] + dy * u[1], -dx * u[1] + dy * u[0]          # lateral positive = left
        seg_w = S[ia:ia + WIN]; seg_all = S[ia:max(ib, ia + 3)]
        if np.isfinite(seg_w).any(axis=1).sum() < WIN // 2 or np.isfinite(seg_all).any(axis=1).sum() < 3:
            continue
        tw = tail[ia:ia + WIN]
        c4 = chords(seg_w, [0, 5, 10, 15]); c3 = chords(seg_w, [0, 8, 15]); ct = chords(seg_w, [0, 15])
        feat["array"].append(window_feats(seg_w)); feat["pts4"].append(window_feats(c4)); feat["pts3"].append(window_feats(c3))
        feat["tip"].append(window_feats(ct)); feat["whole_array"].append(window_feats(seg_all))
        feat["summary"].append([np.nanmean(tw), np.nanmax(tw), np.nanmin(tw), r.tail_beats, np.nan_to_num(r.active_hz), r.active_ms])
        rows.append(dict(recording=pre, t_start_s=r.t_start_s, duration_ms=r.duration_ms, peak_speed=r.peak_speed_mm_s,
                         distance=r.distance_mm, dheading=dh, forward=fwd, lateral=lat, tail_mean=np.nanmean(tw)))
D = pd.DataFrame(rows)
F = {k: np.nan_to_num(np.array(v, dtype=float)) for k, v in feat.items()}
n = len(D)
print(n, "of", len(bouts), "bouts used")

# ---- movement classes ----
fw = D.dheading.abs() <= 10
med = float(D.peak_speed[fw].median())
cls = np.empty(n, dtype=object)
a = D.dheading.abs().to_numpy(); sgn = np.sign(D.dheading.to_numpy())
cls[:] = "turn"
cls[(a <= 10) & (D.peak_speed < med)] = "slow forward"
cls[(a <= 10) & (D.peak_speed >= med)] = "speedy forward"
cls[(a > 10) & (a <= 30) & (sgn > 0)] = "modest left"; cls[(a > 10) & (a <= 30) & (sgn < 0)] = "modest right"
cls[(a > 30) & (a <= 90) & (sgn > 0)] = "vigorous left"; cls[(a > 30) & (a <= 90) & (sgn < 0)] = "vigorous right"
D["cls"] = cls
counts = D.cls.value_counts().reindex(CLASSES)
y = D.cls.to_numpy(); groups = D.recording.to_numpy()

# ---- the tail sign against the turn direction ----
turn = D[a > 10]
from scipy.stats import spearmanr
rho = spearmanr(turn.tail_mean, turn.dheading, nan_policy="omit")
same = float(np.mean(np.sign(turn.tail_mean) == np.sign(turn.dheading)))
# the same for the signed mean of the whole bout and for forward + lateral displacement
rho_lat = spearmanr(D.tail_mean, D.lateral, nan_policy="omit")
sl = np.polyfit(turn.tail_mean.fillna(0), turn.dheading, 1)

# ---- how well do the tail features predict the class, the update? ----
gkf = GroupKFold(n_splits=5)
speed_feats = np.column_stack([D.peak_speed, D.distance, D.duration_ms])
sets = {"tail array, 15 segments (window 1/6 s)": F["array"],
        "tail array, whole bout": F["whole_array"],
        "tail summary (signed mean, peaks, beats, frequency, duration)": F["summary"],
        "4 midline points (3 chords)": F["pts4"], "3 midline points (2 chords)": F["pts3"], "tail tip only (1 chord)": F["tip"],
        "speed only (peak speed, distance, duration)": speed_feats,
        "15 segments + speed": np.hstack([F["array"], speed_feats]), "4 points + speed": np.hstack([F["pts4"], speed_feats])}
res_rows, preds = [], {}
for name, X in sets.items():
    p = cross_val_predict(RandomForestClassifier(300, min_samples_leaf=3, class_weight="balanced", random_state=rng, n_jobs=-1), X, y, groups=groups, cv=gkf)
    preds[name] = p
    side = lambda c: "left" if "left" in c else ("right" if "right" in c else "straight")
    ps, ys = np.array([side(c) for c in p]), np.array([side(c) for c in y])
    r = dict(features=name, accuracy=accuracy_score(y, p), balanced_acc=balanced_accuracy_score(y, p), f1_macro=f1_score(y, p, average="macro"),
             side_acc=accuracy_score(ys, ps))
    for tgt, col in [("dheading", "dheading"), ("forward", "forward"), ("lateral", "lateral")]:
        pr = cross_val_predict(RandomForestRegressor(300, min_samples_leaf=3, random_state=rng, n_jobs=-1), X, D[col].to_numpy(), groups=groups, cv=gkf)
        r[f"R2_{tgt}"] = r2_score(D[col], pr); r[f"MAE_{tgt}"] = mean_absolute_error(D[col], pr)
        if name == "tail array, 15 segments (window 1/6 s)":
            D[f"pred_{col}"] = pr
    res_rows.append(r)
R = pd.DataFrame(res_rows)
chance_bal = 1 / len(CLASSES); chance_acc = float(counts.max() / n)

# ---- embeddings and clusters ----
Xs = StandardScaler().fit_transform(F["array"])
emb_u = umap.UMAP(n_neighbors=30, min_dist=0.1, random_state=rng).fit_transform(Xs)
emb_t = TSNE(perplexity=40, random_state=rng, init="pca").fit_transform(Xs)
pcs = PCA(n_components=min(10, Xs.shape[1])).fit_transform(Xs)
sil = {}
for k in range(2, 13):
    lab = KMeans(k, n_init=10, random_state=rng).fit_predict(pcs)
    sil[k] = silhouette_score(pcs, lab, sample_size=3000, random_state=rng)
kbest = max(sil, key=sil.get)
km = {k: KMeans(k, n_init=10, random_state=rng).fit_predict(pcs) for k in sorted({kbest, 7})}
hdb = HDBSCAN(min_cluster_size=60).fit_predict(emb_u)
# clusters of the movement update itself (heading change, forward and lateral displacement, peak speed): let the data decide
MV = StandardScaler().fit_transform(np.column_stack([D.dheading.clip(-180, 180), D.forward.clip(-5, 40), D.lateral.clip(-20, 20), D.peak_speed]))
sil_mv = {}
for k in range(2, 13):
    sil_mv[k] = silhouette_score(MV, KMeans(k, n_init=10, random_state=rng).fit_predict(MV), sample_size=3000, random_state=rng)
kmv = max(sil_mv, key=sil_mv.get)
mvl = {k: KMeans(k, n_init=10, random_state=rng).fit_predict(MV) for k in sorted({kmv, 7})}
D["mv_cluster"] = mvl[kmv]; D["mv_cluster_7"] = mvl[7]
pm = cross_val_predict(RandomForestClassifier(300, min_samples_leaf=3, class_weight="balanced", random_state=rng, n_jobs=-1), F["array"], mvl[kmv], groups=groups, cv=gkf)
mv_bal = balanced_accuracy_score(mvl[kmv], pm); mv_acc = accuracy_score(mvl[kmv], pm)
mv_ari = {k: adjusted_rand_score(y, v) for k, v in mvl.items()}
D["umap1"], D["umap2"] = emb_u[:, 0], emb_u[:, 1]
D["tsne1"], D["tsne2"] = emb_t[:, 0], emb_t[:, 1]
D["cluster_k"] = km[kbest]; D["cluster_7"] = km[7]; D["cluster_hdbscan"] = hdb
D.to_csv(doc_dir / "bout_classes.csv", index=False, float_format="%.3f")
agree = {name: (adjusted_rand_score(y, lab), normalized_mutual_info_score(y, lab)) for name, lab in
         [(f"k-means k={kbest}", km[kbest]), ("k-means k=7", km[7]), (f"HDBSCAN on UMAP ({len(set(hdb)) - (1 if -1 in hdb else 0)} clusters)", hdb)]}


def cluster_table(lab):
    g = D.assign(c=lab).groupby("c")
    return pd.DataFrame({"bouts": g.size(), "heading change median": g.dheading.median(), "|heading change| median": g.dheading.apply(lambda s: s.abs().median()),
                         "forward median": g.forward.median(), "peak speed median": g.peak_speed.median(),
                         "tail |mean| median": g.tail_mean.apply(lambda s: s.abs().median())})


# ---- report ----
fmt = lambda v: f"{v:.2f}"
md = ["# Tail kinematics and the movement update of a bout", "",
      f"{n} of {len(bouts)} speed-based bouts (the others lack heading or tail data around the bout). Tail features from the first {WIN} frames (1/6 s) of the bout. "
      "Prediction by random forests, 5-fold cross-validation with whole recordings held out.", "",
      "## Classes (by angular bin of the heading change)", "",
      f"Forward: |heading change| <= 10°, split at the median peak speed of forward bouts ({med:.0f} mm/s). Modest 10–30°, vigorous 30–90°, turn > 90° (either side).", "",
      "| class | bouts | share |", "|---|---:|---:|"]
for c in CLASSES:
    md.append(f"| {c} | {counts[c]} | {100 * counts[c] / n:.1f} % |")
md += ["", "## Tail sign against turn direction", "",
       f"Bouts with a heading change above 10° ({len(turn)}). Heading change: positive = counter-clockwise = left. Tail angle: head direction minus tail-end direction.", "",
       f"- Spearman correlation of the signed mean tail angle (window) with the heading change: {rho.statistic:.2f}.",
       f"- Same sign: {100 * same:.0f} % of these bouts (so opposite sign in {100 * (1 - same):.0f} %).",
       f"- Slope: heading change = {sl[0]:.2f} × mean tail angle {sl[1]:+.1f}°.",
       f"- Signed mean tail angle against the lateral displacement (all bouts): Spearman {rho_lat.statistic:.2f}.", "",
       "## How well the tail predicts the update", "",
       f"Chance: balanced accuracy {chance_bal:.2f}, largest class {100 * chance_acc:.0f} % of the bouts. 'Side' = left, straight or right.", "",
       "| features | accuracy | balanced accuracy | macro F1 | side accuracy | R² heading change | R² forward | R² lateral |",
       "|---|---:|---:|---:|---:|---:|---:|---:|"]
for r in R.itertuples():
    md.append(f"| {r.features} | {r.accuracy:.2f} | {r.balanced_acc:.2f} | {r.f1_macro:.2f} | {r.side_acc:.2f} | {r.R2_dheading:.2f} | {r.R2_forward:.2f} | {r.R2_lateral:.2f} |")
cm = confusion_matrix(y, preds["tail array, 15 segments (window 1/6 s)"], labels=CLASSES, normalize="true")
md += ["", "Confusion matrix, 15 segments (row = true class, column = predicted, share of the row):", "",
       "| | " + " | ".join(CLASSES) + " |", "|---|" + "---:|" * len(CLASSES)]
for c, row in zip(CLASSES, cm):
    md.append(f"| {c} | " + " | ".join(f"{100 * v:.0f}" for v in row) + " |")
md += ["", "## Clusters from the tail array", "",
       f"Silhouette by number of clusters (k-means on 10 principal components): " + ", ".join(f"{k}: {v:.2f}" for k, v in sil.items()) + f". Best: k = {kbest}.", "",
       "| clustering | adjusted Rand index vs the bins | normalised mutual information |", "|---|---:|---:|"]
for k, (ari, nmi) in agree.items():
    md.append(f"| {k} | {ari:.2f} | {nmi:.2f} |")
md += ["", f"Clusters (k-means, k = {kbest}):", "", cluster_table(km[kbest]).round(1).to_markdown()]
md += ["", "## Clusters of the movement update itself", "",
       "k-means on heading change, forward displacement, lateral displacement and peak speed (standardised, clipped at ±180°, -5..40 mm, ±20 mm). "
       "Silhouette by k: " + ", ".join(f"{k}: {v:.2f}" for k, v in sil_mv.items()) + f". Best: k = {kmv}. Agreement of the k = {kmv} and k = 7 clusters with the angular bins (adjusted Rand): "
       + ", ".join(f"k = {k}: {v:.2f}" for k, v in mv_ari.items()) + ".", "",
       f"The 15 tail segments predict the k = {kmv} movement clusters with accuracy {mv_acc:.2f} and balanced accuracy {mv_bal:.2f} (chance {1 / kmv:.2f}).", "",
       cluster_table(mvl[kmv]).round(1).to_markdown()]
(doc_dir / "bout_classes.md").write_text("\n".join(md) + "\n", encoding="utf-8")
print("\n".join(md))

# ---- charts ----
def fan(ax, ang_left_negative, length, colors, title):
    ax.set_theta_zero_location("N"); ax.set_theta_direction(-1)     # 0 deg up, clockwise positive = right positive
    th = np.radians(ang_left_negative) % (2 * np.pi)
    for tt, ll, cc in zip(th, length, colors):
        ax.plot([tt, tt], [0, ll], color=cc, lw=0.5, alpha=0.35)
    for lim in (135, 225):
        ax.plot([np.radians(lim)] * 2, [0, np.nanmax(length)], color="k", lw=0.8, ls=":")
    ax.set_yticklabels([]); ax.set_title(title, fontsize=10)
    ax.set_thetagrids(np.arange(0, 360, 45), ["0", "45", "90", "135", "180", "-135", "-90", "-45"])


def embed_fig(emb, name, lab, labnames, lab_col, ttl):
    fig = plt.figure(figsize=(12.5, 5.2))
    ax = fig.add_subplot(1, 2, 1)
    ax.scatter(emb[:, 0], emb[:, 1], s=7, c=[CCOL[c] for c in D.cls], lw=0)
    for k, nm in enumerate([] if lab_col is CCOL else labnames):
        m = (lab == nm)
        ax.scatter(emb[m, 0], emb[m, 1], s=22, facecolors="none", edgecolors=lab_col[nm], lw=0.5, alpha=0.6)
    ax.set(xticks=[], yticks=[], title=ttl)
    ax.legend(handles=[Line2D([], [], marker="o", ls="", color=CCOL[c], label=c) for c in CLASSES], frameon=False, fontsize=8, loc="best", title="fill: movement class")
    ax2 = fig.add_subplot(1, 2, 2, projection="polar")
    fan(ax2, -D.dheading.to_numpy(), np.clip(D.forward.to_numpy(), 0.5, None), [lab_col[x] for x in lab], "ray at the heading change (left negative), length = forward displacement")
    fig.tight_layout(); fig.savefig(doc_dir / f"bout_classes_{name}.png", dpi=130); plt.close(fig)


cl = D.cls.to_numpy()
embed_fig(emb_u, "umap_bins", cl, CLASSES, CCOL, "UMAP of the tail array (outline and fill: movement class)")
pal = plt.get_cmap("tab10")
kcol = {k: pal(k % 10) for k in range(kmv)}
embed_fig(emb_u, "umap_clusters", D.mv_cluster.to_numpy(), list(range(kmv)), kcol, f"UMAP of the tail array (outline: movement cluster, k = {kmv}; fill: angular bin)")
kcol7 = {k: pal(k % 10) for k in range(7)}
embed_fig(emb_u, "umap_clusters7", D.mv_cluster_7.to_numpy(), list(range(7)), kcol7, "UMAP of the tail array (outline: movement cluster, k = 7; fill: angular bin)")
embed_fig(emb_t, "tsne_bins", cl, CLASSES, CCOL, "t-SNE of the tail array (outline and fill: movement class)")

fig, ax = plt.subplots(1, 3, figsize=(14, 4.2))
ax[0].scatter(D.tail_mean, D.dheading, s=4, color=GREY, alpha=.5, lw=0)
xs_ = np.linspace(-20, 20, 2); ax[0].plot(xs_, np.polyval(sl, xs_), color=RED)
ax[0].set(xlim=(-20, 20), ylim=(-180, 180), xlabel="signed mean tail angle, first 1/6 s (°)", ylabel="heading change (°, + left)", title="Tail sign against turn direction")
ax[0].axhline(0, color="k", lw=.5); ax[0].axvline(0, color="k", lw=.5)
ax[1].scatter(D.pred_dheading, D.dheading, s=4, color=BLUE, alpha=.4, lw=0)
ax[1].plot([-180, 180], [-180, 180], color="k", lw=.6)
ax[1].set(xlim=(-120, 120), ylim=(-180, 180), xlabel="predicted from the 15 tail segments (°)", ylabel="measured (°)",
          title=f"Heading change, held-out recordings, R² = {R.R2_dheading.iloc[0]:.2f}")
order = [0, 3, 5, 4, 2, 1, 6]
ax[2].barh([R.features[i].split(" (")[0] for i in order], [R.balanced_acc[i] for i in order], color=[BLUE if i in (0, 1, 2, 3, 4, 5) else GREY for i in order])
ax[2].axvline(chance_bal, color=RED, ls="--"); ax[2].set(xlabel="balanced accuracy, 7 classes", title="Predicting the class"); ax[2].invert_yaxis()
fig.tight_layout(); fig.savefig(doc_dir / "bout_classes_prediction.png", dpi=130)
fig, ax = plt.subplots(figsize=(5.6, 5))
im = ax.imshow(100 * cm, cmap="Blues", vmin=0, vmax=100)
ax.set_xticks(range(7), CLASSES, rotation=45, ha="right"); ax.set_yticks(range(7), CLASSES)
for i in range(7):
    for j in range(7):
        ax.text(j, i, f"{100 * cm[i, j]:.0f}", ha="center", va="center", fontsize=8, color="w" if cm[i, j] > .5 else "k")
ax.set(xlabel="predicted", ylabel="true", title="15 tail segments → movement class (% of row)")
fig.tight_layout(); fig.savefig(doc_dir / "bout_classes_confusion.png", dpi=130)
