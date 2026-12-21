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
4. Set the ROI (region of interest). Only the inside of the ROI is searched.
   - Choose **ROI** "Circle" or "Rectangle".
   - Press **Auto-fit** to guess the ROI from the background image (the lit tank inside its walls). Check the result.
   - Or drag on the background preview on the right of the dialog: drag an edge, a corner or the inside of the ROI to change it; drag outside of it to draw a new one. A circle stays a circle, any other ROI becomes a rectangle.
   - Or type the values into the **Circle** or **Rectangle** fields.
5. Camera crop. With "While tracking, the camera sends only the ROI" checked (default), the camera is cropped to the ROI at the start of each capture. The orange rectangle on the background preview shows what the camera will send. See [Camera crop](#camera-crop).
6. Origin (optional). Press **Set origin points** and click on the background preview.
   - Rectangle ROI: click 4 points (for example the corners of the tank). The origin is their mean.
   - Circle ROI: click 3 points on the circumference. The origin is the centre of the circle through them.
   - A left click adds a point. A right click removes the nearest point.
   - While the button is pressed, a 1:1 zoom of the pixels around the mouse (one camera pixel per screen pixel) is shown next to the mouse, with a crosshair and the pixel coordinates.
   - With an origin, positions in the track file and in the side panel are measured from the origin, x to the right, y up, in camera pixels. Without the right number of points, positions are plain camera pixels.
7. Press **Apply** or **Done**. Changes in the dialog (including the ROI and the origin points) are only used after Apply or Done. Cancel closes the dialog without applying.
8. Start a capture. Watch the **Plugin Preview** tab.

The settings are saved with the BIAS configuration file (the `plugin` section, see [bias_json_config.md](bias_json_config.md)).

## Settings dialog

The left side has the settings, the right side the background preview. On the background preview: the ROI is yellow, the camera crop orange, the origin points white rings and the origin a magenta cross.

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
| Wave tolerance (pixels) | `shiftTolerance` | A pixel only counts if it is darker (or brighter) than all background pixels within this distance. Waves that move the image of the background by up to this much are ignored. 0: off. |
| ROI, Auto-fit | `roiType` | None, Circle or Rectangle. Auto-fit guesses it from the background image. |
| Circle: Center X, Center Y, Radius | `roiCenterX`, `roiCenterY`, `roiRadius` | Circle ROI. |
| Rectangle: Left, Top, Width, Height | `roiLeft`, `roiTop`, `roiWidth`, `roiHeight` | Rectangle ROI. |
| While tracking, the camera sends only the ROI | `cropCamera` | Crop the camera to the ROI during a capture. |
| Origin: Set origin points | `originPoints` | Points that define the origin, see the workflow. The label next to the button shows how many points are set and where the origin is. |
| Background fade time (s) | `bgFadeTime` | The background follows the scene: what does not move fades into it within about this time. 0: the background is not changed. |
| Candidates per frame | `maxCandidates` | Largest blobs scored per frame. |
| Speed scale (pixels per second) | `speedScale` | Speed at which the distance part of the fish likelihood is 0.6 (0.14 at twice this speed). |
| Mask averaged over (frames) | `maskAdaptFrames` | Frames the fish mask and the running averages are averaged over. |
| Mask update likelihood | `maskUpdateLikelihood` | Likelihood a frame needs to update the fish mask. |
| Path tracking ... | `pathTracking` | The fish is the end of the most likely path over all frames, not the most likely blob in this frame. |
| Before the mask is built: head at the thicker end of the fish | `headFromShape` | While there is no mask yet, the head is the thicker end. |
| Show foreground pixels in the plugin preview | `showForeground` | Mark the foreground pixels (blue) in the plugin preview. |
| Track file, ... | `trackFilePath` | File for the track. Empty: next to the video file, if logging is on. |
| Tracking | - | Mean and maximum time per frame, frames skipped; "no OpenCL device: subsample used" if the GPU was asked for and not found. Updated every 0.5 s. |

The "Smallest fish to learn" and "Maximum area" fields take whole numbers; the dialog rounds a value from the configuration file down to a whole number when you press Apply.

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
| `shiftTolerance` | `8` | px | Wave tolerance. Minimum 0. |
| `roiType` | `"none"` | - | `none`, `circle` or `rectangle`. |
| `roiCenterX`, `roiCenterY`, `roiRadius` | `0` | px | Circle ROI. A circle with radius 0 becomes the largest circle that fits into the background image. |
| `roiLeft`, `roiTop`, `roiWidth`, `roiHeight` | `0` | px | Rectangle ROI. A rectangle with width or height 0 becomes the whole background image. |
| `cropCamera` | `true` | - | Crop the camera to the ROI during a capture. |
| `originPoints` | `[]` | px | List of `[x, y]` points clicked on the background image. 4 for a rectangle ROI, 3 for a circle ROI. |
| `bgFadeTime` | `60` | s | Background fade time. 0: fixed background. |
| `maxCandidates` | `5` | - | Candidates per frame. Minimum 1. |
| `speedScale` | `400` | px/s | Speed scale of the distance likelihood. |
| `maskAdaptFrames` | `500` | frames | Averaging length of the fish mask. Minimum 1. |
| `maskUpdateLikelihood` | `0.3` | 0 to 1 | Likelihood needed to update the mask. |
| `pathTracking` | `true` | - | Path tracking. |
| `headFromShape` | `true` | - | Head at the thicker end while there is no mask. |
| `showForeground` | `false` | - | Mark foreground pixels in the preview. |
| `trackFilePath` | `""` | - | Track file. |

### Only in the configuration file

These keys have no field in the dialog. Set them in the BIAS configuration file or with the `set-configuration` HTTP command.

| Key | Default | Unit | Meaning |
|---|---|---|---|
| `bgVideoInterval` | `30` | s | While the background follows the scene (`bgFadeTime` > 0), it is added to a video every this many seconds. 0: no video. See [Background video](#background-video). |
| `fillHoles` | `6` | px | Gaps up to about twice this size in the outline of a candidate are closed and its holes filled. 0: off. Minimum 0. |
| `bootstrapMaxArea` | `15000` | px | While the fish is learned, only a blob up to this size can be the fish. 0: no limit. |
| `bootstrapMinElongation` | `2.0` | length / width | While the fish is learned, only a blob at least this elongated can be the fish. |
| `relearnAfter` | `5` | s | If over about this time the fish found mostly did not have the size and shape above (fewer than a quarter of the frames), the mask is forgotten and learned again. 0: never. |
| `mustMoveWithin` | `5` | s | If what was learned has not moved a tenth of its length within this time, it is forgotten (most often a ghost in the background). 0: never. |
| `stillAnywhere` | `false` | - | true: whatever is followed is forgotten once it stays still for `mustMoveWithin` (without showing eyes), not only right after it was learned. |
| `maxSpeed` | `2000` | px/s | The fish cannot be farther from its last position than `maxSpeed` x time + `reachSlack`. 0: no limit. |
| `reachSlack` | `80` | px | See `maxSpeed`. |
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

### Fixed parameters

These tracker parameters can not be set in the configuration file; they always have these values. They are listed so that the behaviour is fully described (see also [fishtrack_methods.md](fishtrack_methods.md)).

| Parameter | Value | Unit | Meaning |
|---|---|---|---|
| `edgeThreshold` | `0` (off) | - | Factor on the gradient of the background added to the threshold, so that edges of the background need a larger difference. |
| `rankByDistance` | `false` | - | Rank the blobs by their distance to the last position instead of by their size. |
| `globalCandidates` | `1` | blobs | With `rankByDistance`: blobs most like the fish in size anywhere in the image, added to find a lost fish again. |
| `distanceFloor` | `0` | 0 to 1 | Lowest value of the distance likelihood, so that a far candidate much more like the fish can still win. |
| `confirmLikelihood` | `0` | 0 to 1 | A fish found with a lower likelihood is not used as the place to look for the next one. |
| `lostAfter` | `0.5` | s | Without path tracking: after this time without the fish, the distance no longer counts ... |
| `acquireLikelihood` | `0` (off) | 0 to 1 | ... and the fish needs at least this likelihood to be taken again. |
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

## Camera crop

With `cropCamera` on, a ROI set and a background image loaded, the camera window crops the camera at the start of each capture:

- The crop is the bounding box of the ROI plus a margin of `shiftTolerance` + 2 x `downsampleFactor` pixels on each side, inside the background image.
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
| `x`, `y` | px | Position of the fish: the midpoint between its eyes. Where the eyes are not seen, the place where they are within the fish, as learned while they were seen. See [Coordinates](#coordinates) for the origin and the direction of y. |
| `a` | px | Semi-major axis of the ellipse fitted to the fish (2 standard deviations). |
| `b` | px | Semi-minor axis. |
| `theta` | rad, -pi to pi | Direction of the major axis, towards the head. |
| `area` | px | Area of the fish (whole pixels). |
| `likelihood_fish` | 0 to 1 | Contrast, area, elongation and distance moved. |
| `likelihood_mask` | 0 to 1 | Similarity to the fish mask; 0 while there is no mask. |
| `likelihood` | 0 to 1 | The product of the two; `likelihood_fish` alone while there is no mask. |
| `mask_frames` | frames | Frames the fish mask was built from so far. |
| `proc_ms` | ms | Time tracking of the frame took. |

**theta.** Without an origin, theta is measured in the image: 0 points to the right, and positive angles turn towards +y, which is down on the screen, so clockwise as you see it. With an origin, the sign of theta is turned: 0 points to the right and positive angles turn counterclockwise, as in the usual math convention with y up.

The plugin only tracks the newest frame when frames wait for it (see `skipped` in the side panel). Skipped frames have no entry in the track file.

## Background video

While the background follows the scene (`bgFadeTime` > 0) and `bgVideoInterval` > 0, the plugin writes the background image every `bgVideoInterval` seconds of capture time to a video file next to the background image: `<background name>_updates_<yyyyMMdd_HHmmss>.avi` (Motion JPEG, one image per second of video). The last image is the background at the end of the capture. Use it to check what faded into the background.

## Plugin preview

The **Plugin Preview** tab shows the video on the left and a side panel on the right. No text is drawn over the video.

### On the video

- Yellow outline: the ROI.
- Red ellipse: the fish (centre of the ellipse, axes a and b, angle theta).
- Green cross: the tracked position, between the eyes.
- White rings and magenta cross: the origin points and the origin.
- Magenta rectangle: the inside of the tank, if `tankWidth` and `tankHeight` are set.
- Blue pixels: the foreground of the last tracked frame, if "Show foreground pixels" is on.

The video is reduced so that its longer side is at most `previewMaxSize` pixels.

### Zoom

While the mouse is over the video, a zoom of the camera pixels around it is shown (from the full-resolution frame, not the reduced preview). It has a small green crosshair on the pixel under the mouse, and shows the pixel coordinates (pixels of the background image) and the magnification. The zoom sits on the line from the mouse to the centre of the video, with the mouse at least 30 screen pixels outside of it.

Turn the mouse wheel over the preview to zoom in or out: 1x, 2x, 4x, 8x, 16x (screen pixels per camera pixel); each step doubles or halves it. The zoom is 240 screen pixels wide. It is not shown if it would be larger than the video.

### Side panel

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

**FRAMES**

| Row | Meaning |
|---|---|
| time since start | Capture time of the last frame (h:mm:ss). |
| received | Frames handed to the plugin since the start. |
| with the fish | Frames with the fish since the start, and their share of the frames received. |
| last 10 s, last 60 s | Frames with the fish of the frames received over the last 10 s and 60 s of capture time. Skipped frames count as not found. |
| skipped | Frames not tracked because a newer frame was waiting. |

**FRAME PROCESSING**

Median, 95th and 99th percentile and maximum of the time to track one frame, since the start of the capture. The first frame is left out (it includes one-off work).

**SETUP**

Only while the camera is cropped: the crop size and its place in the background image.

In "Compute Background Image" mode the panel shows the number of frames collected. Without a background image it says "No background image".

## Simulated fish

To test tracking, the closed loop or the track file without a fish, the panel next to the plugin preview has three radio buttons: **Real fish** (the default at every start), **Mouse follow** and **Simulate**. A simulated fish, made from recorded fish, is put into the frames the tracker gets, so everything after the tracker sees it like a real one.

- **Mouse follow:** hold the left mouse button over the video of the plugin preview, and the fish swims towards the mouse (at most 100 mm/s) and rests when it is there or when the button is released.
- **Simulate:** the fish swims by itself, in bouts like the recorded ones (rate, distance, turns, rests), and turns away from the walls of the tank.
- **Needs** a sprite library (`fish_sprites.bin`, made by `tools/fish_sprites` from recordings; see its README): next to the program, or its file in the settings dialog ("Fish sprites"), or `simLibraryPath` in the JSON. The tank rectangle (`tankLeft` ...) gives the walls, and `simMmPerPixel` (default 0.1356) the size of a pixel. Without a capture the fish is put on the background image and the preview runs by itself (`simFps`, default 60); while the camera captures it is put into the camera frames.
- **In the track file:** entries with a simulated fish have `"simulated": true` and the true position, `sim_x`, `sim_y`, `sim_theta`. The panel shows the distance between tracked and true position.
- **Commands:** `set-sim-mode` with `"mode": "real"`, `"mouse"` or `"simulate"`; `set-sim-mouse` with `x`, `y` (pixels of the background image) and `down`, in place of the mouse; `get-sim-state`.
- A fish that appears in another place (when a mode is switched it starts in the middle of the tank) is a jump for the tracker, and a lost fish is only picked up again when it moves.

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
| `set-sim-mode`, `set-sim-mouse`, `get-sim-state` | The simulated fish, see [Simulated fish](#simulated-fish). Value: `{"mode", "sprites", "status", "x", "y", "theta", "speed_mm_s"}`. |
| `get-stats` | `{"frames_received", "frames_processed", "frames_skipped", "frames_found", "mean_ms", "max_ms", "algorithm", "opencl_fallback"}` since the start of the capture. |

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

- One fish only.
- Mono 8 bit frames only. The frame size must match the background image (or the part of it the camera shows); otherwise frames are not tracked and a message is printed once per capture.
- Without a background image nothing is tracked.
- Auto-fit is made for a lit square tank seen from above and may be wrong for other setups.
- Each capture starts without a mask; the first frames (until the mask is built from 25 frames) use the largest fish-like blob.
- A fish that does not move for a long time can be dropped or fade into the background.
- The background preview in the dialog shows the background image as loaded, not as it fades during a capture.
- Speeds, areas and the direction rose are in pixels and image directions; there is no conversion to mm.
