# Real-time tracking of a single larval fish in BIAS: STAR Methods

This document describes the fish tracking algorithm of the BIAS FishTrack plugin.
It follows the structure of the STAR Methods in the Cell Press author guide
(April 2026). The sections that depend on the experiment and not on the software
have placeholders marked **[TO FILL]**. The hardware details were taken from the
lab setup and are marked **[CHECK]**.

For how to use the plugin, see [fishtrack_plugin.md](fishtrack_plugin.md). For
the code structure, see [dev/fishtrack_plugin.md](dev/fishtrack_plugin.md).

## KEY RESOURCES TABLE

| REAGENT or RESOURCE | SOURCE | IDENTIFIER |
|---|---|---|
| **Experimental models: Organisms/strains** | | |
| [TO FILL] Zebrafish line, e.g. *Danio rerio* wild type | [TO FILL] | [TO FILL] |
| **Software and algorithms** | | |
| BIAS (Basic Image Acquisition Software) with the FishTrack plugin | This paper; based on BIAS by IO Rodeo / Janelia | [TO FILL] code DOI (e.g. Zenodo) |
| OpenCV | opencv.org | [TO FILL] version; RRID:SCR_015526 |
| Qt | qt.io | [TO FILL] version |
| LUCID Arena SDK | LUCID Vision Labs | [TO FILL] version |
| **Other** | | |
| LUCID Atlas ATV204S-M camera [CHECK] | LUCID Vision Labs | ATV204S-M |

## EXPERIMENTAL MODEL AND STUDY PARTICIPANT DETAILS

- Species and strain: [TO FILL]
- Developmental stage (days post fertilisation): [TO FILL]
- Sex: [TO FILL] (not determinable at larval stages; state so)
- Husbandry (temperature, light cycle, medium, feeding): [TO FILL]
- Animal numbers per experiment: [TO FILL]
- Ethics approval (committee, protocol number): [TO FILL]

## METHOD DETAILS

### Video acquisition

Larvae were filmed from above with a LUCID Atlas ATV204S-M monochrome camera
[CHECK] through the LUCID Arena SDK. Before tracking started, the camera image
was cropped to the region of interest (ROI); in our setup this was 3640 × 3640
pixels at about 93 frames per second, 8 bit gray [CHECK]. Each frame was
tracked as it arrived, in the BIAS FishTrack plugin. The plugin wrote one record
per frame to a JSON track file. All lengths below are in camera pixels and all
times in seconds unless stated otherwise. Option names are given in
`monospace` with their default values.

### Background image

Before tracking, a background image was computed from the scene. The plugin
kept one frame every `nFramesSkipBgEst` (100) frames. At most 31 frames were
kept: when more arrived, every second frame was dropped and the spacing doubled.
The background was the per-pixel median of the kept frames. A fish that moves
during this time does not appear in the median.

The ROI was a circle, a rectangle or the area between four points (`roiType`, default none), with its border moved inwards by `roiInset` pixels (default 0). An "Auto-fit"
button guessed a rectangle from the background. It took the lit area from the
median brightness of rows and columns, then the strongest straight edge in the
outer 15 % on each side as the tank wall, and placed the ROI 2 pixels inside.
Pixels outside of the ROI were never foreground.

### Foreground

A pixel was foreground if it differed from the background by more than a
threshold. The threshold of each pixel was the largest of:

- `relativeThreshold` (0.15) times the background value,
- `backgroundThreshold` (12) gray levels,
- `edgeThreshold` (0, off) times the local background gradient.

The fish could be required to be darker than the background, brighter, or
either (`fishVsBgMode`, default: either). Small movements of the scene, such as
vibration of the tank, move the edges in the background by a few pixels. To
allow for this, the lower bound was taken from the darkest and the upper bound
from the brightest background pixel within `shiftTolerance` (8) pixels (gray
erosion and dilation with a disc).

To save time the foreground was computed on a reduced grid of
`downsampleFactor` (n = 8) pixels. There were four ways (`algorithm`):

- **Subsample** (default): one pixel, the centre of each n × n block, was
  compared with its bounds.
- **Resize area**: the frame was averaged over n × n blocks and compared with
  bounds made from the averaged background.
