# Fish Track Plugin

Fish Track follows one fish (or one zebrafish larva) in the camera image while BIAS captures. It is made for large images (for example 4504 x 4504 pixels) and keeps up with the frame rate of the camera. For each frame it reports where the fish is, which way its head points, and how sure it is. The results go to a track file, to the plugin preview, and to the HTTP interface.

The plugin needs mono 8 bit frames and a background image of the empty tank.

For developers: see [doc/dev/fishtrack_plugin.md](dev/fishtrack_plugin.md).

## How tracking works, in short

Each frame is compared with the background image. Pixels that differ enough are foreground. To save time, this is done on an image reduced by the "Reduce image by" factor. The largest blobs of the foreground are the candidates. Each candidate is fitted with an ellipse at full resolution, in a box around it. Every candidate gets two likelihoods between 0 and 1: a "fish" likelihood (contrast, area, elongation, and distance from the last position) and a "mask" likelihood (how much its shape looks like the fish mask, a running average of the fish learned during the capture). The plugin picks the fish from these, follows it over time, finds the head (from the eyes, the dark front, the mask and the swimming direction), and slowly updates the background image so that things that do not move fade into it.

The full description of the method is in [doc/fishtrack_methods.md](fishtrack_methods.md).

## Workflow

1. Select the plugin: **Plugins > Enabled**, then choose **Fish Track** in the Plugins menu. Open the settings dialog with **Plugins > Settings...**.
2. Make a background image.
   - Set **Mode** to "Compute Background Image".
   - Enter a file for **Background image** (for example `bg.png`). In this mode the file is written, so it need not exist.
   - Start a capture. The fish may swim while you capture; it should move around. The plugin keeps a frame every **Background frame interval** frames.
   - Stop the capture. The plugin computes the median of the kept frames, saves it to the file and uses it for tracking at once. If no file was set, it asks for one.