- **Full resolution**: every pixel was compared.
- **OpenCL**: every pixel was compared on the GPU. A block was foreground if at
  least 64 of 255 (a quarter) of its pixels were. If OpenCL was not available,
  subsample was used.

### Updating the background

The background followed slow changes of the scene. The image was split into 64
bands of rows. Each frame, one band was blended towards the frame with weight
α = 1 − exp(−Δt / `bgFadeTime`), where Δt was the time since this band was last
updated and `bgFadeTime` was 60 s. The blending was done at 16 bit, so that
small steps were not lost to rounding. The box around the tracked fish, padded
by max(16, a/2) pixels, kept its old background, so that a resting fish did not
fade into the background. If the fish stayed within 2a of one place for longer
than `bgFadeTime`, this protection ended, and anything that never moved faded
away.

### Candidates

The foreground was dilated by `mergeCells` (1) cells, so that parts of the
fish separated by a gap of one cell formed one blob. Connected blobs (8
neighbours) smaller than `minArea` (200 pixels; half that if fitted again at
full resolution) or larger than 1.5 × `maxArea` (20000 pixels) were dropped.
`maxAreaFactor` (0, off) could limit the area further, to this factor times
the learned area of the fish. The `maxCandidates` (5) largest blobs were kept.
With `rankByDistance` (off), they were ranked instead by their distance to the
last position of the fish, and `globalCandidates` (1) blobs most like the fish
in size anywhere in the image were added, so that a lost fish could be found
again.

With `refineFullRes` (on), each candidate was found again at full resolution in
a box around its blob. Holes and gaps up to `fillHoles` (6) pixels were closed
(morphological closing with a disc, then filling of enclosed holes), because
over some backgrounds only the edges of the transparent larva differ.

Each candidate was described by an ellipse from the image moments of its
pixels: centre, direction θ of the major axis, semi-axes a and b (two standard
deviations), and area. With `weightByContrast` (on), each pixel was weighted by
its difference to the background for the centre and the direction. This
favours the dark eyes and swim bladder over the transparent tail. If the
weighted pixels were nearly round (largest eigenvalue below 1.5 times the
smallest), the unweighted direction was kept. The shift of the weighted centre
along the axis, relative to a, was stored as the "dark shift".

The contrast of a candidate was its mean difference to the background divided
by its mean threshold.

### Eyes

The eyes were searched in the weighted image of each candidate. Pixels at least
0.6 times the largest weight formed spots. Of all pairs of spots, a pair was
accepted if:

- both spots had at least 4 pixels and one was at most 3 times the other,
- their distance was 0.1–0.8 a,
- the line between them was mostly across the body axis (its component along
  the axis at most half the distance).

The darkest accepted pair (by summed weight) gave the eye midpoint. The eyes
counted as seen if the midpoint was more than 0.2 a from the centre along the
axis; its side of the centre is the head.

### Fish model

The tracker learned what the fish looks like. It kept two masks of 120 × 32
cells in the frame of the fish (head pointing along the long side). A cell was
5a / 120 pixels wide, fixed when learning began. The mask covered 5 semi-axes
along the fish, shifted towards the tail (the head end 1.5 a in front of the
centre).

- The **binary mask** held, for each cell, the fraction of frames in which the
  cell was part of the fish.
- The **gray mask** held the difference to the background of each cell,
  divided by the mean over the fish.

Both were running means over the frames they were learned from:
α = 1 / min(k + 1, `maskAdaptFrames`), where k was the number of frames learned
so far and `maskAdaptFrames` was 500. The same running means gave the mean log
area and the mean log elongation (a/b) of the fish.

### Likelihood of a candidate

For each candidate, the tracker computed:

- **Contrast**: L_c = 1 − exp(−(c − 0.5)), clipped to 0–1, where c is the
  contrast. This is 0.4 just above the threshold and 0.8 at twice the threshold.
- **Area**: Gaussian of the difference of the log area to the learned mean,
  σ = `areaSigma` (0.8).
- **Elongation**: Gaussian of the difference of log(a/b) to the learned mean,
  σ = `shapeSigma` (0.35).
- **Distance**: L_d = exp(−½ (v / `speedScale`)²), where
  v = max(0, d − `positionNoise`) / Δt, d is the distance to the last position,
  `positionNoise` is 20 pixels and `speedScale` is 400 pixels/s.
  `distanceFloor` (0) can set a lower limit.
- **Mask**: the candidate was sampled into the mask frame twice, with the head
  at θ and at θ + π. For each, the similarity to the binary mask was
  Σ w·min(m, p) / Σ w·max(m, p), where p is 1 inside the candidate and m the
  mask value. Each cell was weighted by
  w = u + (1 − u)·|2m − 1|, with u = `unstableCellWeight` (0.25), so cells that
  are sometimes fish and sometimes not count less. L_m was the larger of the
  two similarities.
- **Gray mask** (after 20 learned frames): the cosine similarity of the
  sampled, normalised difference image to the gray mask, again for both
  directions. This was used only for the head direction.

The fish likelihood was L_fish = L_c · L_area · L_elongation · L_d. Area,
elongation and mask terms were 1 until the fish had been learned. After 25
learned frames, the candidate likelihood was L = L_fish · L_m; before, L = L_fish.

### Learning the fish at the start

Until 25 frames were learned, only candidates the size and shape of a larva
were considered: area between `bootstrapMinArea` (100) and `bootstrapMaxArea`
(15000) pixels, and a/b at least `bootstrapMinElongation` (2). Of these, the
largest was taken, preferring candidates that did not touch the image or ROI
border.

### Choosing the fish

With `pathTracking` (on), the fish was chosen by the cheapest path through the
candidates of all frames so far, a Viterbi-like recursion over one frame. Each
candidate of the frame was the end of a path. Its cost was:

- the cost of the best previous path, plus a step cost of ½ (d′ / (`speedScale`·Δt))²,
  with d′ = max(0, d − `positionNoise`), and
- −log(L_c · L_area · L_elongation · L_m) of the candidate.

There was also a path in which the fish was not visible. Staying invisible cost
−log(`pathMissLikelihood`) (0.001) per frame; appearing from it cost
−log(`pathEnterLikelihood`) (0.001). If the invisible path was cheapest, no
fish was reported for this frame. Costs were kept relative to the cheapest path.

Without path tracking, the candidate with the highest L was taken if L was at
least `minLikelihood` (0). After the fish was lost for `lostAfter` (0.5 s), the
distance term was ignored and the fish needed L ≥ `acquireLikelihood` (0, off).
The position of a fish with L below `confirmLikelihood` (0) was not used to
look for the next one.

### Rejecting what is not the fish

Before scoring, candidates were removed if they could not be the fish:

- **Reflections**: of two candidates closer than `reflectionDistance` (3)
  semi-axes, the one farther from the centre of the tank (or ROI) was taken to
  be a mirror image in the glass and dropped.
- **Outside the tank** (`tankLeft`, `tankTop`, `tankWidth`, `tankHeight`;
  default not set): a candidate outside was kept only if it continued the fish
  followed so far and its contrast was at least `outsideMinContrast` (0.9)
  times the mean contrast of the fish inside the tank.
- **Too far**: farther from the last found position than
  `maxSpeed` (2000 pixels/s) times the time since, plus `reachSlack` (80 pixels).

Once the fish had been lost for `moveToAcquireAfter` (0.5 s), only candidates
seen to move could pick it up again, unless they were where it was lost (within
`reachSlack`). To know which candidates move, all candidates were followed
from frame to frame as short tracklets: each continued the nearest tracklet
within `maxSpeed`·Δt + `reachSlack`, tracklets ended after 0.3 s without a
match, and a candidate moved if its tracklet had been farther than
max(`movedRadius` (25), 0.3 a) from its position within the last
`movedWindow` (1 s). When picking up, candidates also needed
L_fish ≥ `acquireMinFishLikelihood` (0.3).

A candidate picked up after a loss had to swim away: within `boutWindow`
(0.3 s) it had to move more than half a semi-axis (if `boutWindow` is 0: more
than 0.2 a from where it was picked up). With `pickedUpMustMove` (on), if it
did not within `mustMoveWithin` (5 s), it was taken as not the fish. Also, the
mean of L_fish of what was followed, over `fishLikelihoodWindow` (3 s), had to
stay at least `minFollowFishLikelihood` (0.2). If either failed, the fish
counted as lost and the place was marked as a static spot.

Static spots were places where something that did not move had been tracked.
Candidates there were ignored for 2 × `bgFadeTime`, while the background might
still show what had been there.

### Relearning