3. Set **Mode** to "Track Fish". Press **Load** to read the background image (Load reads the file again even if the name did not change).
   - Choose the **Kind of fish** and the **Number of fish**, see [Kind of fish](#kind-of-fish).
4. Set the ROI (region of interest). Only the inside of the ROI is searched.
   - Choose **ROI** "Circle", "Rectangle" or "Four corners".
   - Press **Auto-fit** to guess the ROI from the background image (the lit tank inside its walls). Check the result.
   - Or drag on the background preview on the right of the dialog: drag an edge, a corner or the inside of the ROI to change it; drag outside of it to draw a new one. A circle stays a circle, any other ROI becomes a rectangle.
   - Or type the values into the **Circle** or **Rectangle** fields.
   - "Four corners" is for a tank which is not straight in the image (a square tank seen at a slight angle, so that its sides are not along the rows and columns of the image). Press **Set corners** and click the 4 corners of the tank floor, where the walls meet the bottom; a 1:1 zoom follows the mouse, a right click removes the nearest corner. The ROI is the area between the 4 points, and the origin is their mean (step 6 is then done).
   - **ROI inset** moves the border of any ROI inwards by that many pixels. Use it to keep the bright line where a wall meets the bottom outside of the ROI. The yellow outline shows the border as moved.
5. Camera crop. With "While tracking, the camera sends only the ROI" checked (default), the camera is cropped to the ROI at the start of each capture. The orange rectangle on the background preview shows what the camera will send. See [Camera crop](#camera-crop).
6. Origin (optional). Press **Set origin points** and click on the background preview.
   - Rectangle ROI: click 4 points (for example the corners of the tank). The origin is their mean.
   - Four corners ROI: the 4 corners are the origin points; the origin is their mean.
   - Circle ROI: click 3 points on the circumference. The origin is the centre of the circle through them.
   - A left click adds a point. A right click removes the nearest point.
   - While the button is pressed, a 1:1 zoom of the pixels around the mouse (one camera pixel per screen pixel) is shown next to the mouse, with a crosshair and the pixel coordinates.
   - With an origin, positions in the track file and in the side panel are measured from the origin, x to the right, y up, in camera pixels. Without the right number of points, positions are plain camera pixels.
7. Press **Apply** or **Done**. Changes in the dialog (including the ROI and the origin points) are only used after Apply or Done. Cancel closes the dialog without applying.
8. Start a capture. Watch the **Plugin Preview** tab.

The settings are saved with the BIAS configuration file (the `plugin` section, see [bias_json_config.md](bias_json_config.md)).

## Settings dialog

The settings are in two columns: on the left the image, the background, what counts as foreground and the ROI; next to it the fish, how it is followed and the files. The background preview is on the right. On the background preview: the ROI is yellow, the camera crop orange, the origin points white rings and the origin a magenta cross.

Most settings are only enabled in "Track Fish" mode. "Background frame interval" is only enabled in "Compute Background Image" mode.

| Label in the dialog | JSON key | Meaning |
|---|---|---|
| Mode | `computeBgMode` | "Track Fish" (false) or "Compute Background Image" (true). |
| Background image, ..., Load | `bgImageFilePath` | Background image file (png, jpg, bmp). Read for tracking, written in compute mode. Load reads it again. |
| Background frame interval | `nFramesSkipBgEst` | Frames between two frames kept for the background image. |
| Algorithm | `algorithm` | How the foreground is found, see [Algorithms](#algorithms). |
| Reduce image by | `downsampleFactor` | The foreground is searched on an image reduced by this factor. Not used with "Full resolution". |
| Fit the fish at full resolution | `refineFullRes` | Fit the ellipse at full resolution in a box around each candidate. Not used with "Full resolution". |
| Comparison | `fishVsBgMode` | Fish darker than background, brighter, or any difference. |
| Threshold (fraction of background) | `relativeThreshold` | A pixel is foreground if it differs from the background by this fraction of the background brightness ... |
| Threshold (gray levels, at least) | `backgroundThreshold` | ... and by at least this many gray levels. |
| Minimum area (pixels) | `minArea` | Smallest area of the fish. |
| Maximum area (pixels) | `maxArea` | Blobs larger than this are never the fish (an arm, a change of light). 0: no limit. |
| Smallest fish to learn (pixels) | `bootstrapMinArea` | While the fish is learned at the start, only a candidate this large can be the fish. |
| Merge pieces within (cells) | `mergeCells` | Blobs this many cells of the reduced image apart are one candidate (a larva falls apart into eyes, body and tail). 0: off. |
| Fill holes (pixels) | `fillHoles` | Gaps up to about twice this size in the outline of a candidate are closed and its holes filled. 0: off. |
| Wave tolerance (pixels) | `shiftTolerance` | A pixel only counts if it is darker (or brighter) than all background pixels within this distance. Waves that move the image of the background by up to this much are ignored. 0: off. |
| Unlit frame below (fraction of background) | `minLitFraction` | Pulsed light: a frame darker than this fraction of the background (inside the ROI) is unlit; it is not tracked and not counted. See [Pulsed light](#pulsed-light). 0: off. Also used in "Compute Background Image" mode. |
| ROI, Auto-fit | `roiType` | None, Circle, Rectangle or Four corners (the area between the 4 origin points). Auto-fit guesses a circle or rectangle from the background image. |
| Circle: Center X, Center Y, Radius | `roiCenterX`, `roiCenterY`, `roiRadius` | Circle ROI. |
| Rectangle: Left, Top, Width, Height | `roiLeft`, `roiTop`, `roiWidth`, `roiHeight` | Rectangle ROI. |
| ROI inset (pixels) | `roiInset` | The border of the ROI is moved inwards by this many pixels. 0: off. |
| While tracking, the camera sends only the ROI | `cropCamera` | Crop the camera to the ROI during a capture. |
| Origin: Set origin points (Set corners) | `originPoints` | Points that define the origin, see the workflow; with the Four corners ROI they are also the corners of the ROI, and the button is called "Set corners". The label next to the button shows how many points are set and where the origin is. |
| Kind of fish | `fishType` | "Larva", "Adult Danionella" or "Custom (nothing preset)". Presets the keys listed in [Kind of fish](#kind-of-fish), most of which have no field in the dialog. |
| Number of fish | `numFish` | Number of fish in the tank, see [Several fish](#several-fish). Tested with 1 and 2. |
| Position reported | `positionPoint` | Which point of the fish `x`, `y` is: between the eyes, the centre of the blob, the head end of the fish or the middle of the fish. |
| Background fade time (s) | `bgFadeTime` | The background follows the scene: what does not move fades into it within about this time. 0: the background is not changed. |
| Candidates per frame | `maxCandidates` | Largest blobs scored per frame. |
| Speed scale (pixels per second) | `speedScale` | Speed at which the distance part of the fish likelihood is 0.6 (0.14 at twice this speed). |
| Largest speed (pixels per second) | `maxSpeed` | The fish cannot be farther from its last position than this speed x time + the reach slack. 0: no limit. |
| Reach slack (pixels) | `reachSlack` | See "Largest speed". |
| Mask averaged over (frames) | `maskAdaptFrames` | Frames the fish mask and the running averages are averaged over. |
| Mask update likelihood | `maskUpdateLikelihood` | Likelihood a frame needs to update the fish mask. |
| Path tracking ... | `pathTracking` | The fish is the end of the most likely path over all frames, not the most likely blob in this frame. |
| Before the mask is built: head at the thicker end of the fish | `headFromShape` | While there is no mask yet, the head is the thicker end. |
| Show foreground pixels in the plugin preview | `showForeground` | Mark the foreground pixels (blue) in the plugin preview. |
| Fish model file, ... | `fishModelFilePath` | File with the models of the fish, read at the start of a capture and written at its end, see [Fish model file](#fish-model-file). Empty: no file. |
| Track file, ... | `trackFilePath` | File for the track. Empty: next to the video file, if logging is on. |
| Tracking | - | Mean and maximum time per frame, frames skipped; "no OpenCL device: subsample used" if the GPU was asked for and not found. Updated every 0.5 s. |

The "Smallest fish to learn" and "Maximum area" fields take whole numbers; the dialog rounds a value from the configuration file down to a whole number when you press Apply. "Speed scale", "Largest speed" and "Reach slack" show whole numbers too and round a value from the file to the nearest one.

**Kind of fish in the dialog.** The dialog opens with the kind in use. When you choose another kind, "Speed scale" and "Position reported" show the preset of that kind at once; you can still change them. With Apply or Done all keys of that kind are set to its preset, also those which have no field, and then the values of the dialog. The other fields (thresholds, areas, ROI and so on) keep their values. Choosing the kind that is already in use changes nothing, so values of the configuration file made for that kind are kept. To set a kind back to its preset, apply "Custom (nothing preset)" first and then the kind.

### Algorithms

| Name in the dialog | JSON value | What it does |
|---|---|---|
| Subsample (every n-th pixel) | `subsample` | Compares every n-th pixel of every n-th row with the background. Default. |
| Resize (average of n x n pixels) | `resize_area` | Scales the frame down by averaging, then compares. |
| Full resolution | `full_res` | Compares every pixel. |
| GPU (OpenCL) | `opencl` | Compares every pixel on the GPU, then reduces the result. Falls back to `subsample` if no OpenCL device can be used. |

## JSON configuration keys

All keys are in the `config` object of the plugin section. Missing keys keep their current value. If a key has a wrong type or is below its minimum, the whole configuration is rejected with an error message.

Pixels are pixels of the background image (see [Coordinates](#coordinates)). Areas are in pixels of the full image.

### Shown in the dialog

| Key | Default | Unit | Meaning |
|---|---|---|---|
| `computeBgMode` | `false` | - | true: collect frames for the background image instead of tracking. |
| `bgImageFilePath` | `""` | - | Background image file. |
| `nFramesSkipBgEst` | `100` | frames | Frames between two frames kept for the background. Minimum 1. |
| `algorithm` | `"subsample"` | - | `subsample`, `resize_area`, `full_res` or `opencl`. |
| `downsampleFactor` | `8` | - | Reduction factor n. Minimum 1. |
| `refineFullRes` | `true` | - | Fit candidates at full resolution. |
| `fishVsBgMode` | `"fish_any_difference_bg"` | - | `fish_darker_than_bg`, `fish_brighter_than_bg` or `fish_any_difference_bg`. |
| `relativeThreshold` | `0.15` | fraction | Threshold as a fraction of the background brightness. |
| `backgroundThreshold` | `12` | gray levels | Smallest difference to the background. Minimum 0. |
| `minArea` | `200` | px | Smallest area of the fish. Minimum 1. |
| `maxArea` | `20000` | px | Largest area of a candidate. 0: no limit. |
| `bootstrapMinArea` | `100` | px | Smallest area while the fish is learned. |
| `mergeCells` | `1` | cells | Merge blobs this close (cells of the reduced image). Minimum 0. |
| `fillHoles` | `6` | px | Gaps up to about twice this size in the outline of a candidate are closed and its holes filled. 0: off. Minimum 0. |
| `shiftTolerance` | `8` | px | Wave tolerance. Minimum 0. |
| `minLitFraction` | `0` | fraction | Pulsed light: a frame darker than this fraction of the background (inside the ROI) is unlit; it is not tracked and not counted. See [Pulsed light](#pulsed-light). 0: off. |
| `roiType` | `"none"` | - | `none`, `circle`, `rectangle` or `corners` (the area between the `originPoints`; with fewer than 3 points the whole image is searched). |
| `roiCenterX`, `roiCenterY`, `roiRadius` | `0` | px | Circle ROI. A circle with radius 0 becomes the largest circle that fits into the background image. |
| `roiLeft`, `roiTop`, `roiWidth`, `roiHeight` | `0` | px | Rectangle ROI. A rectangle with width or height 0 becomes the whole background image. |
| `roiInset` | `0` | px | The border of the ROI (of any type) is moved inwards by this many pixels. Minimum 0. |
| `cropCamera` | `true` | - | Crop the camera to the ROI during a capture. |
| `originPoints` | `[]` | px | List of `[x, y]` points clicked on the background image. 4 for a rectangle ROI, 3 for a circle ROI. With `roiType` `corners`: the 4 corners of the ROI, in any order. |
| `fishType` | `"larva"` | - | `larva`, `adult` or `custom`: the kind of fish. Presets the keys listed in [Kind of fish](#kind-of-fish). |
| `numFish` | `1` | fish | Number of fish in the tank. With more than 1 the fish are found as described in [Several fish](#several-fish). Minimum 1. |
| `positionPoint` | `"eyes"` | - | `eyes`, `center`, `head` or `body`: which point of the fish `x`, `y` is. Preset by `fishType`, see [Kind of fish](#kind-of-fish). |
| `bgFadeTime` | `60` | s | Background fade time. 0: fixed background. |
| `maxCandidates` | `5` | - | Candidates per frame. Minimum 1. |
| `speedScale` | `400` | px/s | Speed scale of the distance likelihood. |
| `maxSpeed` | `2000` | px/s | The fish cannot be farther from its last position than `maxSpeed` x time + `reachSlack`. 0: no limit. |
| `reachSlack` | `80` | px | See `maxSpeed`. |
| `maskAdaptFrames` | `500` | frames | Averaging length of the fish mask. Minimum 1. |
| `maskUpdateLikelihood` | `0.3` | 0 to 1 | Likelihood needed to update the mask. |
| `pathTracking` | `true` | - | Path tracking. |
| `headFromShape` | `true` | - | Head at the thicker end while there is no mask. |
| `showForeground` | `false` | - | Mark foreground pixels in the preview. |
| `fishModelFilePath` | `""` | - | File (`.json`) with the models of the fish: read at the start of a capture and written at its end, see [Fish model file](#fish-model-file). Empty: no file. |
| `trackFilePath` | `""` | - | Track file. |

### Only in the configuration file

These keys have no field in the dialog. Set them in the BIAS configuration file or with the `set-configuration` HTTP command.

| Key | Default | Unit | Meaning |
|---|---|---|---|
| `bgVideoInterval` | `30` | s | While the background follows the scene (`bgFadeTime` > 0), it is added to a video every this many seconds. 0: no video. See [Background video](#background-video). |
| `bootstrapMaxArea` | `15000` | px | While the fish is learned, only a blob up to this size can be the fish. 0: no limit. |
| `bootstrapMinElongation` | `2.0` | length / width | While the fish is learned, only a blob at least this elongated can be the fish. |
| `relearnAfter` | `5` | s | If over about this time the fish found mostly did not have the size and shape above (fewer than a quarter of the frames), the mask is forgotten and learned again. 0: never. |
| `mustMoveWithin` | `5` | s | If what was learned has not moved a tenth of its length within this time, it is forgotten (most often a ghost in the background). 0: never. |
| `stillAnywhere` | `false` | - | true: whatever is followed is forgotten once it stays still for `mustMoveWithin` (without showing eyes), not only right after it was learned. |
| `moveToAcquireAfter` | `0.5` | s | Once the fish was not found for longer than this, a candidate is only taken if it is seen to move. 0: off. |
| `movedWindow` | `1.0` | s | A candidate moves once it was more than `movedRadius` away from where it is within this time. |
| `movedRadius` | `25` | px | See `movedWindow`. |
| `acquireMinFishLikelihood` | `0.3` | 0 to 1 | Fish likelihood a candidate needs to be taken after a loss. 0: any. |
| `pickedUpMustMove` | `true` | - | What was picked up after a loss must leave its place within `mustMoveWithin`, or it is dropped. |
| `boutWindow` | `0.3` | s | Leaving its place means moving half a semi-axis within this time (a swim bout). 0: any movement counts. |
| `minFollowFishLikelihood` | `0.2` | 0 to 1 | What is followed is dropped once its fish likelihood, averaged over `fishLikelihoodWindow`, falls below this. 0: off. |
| `fishLikelihoodWindow` | `3.0` | s | See `minFollowFishLikelihood`. |
| `reflectionDistance` | `3.0` | semi-axes | Of two candidates closer than this, only the one nearer the centre of the ROI is kept (the other is the mirror image in the glass wall). 0: off. |
| `tankLeft`, `tankTop`, `tankWidth`, `tankHeight` | `0` | px | The inside of the tank. 0 width: not known. A candidate outside is only taken while the fish is followed and if it is about as dark as inside. Drawn as a magenta rectangle in the plugin preview. |
| `outsideMinContrast` | `0.9` | fraction | Outside the tank, a candidate needs at least this share of the fish's mean contrast inside. |
| `weightByContrast` | `true` | - | Centre and axis weighted by the difference to the background, so that a pale beating tail hardly moves them; the head is the end the dark mass lies towards. Meant for larvae. |
| `unstableCellWeight` | `0.25` | 0 to 1 | Weight of mask cells that were fish about half of the time (the beating tail). 1: all cells count the same. |
| `maxAreaFactor` | `0` | - | Once the fish is known, candidates larger than this times its area are not the fish. 0: off. |
| `shapeSigma` | `0.35` | log | Spread of the area and elongation of the fish, as a standard deviation of the logarithm (0.35 is a factor of about 1.4). |
| `areaSigma` | `0.8` | log | The same for the area alone. |
| `positionNoise` | `20` | px | Jitter of the position, not counted as distance moved. |
| `pathMissLikelihood` | `0.001` | - | Path tracking: likelihood of a frame in which the fish is not visible. |
| `pathEnterLikelihood` | `0.001` | - | Path tracking: likelihood of the fish appearing anywhere after it was not visible. |
| `minLikelihood` | `0` | 0 to 1 | Below this likelihood no candidate is taken: `found` is false. |
| `maxTrackQueueLength` | `10000` | frames | Tracked frames kept for the HTTP track commands. The oldest are dropped. Minimum 1. |
| `previewMaxSize` | `1024` | px | Longer side of the video in the plugin preview. Minimum 64. |
| `splitAreaFactor` | `1.6` | - | Several fish: a candidate at least this many times the area of one fish can be two fish touching each other; it is then split between them. |
| `lostAfter` | `0.5` | s | A fish not found for longer than this is lost: it is picked up again anywhere, not only within reach of where it was. `fishLostAfter`, the name of this key in earlier versions, is still read. |
| `predictFor` | `0.1` | s | A fish which is not found is reported where it would be at the speed it last had, for up to this long; such a frame has `predicted` true in the track file and does not count as found. 0: off. |

### Fixed parameters

These tracker parameters can not be set in the configuration file; they always have these values. They are listed so that the behaviour is fully described (see also [fishtrack_methods.md](fishtrack_methods.md)).

| Parameter | Value | Unit | Meaning |
|---|---|---|---|
| `edgeThreshold` | `0` (off) | - | Factor on the gradient of the background added to the threshold, so that edges of the background need a larger difference. |
| `rankByDistance` | `false` | - | Rank the blobs by their distance to the last position instead of by their size. |
| `globalCandidates` | `1` | blobs | With `rankByDistance`: blobs most like the fish in size anywhere in the image, added to find a lost fish again. |
| `distanceFloor` | `0` | 0 to 1 | Lowest value of the distance likelihood, so that a far candidate much more like the fish can still win. |
| `confirmLikelihood` | `0` | 0 to 1 | A fish found with a lower likelihood is not used as the place to look for the next one. |
| `acquireLikelihood` | `0` (off) | 0 to 1 | Without path tracking: a fish lost for longer than `lostAfter` needs at least this likelihood to be taken again. |
| `learnFromContinuity` | `false` | - | Learn the mask from frames where the fish moved little and matches the mask (distance likelihood ≥ 0.5, mask likelihood ≥ `maskUpdateLikelihood`), instead of from the overall likelihood. |

Example:

```json
"plugin" : {
    "name" : "FishTrack",
    "config" : {
        "computeBgMode" : false,
        "bgImageFilePath" : "D:/data/bg.png",
        "roiType" : "rectangle",
        "roiLeft" : 400, "roiTop" : 380, "roiWidth" : 3700, "roiHeight" : 3700,
        "originPoints" : [[410, 390], [4090, 392], [4088, 4070], [412, 4072]],
        "downsampleFactor" : 8,
        "shiftTolerance" : 8,
        "trackFilePath" : ""
    }
}
```

## Kind of fish

Larval zebrafish and adult Danionella are followed by the same tracker. What differs between them is set by `fishType`:

- `larva` (the default): a dark fish on a bright background with two eyes to find. All keys keep the defaults listed above and in the table below.
- `adult`: an adult Danionella seen from above, brighter than a dark background, with no eye marks. Often only its brightest parts pass the threshold, and its faint rear comes and goes.
- `custom`: nothing is preset.

The preset is applied first; keys given in the same configuration are set after it. A configuration without `fishType` is read as `larva` if `numFish` is 1 and as `adult` if it is larger, as these two cases were before this key existed. BIAS writes every key into its configuration file, so a file saved by BIAS keeps its own values when a later version changes a preset; to take over a preset, send `fishType` alone with the `set-configuration` command, remove the other keys from the file, or apply "Custom (nothing preset)" and then the kind in the settings dialog.

| Key | `larva` | `adult` | Meaning |
|---|---|---|---|
| `positionPoint` | `eyes` | `body` | Which point of the fish `x`, `y` is: `eyes` (the midpoint between the eyes), `center` (the centre of the blob), `head` (the head end of the model of the fish, laid on it by its features) or `body` (the middle of that model). `body` is the steadiest point of an adult: it does not swing with the heading as the head end does (25 px ahead of it), and does not jump when the faint rear of the fish drops below the threshold as the centre of the blob does. With several fish the head end and the centre of the blob are in the track file as well (`head_x`, `head_y`, `center_x`, `center_y`), whichever point is reported. |
| `fitPosition` | `false` | `true` | The place of the fish along its axis is taken from its features, not from the centre of its blob: the feature mask of its model is laid on the blob where the two agree best. |
| `headingFilterHz` | `0` | `20` | The heading reported is smoothed with a low pass of this cut-off (Hz) while the fish holds its heading; the cut-off rises by `headingFilterBeta` Hz per rad/s the fish turns at, so that a turn is followed with little delay. The head end (`head_x`, `head_y`) lies along this heading. 0: off. |
| `headingFilterBeta` | `3` | `3` | See `headingFilterHz`. |
| `headWeightOutline`, `headWeightFeatures` | `1`, `3` | `0`, `0` | Head or tail: weight of the similarity to the outline mask and to the feature mask with the head at either end. |
| `headWeightModel` | `0` | `2` | ... of both masks together, counted fully from a difference of `headModelVoteFull` (0.1). |
| `headWeightEyes` | `1` | `0` | ... of the side the eyes are seen on. |
| `headWeightMass` | `0.3` | `-0.5` | ... of the side the mass of the fish lies on (negative: the mass lies towards the tail). |
| `headWeightShape` | `0.3` | `0` | ... of the thicker end, before there is a model (`headFromShape`). |
| `headWeightMotion` | `0.5` | `3` | ... of the way the fish swims: head first. |
| `headMotionWindow` | `0` | `0.1` | s. The way swum over this long counts, once it is longer than `headMotionMinMove` (0.5) semi-axes. 0: the step from the frame before. |
| `headWeightContinuity` | `2` | `0` | ... of the heading of the frame before. |
| `headWeightTail` | `0` | `0.5` | ... of the faint tail beyond one end of the blob. |
| `headFlipTime` | `0` | `0.1` | s. A fish that is followed keeps the end nearest to its last heading and turns to the other end only once the votes for it, averaged over about this long, exceed `headFlipThreshold` (0.8). 0: each frame decides. |
| `headFlipStillTime` | `0` | `1` | s. The same while the fish is not seen to swim: it does not turn round on the spot. 0: as `headFlipTime`. |
| `headSlowTime` | `0` | `2` | s. The slow evidence for the head: the mean over about this long of `headSlowTail` (1) x the tail, `headSlowMass` (`0`, adult `-1`) x the side of the mass and `headSlowMotion` (`0`, adult `4`) x the way it swims. Below -`headSlowReverse` (`0.15`, adult `0.3`) the fish and its model are turned round. 0: off. |
| `headMinElongation` | `0` | `1.25` | A blob less elongated than this (length over width) has no axis to go by: its heading is the way the fish swims, else the heading it had, and nothing is learned from the frame. 0: off. |
| `minHeadVoteForLearning` | `0.3` | `0.5` | A frame is learned only if the head votes agree with the heading by this much. |
| `learnNeedsHeadAtStart` | `false` | `true` | ... also before there is a model. |
| `learnClearance` | `6` | `6` | semi-axes. Several fish: a frame is learned only if no other fish is this near. |
| `growThreshold` | `0` | `0.4` | A blob is grown into the pixels joined to it which differ from the background by this fraction of the threshold, within `growReach` (40) px. For fish of which only the brightest parts pass the threshold. 0: off. |
| `likelihoodFromContrast` | `true` | `false` | The contrast of a blob counts for how much it is like the fish. |
| `likelihoodFromPeak` | `false` | `true` | The strongest part of a blob counts for how much it is like the fish (`peakSigma` 0.5, as a factor in logarithms). |
| `minPeak` | `0` | `1.5` | thresholds. Before a fish has a model, only a blob whose strongest part is at least this many times the threshold is taken for it. |
| `staticSpotsBlock` | `false` | `true` | A place where something was dropped as not the fish is not taken by any fish until the background has faded there. |
| `stealAfterStill` | `0` | `2` | s. What is followed and has not moved for this long gives way to a blob of the size of a fish which keeps moving and which no fish took. 0: off. |
| `fadeRestingFish` | `true` | `false` | A fish which rests for longer than `bgFadeTime` fades into the background. Off: it keeps its background for as long as it is found. |
| `bgKeepLost` | `0` | `60` | s. A fish which is not found keeps the background where it was last found for this long. |
| `bgKeepFollowsLight` | `false` | `true` | The places which keep their background get brighter and darker with the rest of the image. |
| `pathResumeNear` | `false` | `true` | Path tracking: a fish missed for up to 0.1 s is taken up again in the first frame it shows near its path. |
| `speedScale` | `400` | `2000` | px/s. See the table above. |
| `lostAfter` | `0.5` | `1.0` | s. See the table above. |
| `shapeSigma` | `0.35` | `0.7` | See the table above. |
| `mustMoveWithin`, `moveToAcquireAfter`, `relearnAfter`, `reflectionDistance`, `bootstrapMinElongation` | `5`, `0.5`, `5`, `3`, `2` | all `0` | The rules for what is not a larva (a ghost in the background, a mirror image, a round blob) are off for adults. |
| `pickedUpMustMove` | `true` | `false` | See the table above. |

## Fish model file

Each capture starts without knowing the fish: its mask is built from the first 25 frames in which it is found, its head end may be wrong for the first seconds, and the masks go on getting cleaner for some minutes. With `fishModelFilePath` set, the models of the fish (their outline and feature masks, their size and, for larvae, where the eyes are) are kept between captures:

- **At the end of every capture** in which a fish was learned, the models are written to the file. The file of the capture before is replaced.
- **At the start of a capture** the file is read, if it is there and was written for the same `fishType` and `numFish`. The fish and their head ends are then known from the first frame. Each fish goes on learning from this capture as usual.
- **A model that does not fit is dropped.** A model read from the file is tried for 1 s. If its fish is found with it in fewer than 90% of the frames, the model is dropped and that fish is learned as without a file. This happens with other fish in the tank, or with the same fish in another light: a model of the afternoon did not fit one of the two fish in a recording at night.
- With several fish the file has one model per fish. Each fish takes the candidate most like its own model, so the fish keep their numbers from capture to capture as far as their models tell them apart.
- **Use it where the light stays the same.** A model of another light can pass the trial second and still fit badly: a recording of the afternoon started from a model of the night lost 74 frames between 5 and 7 s. Delete the file when the light or the fish change.

Started from the model of another recording of the same afternoon, the head end of the two adult Danionella (then the point reported) was steadier from the first frame on (steps more than 3 px off the middle of their neighbours: 257 instead of 738 in six recordings).

The file is OpenCV's JSON storage: `format` (`bias-fishtrack-models`), `version`, `fishType`, the size of the masks and, per fish, the two masks (32 x 120 cells, head to the right) and the numbers learned with them. Delete the file to start from scratch.

## Several fish

With `numFish` larger than 1 each fish has its own model and its own track, and each is followed exactly as a single fish is. In addition:

- **A model of each fish.** Its outline (the share of the frames each cell of the mask was fish) and a grayscale mask of its internal features (their difference to the background), both with the head to the right, in cells scaled to the size of that fish. A frame adds to the model only if the fish is alone (no other fish within `learnClearance` of its semi-axes, not split) and its heading agrees with what this frame shows. The model is used once it was built from 25 frames.
- **Which candidate is which fish.** Each fish first chooses among the candidates as a single fish does. Where two fish choose the same candidate, the choice is made for both together: the pair of candidates (or none) with the smallest sum of costs, where a cost is how unlikely the candidate is for that fish (its path, its model, the distance from where it was). A fish only takes a candidate within `maxSpeed` x time + `reachSlack` of its last position. A fish lost for longer than `lostAfter` takes the most fish-like candidate anywhere.
- **Two fish touching each other.** A candidate at least `splitAreaFactor` times the area of one fish may be taken by two fish. Its pixels are then split between them (2-means, started at their last positions) and each part is fitted on its own.
- **Something that is not a fish.** A fish which has lain still for `stealAfterStill` seconds gives way to a blob of the size of a fish that keeps moving and that no fish took.
- **Which fish is which** is kept from frame to frame as long as the fish are told apart; after two fish touched or one was lost, they may change places.

A frame counts as found in the side panel, in `get-stats` and in the share of the last 10 s only if all fish were found. The track file has the first fish in the usual fields and all of them in `fish`, see [Track file](#track-file).

### Adult Danionella

What the `adult` preset does, and why:

- **The head.** These fish have a bright ring at the rear of the body with a faint tail behind it, a solid bright spot ahead of the ring and a faint head in front. Votes for either end of the axis: the model (its similarity with the head at either end), the way the fish swam over the last 0.1 s, the faint tail beyond the blob and the side the bright mass lies on. The way it swims is the surest cue (right in 98 to 99% of the frames in which the fish is seen to swim) and outweighs the others. A fish keeps its heading while it is followed; it turns to the other end once the votes for that persist for about 0.1 s while it swims, and for about 1 s while it does not. Over 2 s the cues which do not depend on the model are averaged; if they speak against the heading, the fish and its model are turned round (a model learned the wrong way round would otherwise keep voting for itself).
- **The position** `x`, `y` is the middle of the fish: the middle of its model, laid on the fish where its features (the ring and the spot) agree with the model. This point does not jump when the faint rear of the fish drops below the threshold, as the centre of the blob does, and it does not swing with the heading, as the head end does: in 19 recordings the head end was more than 3 px off the line between its neighbours in 1,499 frames, the middle in 459. With several fish, the head end (the front end of the model) and the centre of the blob of each fish are written to the track file as well (`head_x`, `head_y`, `center_x`, `center_y` in `fish`); for a single adult set `positionPoint` to `head` if the head end is wanted.
- **A blob that is only the ring.** In dim light the body of the fish can be darker than the background in parts of the tank while the ring stays brighter. The blob is then the ring alone, nearly round, and has no axis. Such a blob (`headMinElongation`) takes its heading from the way the fish swims, or keeps the heading it had, and the fish is placed by where the ring lies in its model. If it is at least as bright as `minPeak`, it does not count for the rule that drops what does not look like the fish (`minFollowFishLikelihood`), and a fish that has no model yet may take it where no blob of the size of a fish is free and the blob is not cut by the border of the ROI.
- **Finding a faint fish.** A blob is grown into the fainter pixels around it (`growThreshold`); the strongest part of a blob (the ring) counts for how much it is like a fish (`likelihoodFromPeak`, `minPeak`), its contrast as a whole does not.
- **Resting fish.** A fish keeps its background while it is found and for a minute after it was lost (`bgKeepLost`), and that background follows the light.

Settings used for 2 adult Danionella in a lit tank seen from above (camera 1920 x 1200, 150 frames per second with an external trigger): `fishType` `adult`, `numFish` 2, `fishVsBgMode` `fish_brighter_than_bg`, `algorithm` `full_res`, `relativeThreshold` 0.15, `backgroundThreshold` 10, `minArea` 30, `maxArea` 3000, `maxCandidates` 16, `mergeCells` 4, `shiftTolerance` 2, `fillHoles` 3, `bgFadeTime` 10, `maxSpeed` 2000, `reachSlack` 20, `minLitFraction` 0.5, the ROI between the four corners of the tank floor (`roiType` `corners`, `originPoints` (627, 128), (1576, 156), (1569, 1107), (606, 1100), `roiInset` 4) and the camera crop on.

- **Largest move per frame.** These fish moved at most 29 px from one frame to the next (99.99% of the moves up to 24 px). `maxSpeed` 2000 px/s and `reachSlack` 20 px allow 33 px per frame at 150 fps, more for a fish not found for a few frames. A looser limit (80 px per frame) let a fish jump to something else near the wall.
- **Light that drifts.** The light of this tank changed by 6 to 30 gray levels within 5 minutes, unevenly over the tank. With a fixed background (`bgFadeTime` 0) a background more than a few minutes old then shows bright "fish" where the light got brighter. Compute the background just before tracking and let it follow the scene (`bgFadeTime` 10); the fish themselves keep their background while they are followed.
- **The ROI.** The fish swim right along the walls: a ROI which ends 10 px inside the water's edge loses them there. The floor of this tank is not straight in the image (its top side falls by 28 px over its width, 1.7 degrees, and it is 950 px wide at the top and 963 px at the bottom), so no rectangle follows its walls: the rectangle used at first (left 617, top 144, 960 x 960 px) had the bright line where the top wall meets the bottom up to 12 px inside it on the right, and left out up to 16 px of floor on the left. While that line was steady it was part of the background. On a later day its brightness changed from frame to frame, and the tracker followed pieces of the line instead of the fish. The ROI between the four corners of the floor with an inset of 4 px keeps all four lines outside. Replayed on the 19 recordings of the day before, when the line was steady, the four-corner ROI missed both fish in 91 frames (the rectangle: 38 of 180,004), all of the difference in two recordings; in four recordings of the night the counts were the same. With the rectangle, live tracking on the day the line flickered found each fish in only 28 to 56% of the frames.

## Pulsed light

If the light is pulsed and the camera is not synchronised to it (for example a light strobed at 150 Hz and a camera running free at 163 fps), only some frames are lit. With `minLitFraction` > 0:

- The brightness of each frame inside the ROI is compared with that of the background. A frame darker than `minLitFraction` of it is unlit: it is not tracked, the preview keeps the last lit frame, and it does not count in the share of the last 10 s ("unlit, not counted" in the side panel, `frames_unlit` in `get-stats`).
- Of the frames waiting, the newest lit one is tracked.
- A lit frame lit for only part of the exposure is scaled to the brightness of the background before it is compared.
- In "Compute Background Image" mode only frames at least `minLitFraction` as bright as the brightest are kept, and they are scaled to its brightness before the median.

The better fix is to trigger the camera from the signal that pulses the light, so that every frame is lit.

## Camera crop

With `cropCamera` on, a ROI set and a background image loaded, the camera window crops the camera at the start of each capture:

- The crop is the bounding box of the ROI (for the Four corners ROI the box around its corners) plus a margin of `shiftTolerance` + 2 x `downsampleFactor` pixels on each side, inside the background image.
- The camera rounds the offsets down and the sizes up to its step sizes.
- If the camera ran at its highest frame rate, it is set to the higher maximum of the smaller image while cropped.
- Recorded videos are cropped as well.
- When the capture stops, the camera gets its old image size and frame rate back. BIAS then grabs one whole image, so that the previews show the whole camera image with the ROI on it, not the last cropped frame. The side panel then says "still image, not tracked".

The background image may show the whole sensor while the camera image is only a part of it (an offset in the Format7 settings). The plugin then uses the part of the background at the place of the camera image.

## Coordinates

Positions are in pixels of the background image: x to the right, y down, (0, 0) at the top left pixel. This is also true while the camera is cropped: the plugin adds the crop offset back. If the background image shows the whole sensor and the camera only a part of it, positions are in sensor pixels.

With an origin (the right number of `originPoints`), positions in the track file and in the side panel are measured from the origin, **x to the right, y up**:

- x = x_pixel - x_origin
- y = y_origin - y_pixel

The unit stays camera pixels. The ROI, the origin points and `get-arena-params` stay in pixels of the background image.

## Track file

The track is written if logging is on in BIAS, or if a track file is set (`trackFilePath`). Without `trackFilePath`, the file is next to the video file, with the video file name, the postfix `_fishtrack` and the extension `.json`. It is not written in "Compute Background Image" mode.

The file is one JSON object with one entry per tracked frame:

```json
{
  "track": [
    {"frame": 1203,"timestamp": 1764849000123,"capture_time": 40.100000,"found": true,"x": 512.250,"y": -310.750,"a": 21.300,"b": 6.100,"theta": 1.57080,"area": 410,"likelihood_fish": 0.8123,"likelihood_mask": 0.7011,"likelihood": 0.5695,"mask_frames": 500,"proc_ms": 3.412},
    ...
  ]
}
```

The closing brackets are written when the capture stops. If BIAS stops in any other way, the file is not valid JSON until you add `]}` at the end.

| Field | Unit | Meaning |
|---|---|---|
| `frame` | - | Frame count of the frame in BIAS. |
| `timestamp` | ms since 1970-01-01 (UTC) | When tracking of the frame finished (computer clock). |
| `capture_time` | s | Time stamp of the frame, from the start of the capture. |
| `found` | - | true if the fish was found in this frame. If false, `x`, `y`, `a`, `b`, `theta` and `area` are `null` (JSON's NA: `None` in Python, `NaN` in pandas and MATLAB), because 0 is a valid position with an origin. The entry is still written, so every tracked frame has one. |
| `x`, `y` | px | Position of the fish. For a larva the midpoint between its eyes; where the eyes are not seen, the place where they are within the fish, as learned while they were seen. For an adult the middle of the fish (`positionPoint`, see [Kind of fish](#kind-of-fish)). See [Coordinates](#coordinates) for the origin and the direction of y. |
| `a` | px | Semi-major axis of the ellipse fitted to the fish (2 standard deviations). |
| `b` | px | Semi-minor axis. |
| `theta` | rad, -pi to pi | Direction of the major axis, towards the head. |
| `area` | px | Area of the fish (whole pixels). |
| `likelihood_fish` | 0 to 1 | Contrast, area, elongation and distance moved. |
| `likelihood_mask` | 0 to 1 | Similarity to the fish mask; 0 while there is no mask. |
| `likelihood` | 0 to 1 | The product of the two; `likelihood_fish` alone while there is no mask. |
| `mask_frames` | frames | Frames the fish mask was built from so far. |
| `proc_ms` | ms | Time tracking of the frame took. |
| `lit` | - | false for an unlit frame (`minLitFraction`); it was not tracked. |
| `n_found` | - | Several fish only: how many fish were found in this frame. |
| `predicted` | - | true if the fish was not found in this frame but is carried along its path (`predictFor`): `x`, `y` are then where it would be at the speed it last had, and `a`, `b`, `theta` and `area` those of the frame it was last found in. `found` stays false. |
| `fish` | - | Several fish only: all fish, one object each with `found`, `x`, `y`, `a`, `b`, `theta`, `area` (as above, `null` if neither found nor predicted), `likelihood`, `center_x`, `center_y` (the centre of its blob; `x`, `y` is the point set by `positionPoint`), `body_x`, `body_y` (the middle of its model laid on it; the centre of its blob where there is no model yet), `head_x`, `head_y` (its head end: the front end of its model laid on it, along `theta`; the front end of the ellipse where there is no model yet) and `predicted`. The fields above are those of the first fish. |

**theta.** Without an origin, theta is measured in the image: 0 points to the right, and positive angles turn towards +y, which is down on the screen, so clockwise as you see it. With an origin, the sign of theta is turned: 0 points to the right and positive angles turn counterclockwise, as in the usual math convention with y up.

The plugin only tracks the newest frame when frames wait for it (see `skipped` in the side panel). Skipped frames have no entry in the track file.

## Background video

While the background follows the scene (`bgFadeTime` > 0) and `bgVideoInterval` > 0, the plugin writes the background image every `bgVideoInterval` seconds of capture time to a video file next to the background image: `<background name>_updates_<yyyyMMdd_HHmmss>.avi` (Motion JPEG, one image per second of video). The last image is the background at the end of the capture. Use it to check what faded into the background.

## Plugin preview

The **Plugin Preview** tab shows the video on the left and a side panel on the right. No text is drawn over the video.

### On the video

- Yellow outline: the ROI.
- Red ellipse: the fish (centre of the ellipse, axes a and b, angle theta). With several fish the first is red, the second orange, then magenta and cyan, each with a line from the tracked position towards its head.
- Green cross: the tracked position (`positionPoint`): between the eyes of a larva, the middle of an adult.
- White rings and magenta cross: the origin points and the origin.
- Magenta rectangle: the inside of the tank, if `tankWidth` and `tankHeight` are set.
- Blue pixels: the foreground of the last tracked frame, if "Show foreground pixels" is on.

The video is reduced so that its longer side is at most `previewMaxSize` pixels.

### Zoom

While the mouse is over the video, a zoom of the camera pixels around it is shown (from the full-resolution frame, not the reduced preview). It has a small green crosshair on the pixel under the mouse, and shows the pixel coordinates (pixels of the background image) and the magnification. The zoom sits on the line from the mouse to the centre of the video, with the mouse at least 30 screen pixels outside of it.

Turn the mouse wheel over the preview to zoom in or out: 1x, 2x, 4x, 8x, 16x (screen pixels per camera pixel); each step doubles or halves it. The zoom is 240 screen pixels wide. It is not shown if it would be larger than the video.

### Side panel

With several fish (`numFish` > 1) every fish has its own block of plots, one block below the other, under a title ("FISH 1", "FISH 2") in the colour the fish has in the video. Each block is as described here for one fish. If the panel is higher than the window, it scrolls.

At the top left, one below the other at the same size:

- **fish mask**: the learned mask, head to the right; the label shows the number of frames it was built from, or "not learned".
- **live fish**: the frame around the fish, turned like the mask (head to the right), contrast stretched so that a faint larva shows too. Green ticks at the borders point to the tracked position (where the green cross is). If the fish is not found now, it shows where it was found last ("last found").
- **speed, last 5 min**: the speed of the fish, smoothed as the mean over the last 10 frames with a known speed. Each column of pixels is a fixed span of time; the green line is the median of the frames in a column, the faint line up to the maximum. The y axis is in px/s, labelled at 0, half and the top; the top is the 99th percentile of the values shown, rounded up to 1, 2 or 5 times a power of 10 (at least 10). The x axis has a tick every 30 s of capture time, a longer one every minute.

At the top right:

- **direction, last 5 min**: a rose of the head directions of the frames with the fish, in 36 sectors of 10 degrees. The area of a sector goes with the number of frames in it. 0 degrees is to the right, as in the image (y down), whether or not an origin is set. The green line is the current direction.

Below them, the text in sections:

**FISH** (current frame unless noted)

| Row | Meaning |
|---|---|
| position | Position of the fish, in pixels, or "from origin" with y up. "not in this frame" if not found; "still image, not tracked" after a cropped capture. |
| orientation | theta in degrees. Without an origin as in the image (-180 to 180); with an origin 0 to 360, counterclockwise. |
| likelihood | Fish and mask likelihood. |
| area now | Area of the fish in this frame. |
| area median, area 95th percentile, area max | Over all frames with the fish since the start of the capture. |
| velocity now | Speed between this frame and the last tracked frame, if both have the fish, in px/s. |
| velocity median, 95th percentile, max | Over all such pairs of frames since the start of the capture. |
| learned again | How often the fish was forgotten and learned again (`relearnAfter`, `mustMoveWithin`); only shown if at least once. |

With several fish each of these rows has one column for each fish, under a row `fish` with their numbers. A fish which is not found shows "not found", or its predicted position with "predicted" (`predictFor`). These rows are added:

| Row | Meaning |
|---|---|
| found | Frames with this fish since the start, as a share of the lit frames received. |
| last 10 s, last 60 s | The same over the last 10 s and 60 s of capture time. Skipped frames count as not found. |
| predicted frames | Frames in which this fish was not found but carried along its path (`predictFor`); only shown if `predictFor` is on. |

**FRAMES**

| Row | Meaning |
|---|---|
| time since start | Capture time of the last frame (h:mm:ss). |
| received | Frames handed to the plugin since the start. |
| unlit, not counted | Frames not tracked as the light was off (`minLitFraction`); only shown if there were any. |
| with the fish (with all fish) | Frames with the fish (with several fish: with all of them) since the start, and their share of the lit frames received. |
| last 10 s, last 60 s | Frames with the fish of the frames received over the last 10 s and 60 s of capture time. Skipped frames count as not found. |
| skipped | Frames not tracked because a newer frame was waiting. |

**FRAME PROCESSING**

Median, 95th and 99th percentile and maximum of the time to track one frame, since the start of the capture. The first frame is left out (it includes one-off work).

**SETUP**

Only while the camera is cropped: the crop size and its place in the background image.

In "Compute Background Image" mode the panel shows the number of frames collected. Without a background image it says "No background image".

## HTTP commands

Send commands with `plugin-cmd` (see [ext_control_http_cmds.md](ext_control_http_cmds.md)). The plugin name is `FishTrack`.

```http
http://localhost:5010/?plugin-cmd={"plugin":"FishTrack","cmd":"get-stats"}
```

| Command | Value returned |
|---|---|
| `pop-front-track` | The oldest tracked frame in the queue, as one track entry (see [Track file](#track-file)), and removes it. |
| `pop-back-track` | The newest tracked frame, and removes it. |
| `get-last-clear-track` | The newest tracked frame, and empties the queue. |
| `get-arena-params` | The ROI as a track entry: circle: `x`, `y` the centre, `a` = `b` the radius; rectangle: `x`, `y` the centre, `a` and `b` half the width and height. In pixels of the background image (never from the origin). `found` is false without a ROI. |
| `get-stats` | `{"frames_received", "frames_processed", "frames_skipped", "frames_found", "fish_frames_found", "frames_unlit", "last_10s_received", "last_10s_found", "last_10s_share", "mean_ms", "max_ms", "algorithm", "opencl_fallback"}` since the start of the capture; `last_10s_*` are the lit frames received and the frames with the fish (all fish) in the last 10 s of capture time, as in the side panel. `"fish_frames_found"` is a list with the frames in which each fish was found. |

The queue holds up to `maxTrackQueueLength` frames. With an empty queue the track commands fail with "Track queue empty". The track commands have the names and meaning of the FlyTrack plugin's commands.

## Tips for tuning

- **Background quality matters most.** Capture the background while the fish swims around, so the median does not show it. Do not move the camera, the tank or the light afterwards. If the fish stays in one place for most of the background capture, it becomes part of the background, and a "ghost" shows there later.
- **Waves.** If waves or vibration make the edges of the background light up as foreground, raise "Wave tolerance" (`shiftTolerance`). Larger values cost time and can eat into a small fish.
- **Speed.** If the side panel shows skipped frames or a high frame processing time, raise "Reduce image by" (`downsampleFactor`). Keep the fish at least a few cells of the reduced image large: with factor 8, a larva of 700 pixels is about 11 cells. Lower the factor if a small fish is missed. Turn on the camera crop.
- **Larva falls apart.** If eyes, body and tail are found as separate blobs, raise "Merge pieces within" (`mergeCells`).
- **Thresholds.** If the fish is found in pieces or not at all, lower the thresholds; if noise shows as foreground ("Show foreground pixels"), raise them.
- **Areas.** Set "Minimum area" below the smallest the fish gets, and "Smallest fish to learn" below the fish but above specks. Set "Maximum area" above the fish.
- **Fade time.** `bgFadeTime` lets the background follow slow changes. A fish that rests for much longer than the fade time can fade into the background.
- **Check the result.** Look at the fish mask: it should look like a fish, head to the right. If it does not, the wrong thing was learned; stop and start the capture again (each capture starts from scratch).

## Known limits

- Several fish (`numFish` > 1) are told apart by where they were and by their models; which fish is which can still change after they touched, and then their models are learned further under the new order. Two fish close together were seen in two recordings at night only: 18 encounters, down to 12 px apart, with 21 frames in which one of the fish was not found; one of them was checked by eye.
- The `adult` preset was measured on one pair of adult Danionella in one tank. In dim light, where the blob is often the ring alone, the heading is still against the swimming direction in 2 to 4% of the frames in which the fish swims, and the head end (`head_x`, `head_y`) is less steady than in a lit tank.
- A fish in the glare of the water's edge at a wall is not seen as a fish: in one test a fish stayed there for 2 minutes, and what was found on the bright line (in about half of the frames) was glare, not the fish.
- The `larva` preset gives the same results as the one-fish tracker of earlier versions on its self-test and on replayed recordings, but this version has not yet run on the larva rig.
- Of the keys of [Kind of fish](#kind-of-fish) only the speed scale and the position reported have fields in the settings dialog; the others are set by choosing the kind there, or in the configuration file.
- Mono 8 bit frames only. The frame size must match the background image (or the part of it the camera shows); otherwise frames are not tracked and a message is printed once per capture.
- Without a background image nothing is tracked.
- Auto-fit is made for a lit square tank seen from above and may be wrong for other setups.
- Without a [fish model file](#fish-model-file) each capture starts without a mask; the first frames (until the mask is built from 25 frames) use the largest fish-like blob.
- A fish that does not move for a long time can be dropped or fade into the background.
- The background preview in the dialog shows the background image as loaded, not as it fades during a capture.
- Speeds, areas and the direction rose are in pixels and image directions; there is no conversion to mm.