The fish model was discarded and learned again if:

- for longer than `relearnAfter` (5 s), less than a quarter of the tracked
  frames (exponential mean over `relearnAfter`) had the size and shape of a
  larva (see above), or
- what was learned did not move more than 0.2 a for `mustMoveWithin` (5 s),
  and its eyes were seen in no more than half of these frames. A resting larva
  shows its eyes; a mark on the tank does not. With `stillAnywhere` (off), the
  time counted from the last movement rather than from learning. The place
  became a static spot.

### Head direction

The ellipse gives the axis of the fish but not which end is the head. The
direction θ was kept or turned by π by a vote, summing:

- the binary mask similarity with the head at θ minus that at θ + π,
- 3 × the same difference for the gray mask,
- +1 or −1 for the side of the eyes, if seen;
  otherwise ±0.3 for the side of the dark shift if it was more than 0.03 a;
  otherwise, before a mask existed and with `headFromShape` (on), ±0.3 for the
  thinner end of the blob being the tail (third moment along the axis, if its
  magnitude was over 0.15),
- 0.5 × cos(θ − direction of motion), if the fish moved faster than
  0.25 × `speedScale`,
- 2 × cos(θ − θ of the previous frame), if the previous frame was less than
  0.1 s ago (a fish does not turn around between two frames).

A negative vote turned θ around. If the vote was smaller than 0.02 in
magnitude, the direction closest to the previous frame was taken.

### Learning from a frame

The masks were updated from a frame only if:

- the mask likelihood was good: L ≥ `maskUpdateLikelihood` (0.3); with
  `learnFromContinuity` (off) instead L_d ≥ 0.5 and L_m ≥ 0.3,
- the head direction was sure: |vote| ≥ 0.3 and θ had not turned around since a
  previous frame less than 0.1 s ago, and
- the fish did not touch the image or ROI border.

Before a mask existed, every chosen candidate not touching the border was
learned.

### Position

The reported position (x, y) was the midpoint of the eyes. Where the eyes were
seen on the head side, their position relative to the ellipse (along and across
the axis, in units of a) was learned as a running mean over up to 200 frames.
Where the eyes were not seen, this learned offset was added to the ellipse
centre (initial guess: 0.8 a ahead). The track file also gives the ellipse
(a, b, θ, area) and the likelihoods.

If origin points were set (4 points for a rectangle ROI, 3 on the
circumference for a circle ROI), x and y were given relative to the mean of the
4 points or the centre of the circle, with y pointing up and θ measured
counter-clockwise.

### Several fish

With `numFish` > 1 each fish had its own model and its own track, and was followed
as a single fish is. Each fish first chose its candidate as above. Where two fish
chose the same candidate, the pair of candidates (or none) with the smallest sum of
costs was taken for them, a cost being −log of the likelihood of the candidate for
that fish (its path cost with path tracking). A candidate at least
`splitAreaFactor` (1.6) times the area of one fish could be taken by two fish; its
pixels were then split by 2-means started at the last positions of the two fish,
and each part was fitted on its own. A frame was learned only if no other fish was
within `learnClearance` (6) semi-axes. A frame counted as found only if all fish
were found.

### Adult fish (`fishType` `adult`)

Adult Danionella seen from above are brighter than the background only in parts
(a ring at the rear of the body, a spot ahead of it), have no eye marks, and their
faint rear comes and goes above the threshold. For them:

- **Candidates.** A candidate was grown into the pixels joined to it which
  differed from the background by `growThreshold` (0.4) × the threshold on the
  frame smoothed over 3 × 3 pixels, within `growReach` (40 px), unless that made it
  more than 5 times larger. The contrast likelihood was not used; instead the peak
  of a candidate (its strongest difference to the background, in thresholds)
  counted with a log-normal likelihood around the running mean of the fish
  (`peakSigma` 0.5), and before a fish had a model only candidates with a peak of
  at least `minPeak` (1.5) were taken.
- **Head direction.** The vote summed 2 × the model (mean of the two mask
  similarities with the head at θ minus that at θ + π, divided by 0.1 and limited
  to ±1), 3 × the cosine between θ and the way swum over the last 0.1 s (if further
  than half a semi-axis), 0.5 × the tail vote and −0.5 for the side of the bright
  mass. The tail vote compared the difference to the background along the axis
  from 2 to 4 semi-axes beyond the centre, within 2 px of the axis, at the two
  ends: the difference of the two means divided by its standard error and by 6,
  limited to ±1, positive if the end at θ + π had more of it (the faint tail). A fish that was followed kept the end nearest to its last heading and
  turned to the other end once the running mean of the votes against it exceeded
  0.8; the mean ran over 0.1 s while the fish swam and over 1 s while it did not.
  The slow evidence, the running mean over 2 s of tail vote − mass side + 4 ×
  motion cosine relative to the heading, turned the fish and its model round below
  −0.3. A blob with a/b < `headMinElongation` (1.25) took its heading from the way
  swum over frames with such a blob, else kept the heading of the frame before,
  and was not learned. If its peak was at least `minPeak`, the frame did not count
  for the running mean of the fish likelihood (`minFollowFishLikelihood`), and for
  a fish without a model its size cost at most 0.9 (so that it was taken only
  where no candidate of the size of a fish was free), unless it touched the
  border of the ROI.
- **Position.** The feature mask of the model was laid on the candidate at the
  shift along its axis (within 20 cells) where the two correlated best
  (`fitPosition`); the point reported was the middle of the model there
  (`positionPoint` `body`), and the head end the front end of the outline mask. For a blob
  with a/b < 1.25 the body point was placed by where the strongest column of the
  feature mask lies in the model.
- **Heading reported.** θ was low-pass filtered with a cut-off of
  `headingFilterHz` (20 Hz) + `headingFilterBeta` (3) × the turning rate in rad/s
  (itself low-passed at 1 Hz); a change of more than 2 rad in one frame was taken
  at once. The head end was laid along the filtered heading from the body point.
- **Background.** A fish kept its background for as long as it was found and for
  `bgKeepLost` (60 s) after it was lost; the places kept were scaled with the
  brightness of the rest of their band of rows.
- **Not the fish.** The rules for ghosts, mirror images and round blobs of larvae
  were off. Instead a fish which had not moved for `stealAfterStill` (2 s) gave way
  to a candidate of the size of a fish which had kept moving for 1 s, had a fish
  likelihood of at least 0.4 and was taken by no fish, at most once in 5 s.

### Predicted positions

A fish not found for up to `predictFor` (0.1 s) was reported where it would be at
its last speed (the running mean of the steps of its body point over about 0.03 s),
marked as predicted and not counted as found.

### Fish model file

With `fishModelFilePath` set, the models of the fish were written at the end of a
capture and read at the start of the next one for the same `fishType` and
`numFish`. A model read was tried for 1 s and dropped if its fish was found with
it in fewer than 90% of the frames.

## QUANTIFICATION AND STATISTICAL ANALYSIS

The tracker was validated by replaying recorded videos through it offline with
the same code as in BIAS. No statistical tests were done.

- **Found rate**: the share of frames with a fish found. For recording
  15_08_55 [TO FILL: recording details, n frames], it rose from 78.7 % with the
  settings at the time to 97.9 % with `shiftTolerance` 3 and
  `downsampleFactor` 4. For recording 15_30_25 it was 96.9 %.
- **Head–tail flips**: frames in which θ turned by more than 90° from the
  previous frame. In 15_08_55 these fell from 81 to 0 after the gray mask, the
  continuity term of the head vote, and the learning gate were added.
- **Jumps**: steps between consecutive frames faster than 1000 pixels/s. In
  15_08_55 these fell from 86 to 59 with the same changes.
- **Eye position**: in a synthetic test image the eye midpoint was found with
  an error of 0.6 pixels (the unit test requires < 3 pixels).
- **Processing time** per frame [TO FILL: computer]: mean 3.37 ms, 99th
  percentile 4.13 ms for 15_08_55; mean 4.3 ms, 99th percentile 6.8 ms for
  15_30_25. At about 93 frames per second a frame arrives every 10.8 ms.

[TO FILL] Statistics of the experiments themselves (tests, n, what n
represents, dispersion measures, significance thresholds, software).

## Data and code availability

- [TO FILL] Videos and track files: repository and accession.
- The code is in the BIAS repository, plugin `src/plugin/fishtrack`.
  [TO FILL] DOI of the archived version.
- Any additional information required to reanalyse the data reported in this
  paper is available from the lead contact upon request.
