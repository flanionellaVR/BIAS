# Fish Track Plugin: Developer Guide

This guide is for people who change the Fish Track plugin. For how to use it, see [doc/fishtrack_plugin.md](../fishtrack_plugin.md). The tracking method is described in [doc/fishtrack_methods.md](../fishtrack_methods.md).

## Files

| File | Contents |
|---|---|
| `src/plugin/fishtrack/fish_tracker.hpp/.cpp` | The algorithm: `FishTracker`, `FishTrackParams`, `FishEllipse`, `medianOfImages`, `autoFitRoi`. Depends on OpenCV only, no Qt. |
| `src/plugin/fishtrack/fishtrack_config.hpp/.cpp` | `FishTrackConfig`: the plugin settings, JSON keys (`toMap`, `fromMap`), origin from the origin points. |
| `src/plugin/fishtrack/fishtrack_plugin.hpp/.cpp` | `FishTrackPlugin` (a `BiasPlugin`): frame handling, settings dialog, plugin preview and side panel, track file, HTTP commands, background video (`BgVideoWriter`). |
| `src/plugin/fishtrack/fish_simulator.hpp/.cpp` | `FishSimulator`: the simulated fish (sprite library, movement, painting; see [The simulated fish](#the-simulated-fish)). OpenCV only, no Qt. |
| `src/plugin/fishtrack/test_fish_tracker.cpp` | Test and timing of `FishTracker` without BIAS and without a camera. |
| `src/plugin/fishtrack/test_fish_simulator.cpp` | The simulated fish against `FishTracker`. |
| `tools/fish_sprites/` | Offline tool that makes the sprite library from recordings. |
| `src/plugin/fishtrack/CMakeLists.txt` | Library `fishtrack_plugin`; executable `test_fish_tracker` if `with_tests` is on. |
| `src/plugin/base/bias_plugin.hpp/.cpp` | New virtual hooks for plugins (see [Hooks](#hooks-in-biasplugin-and-camerawindow)). |
| `src/gui/camera_window.hpp/.cpp` | Camera crop for plugins, plugin preview zoom, registration of the plugin. |
| `src/utility/image_label.hpp/.cpp` | Hover position and mouse wheel signals for the preview zoom. |

The plugin is registered in `CameraWindow` (`pluginMap_[FishTrackPlugin::PLUGIN_NAME] = new FishTrackPlugin(this)`). Its name is `FishTrack`, its display name `Fish Track`.

## Threads and locks

| Thread | What runs there |
|---|---|
| Plugin thread (`PluginHandler::run`) | `processFrames()`: takes all frames waiting in the plugin queue, tracks the newest (`trackFrame`) or keeps it for the background (`collectBackgroundFrame`). Writes the track file and the track queue. |
| GUI thread | Settings dialog and its slots, `getCurrentImage()` (via `PluginHandler::getImage`), `getPreviewZoom()`, `reset()`, `stop()`, `finishComputeBgMode()`, `applyConfig()`, `setCameraImageArea()`, `setCameraCrop()`, `showStillImage()`. |
| HTTP server | `runCmdFromMap()`. It is reached through `CameraWindow::runPluginCmd`. |
| `BgVideoWriter` thread | Compresses and writes background images to the AVI file. It has its own mutex and queue. |
| OpenCV worker threads | `cv::parallel_for_` in `FishTracker` (foreground comparison, median). |

Locks:

- **The plugin lock** (`acquireLock`, `releaseLock`, `tryLock` from `Lockable`) guards everything in `FishTrackPlugin` from `config_` down to the preview members (`config_`, `tracker_`, `bgImage_`, `result_`, `stats_`, the histograms, `motion_`, `recent_`, `cameraCrop_`, `currentImage_`, `previewFrame_` and so on). `processFrames` holds it for the whole frame. `trackFrame`, `collectBackgroundFrame`, `cropRectFor`, `setTrackerBackground`, `setDefaultRoi`, `addSidePanel`, `drawSpeedPlot` and `drawDirectionRose` expect the caller to hold it.
- `getCurrentImage()` and `updateStatsLabel()` only try the lock for 1 ms (`PREVIEW_LOCK_TRY_MS`). If tracking holds it, they return the last preview (or skip the update). So the GUI never waits for a frame.
- **The track queue lock** (`trackDequePtr_`, a `LockableDeque<FishTrackResult>`) guards the queue for the HTTP track commands. `trackFrame` takes it while it holds the plugin lock. `runCmdFromMap` takes only the queue lock for the track commands, so they do not wait for tracking.
- Members marked "GUI thread only" (`lastFramePreviewed_`, `lastImagePreviewed_`) and the dialog members are not locked.

## Classes and main functions

### FishTracker (fish_tracker.hpp)

- `setBackground(bgImage, params)`: copies the background and the parameters and prepares the comparison images (lower and upper bounds per pixel, the ROI, the reduced images). Call it again after any parameter change. The fish mask is kept.
- `track(frame, timeStamp)`: finds the fish in one frame of the size of the background. Returns a `FishEllipse`. `timeStamp` is in seconds.
- `reset()`: forgets the fish (mask, running averages, last position). Called at the start of each capture.
- `getMask()`, `getMaskScale()`: foreground of the last frame, reduced by the mask scale.
- `getBackground()`: the background as it is now (it fades, see `bgFadeTime`).
- `getFishMask()`, `getFishMaskFrames()`: the fish mask (`MASK_HEIGHT` x `MASK_WIDTH` = 32 x 120 cells, CV_32F, head to the right).
- `cropLikeFishMask(frame, fish, outSize)`, `cropLikeFishMaskTransform(fish, outSize)`: the part of the frame around the fish turned like the mask, and the affine transform from a crop pixel to the frame. Used for the live fish in the side panel.
- `getRelearnCount()`, `usedOpenCLFallback()`, `getLastCandidates()` (for tests).
- Free functions: `medianOfImages(images)` (background in compute mode), `autoFitRoi(background)` (Auto-fit button).

`FishEllipse`: `x`, `y` is the tracked position (between the eyes); `centerX`, `centerY` the centre of the ellipse; `a`, `b`, `theta`, `area`, the likelihoods and `maskFrames`.

### FishTrackConfig (fishtrack_config.hpp)

Plugin settings plus a `FishTrackParams track` member. `toMap()` and `fromMap()` convert to and from the JSON configuration. `origin(originPos)` computes the origin from `originPoints` (mean of 4 points for a rectangle ROI, circumcentre of 3 points for a circle ROI); it returns false without the right number of points or for 3 points on one line.

### FishTrackPlugin (fishtrack_plugin.hpp)

| Function | Thread | What it does |
|---|---|---|
| `reset()` | GUI | Start of a capture: clears the statistics, the track queue and `tracker_`; calls `applyConfig` (reads the background if it was not there yet); opens the track file; starts the background video writer. |
| `stop()` | GUI | End of a capture: closes the track file, writes the last background to the video, prints the statistics, computes the background in compute mode, and sets `cameraCrop_` back to the whole camera image. |
| `processFrames(frameList)` | plugin | Counts the frames, keeps only the newest, calls `trackFrame` or `collectBackgroundFrame`. |
| `trackFrame(frame)` | plugin | Calls `tracker_.track`, moves the result to whole-image coordinates, fills `result_`, the statistics and plots, the track queue and the track file. |
| `collectBackgroundFrame(frame)` | plugin | Keeps every `bgSkip_`-th frame; above `MAX_BG_FRAMES` (31) it drops every second one and doubles `bgSkip_`. |
| `finishComputeBgMode()` | GUI | Median of the kept frames, saves it (asks for a file if none is set), sets it as the background. |
| `applyConfig(config, reloadBackground)` | GUI | Reads the background image if its path changed (or always with `reloadBackground`), sets `config_`, `setDefaultRoi()`, `setTrackerBackground()`, updates the dialog. |
| `setTrackerBackground()` | caller's | Gives the tracker the background (or its `cameraCrop_` part) and the parameters with the ROI shifted by the crop offset (`shiftRoi`). |
| `getCurrentImage()` | GUI | Builds the plugin preview: reduced frame, overlays; updates the side panel widget (`FishPanel`). Stores `previewFrame_` and friends for `getPreviewZoom`. |
| `getPreviewPanel()`, `makePanelData()`, `FishPanel` | GUI | The side panel: Qt widgets beside the image (generic hook `BiasPlugin::getPreviewPanel`), so it is not rotated or flipped with the video. `makePanelData` copies what it shows under the plugin lock. |
| `runCmdFromMap(cmdMap, ...)` | HTTP | `pop-front-track`, `pop-back-track`, `get-last-clear-track`, `get-arena-params`, `get-stats`. |
| `getConfigAsMap()`, `setConfigFromMap()`, `setConfigFromJson()` | GUI/HTTP | Configuration in and out. `setConfigFromMap` rejects the whole map if a key is invalid. |
| `getLogFileFullPath()` | GUI | `trackFilePath` if set, else the BIAS default (video file name + `_fishtrack` + `.json`). |
| `setupUi()`, `updateUiFromConfig()`, `getUiValues()`, `setUiEnabled()` | GUI | The settings dialog. `getUiValues` writes only the values that have a widget; the others stay as they are in the config passed in. |
| `updateBgPreview()`, `scaleBgPreview()`, `eventFilter()`, `handlePreviewMouse()`, `handleOriginMouse()` | GUI | Background preview in the dialog: ROI editing, origin points, 1:1 zoom. |

## Data flow per frame

1. The image grabber puts the frame into the plugin queue. `PluginHandler::run` takes all frames waiting and calls `processFrames`.
2. `processFrames` takes the plugin lock. It counts all frames as received and all but the newest as skipped. It sets `currentImage_` (the frame, not copied), `currentImageOffset_ = cameraCrop_.tl()`, `timeStamp_` and `frameCount_`.
3. In track mode, `trackFrame`:
   - checks that the tracker is ready and the frame is CV_8UC1 of the tracker's size (else it prints one warning per capture and logs a not-found entry);
   - `tracker_.track(frame, timeStamp)` works in the coordinates of the cropped frame;
   - adds `cameraCrop_.x`, `cameraCrop_.y` to `x`, `y`, `centerX`, `centerY` (also when not found);
   - pushes the background to `BgVideoWriter` every `bgVideoInterval` s;
   - sets `haveOrigin`, `originX`, `originY` from `config_.origin()`;
   - updates `stats_`, the histograms (`msHistogram_` in 0.01 ms bins, `areaHistogram_` in 1 px bins, `speedHistogram_` in 1 px/s bins), `motion_` (last 300 s) and `recent_` (last 60 s);
   - pushes the result to the track queue (dropping the oldest above `maxTrackQueueLength`) and writes it to the track file with `fishTrackResultToJson`.
4. The GUI timer of the camera window calls `getCurrentImage()`. If the plugin lock is free and the frame is new, the frame is reduced by a whole factor (`INTER_NEAREST`) to at most `previewMaxSize`, the overlays are drawn, and the side panel is added.
5. The camera window scales the preview to the label and draws the zoom on top (`drawPluginZoom`, which calls `getPreviewZoom`).

## How the configuration maps to FishTrackParams

`FishTrackConfig` holds the plugin settings and `track`, a `FishTrackParams`. The JSON keys have the same names as the members. `toMap()` writes all keys; `fromMap()` reads the keys present with `readBool`, `readInt` (with a minimum), `readDouble` and `readString`. Enums are written as strings: `algorithm` (`subsample`, `resize_area`, `full_res`, `opencl`), `fishVsBgMode` (`fish_darker_than_bg`, `fish_brighter_than_bg`, `fish_any_difference_bg`), `roiType` (`none`, `circle`, `rectangle`; read case-insensitive). `originPoints` is a list of `[x, y]`.

Plugin-only keys (not in `FishTrackParams`): `computeBgMode`, `bgImageFilePath`, `nFramesSkipBgEst`, `bgVideoInterval`, `maxTrackQueueLength`, `trackFilePath`, `showForeground`, `previewMaxSize`, `cropCamera`, `originPoints`.

Some `FishTrackParams` members are **not** in the JSON configuration and always keep their defaults: `edgeThreshold`, `rankByDistance`, `confirmLikelihood`, `distanceFloor`, `lostAfter`, `acquireLikelihood`, `learnFromContinuity`, `globalCandidates`.

The plugin hands the parameters to the tracker in `setTrackerBackground()`. With a camera crop it shifts the ROI and the tank rectangle by the crop offset (`shiftRoi`). `FishTracker::setBackground` clamps `downsampleFactor`, `maxCandidates` and `maskAdaptFrames` to at least 1.

## Coordinates

There are four coordinate systems:

| System | Origin and unit | Used for |
|---|---|---|
| Background (whole image) | Top left of the background image, pixels, y down | `config_` (ROI, tank, origin points), `result_`, the track file without origin, `cameraCrop_`, `getPreviewZoom`'s `cameraPos`. |
| Frame | Top left of the frame the camera sends now | `FishTracker`: `tracker_` gets `bgImage_(cameraCrop_)` and the shifted ROI. Frame = background - `cameraCrop_.tl()`. |
| Camera image (sensor offset) | Top left of the uncropped camera image | `getCameraCropRequest()` and `setCameraCrop()`. Camera = background - `cameraImageOrigin()`. |
| Preview | Top left of the image from `getCurrentImage` | Preview pixel = (frame pixel) x `previewScale_`, where `previewScale_` = 1 / step. The camera window's label is scaled again by its `scaleFactor`. |

- `cameraImageOrigin()`: if the background has the size of the sensor and the camera image does not, the camera image starts at `cameraImageArea_.tl()` in the background; else at (0, 0).
- `wholeCameraImage()`: the part of the background the uncropped camera shows; empty if that is all of it.
- `currentImageOffset_`: where `currentImage_` starts in the background (`cameraCrop_.tl()` for a tracked frame, `cameraImageOrigin()` for a still image). Overlays subtract it before scaling.
- Origin: `fishTrackResultToJson` writes `x - originX`, `originY - y` and `-theta` when `haveOrigin` is true. The side panel does the same. `get-arena-params` never uses the origin.
- In the settings dialog, `previewToImage()` maps label pixels to background pixels: the pixmap is centred in the label, and `previewScale()` = shown width / background width. The dialog's preview is reduced by `bgPreviewStep_` (to at most 1024 pixels) before it is scaled to the label.

## Hooks in BiasPlugin and CameraWindow

New virtual functions in `BiasPlugin` (defaults do nothing or return empty / false):

| Hook | Called by | When | Meaning |
|---|---|---|---|
| `setCameraImageArea(QRect area, QSize sensorSize)` | `CameraWindow::applyPluginCameraCrop` | Start of a capture, before `getCameraCropRequest` | Where the camera image is on the sensor (Format7 offset and size) and the sensor size. |
| `QRect getCameraCropRequest()` | `applyPluginCameraCrop` | Start of a capture | The part of the camera image the plugin needs, in pixels of the camera image as it is now. Empty: no crop. Fish Track returns `cropRectFor(config_)` (ROI bounding box plus `shiftTolerance` + 2 x `downsampleFactor`) minus `cameraImageOrigin()`. |
| `setCameraCrop(QRect crop)` | `applyPluginCameraCrop` | Start of a capture, before `reset()` | The crop in effect, in the same coordinates. Empty: frames are the whole image. Fish Track sets `cameraCrop_` and calls `setTrackerBackground()`. |
| `showStillImage(const cv::Mat& image)` | `CameraWindow::restorePluginCameraCrop` | After a cropped capture stopped | One whole camera image, so the preview does not keep showing the crop. Fish Track shows it as "still image, not tracked". |
| `getPreviewZoom(QPointF imagePos, int size, cv::Mat& pixels, QPoint& cameraPos, QSize& videoSize)` | `CameraWindow::drawPluginZoom` | Each redraw of the plugin preview while the mouse is over it | Return `size` x `size` 8 bit camera pixels around `imagePos` (pixels of the image from `getCurrentImage`), the centre pixel in whole-image coordinates, and the size of the video part of the preview. False: no zoom (for example over the side panel). |
| `setPreviewMouse(QPointF imagePos, bool inside, bool leftDown)` | `CameraWindow::pluginHoverChanged` | Every mouse move, press and release over the plugin preview, and when it leaves | The mouse in pixels of the preview image and the left button, for plugins that use the mouse (the simulated fish). |
| `bool wantsIdlePreview()` | `CameraWindow::updateDisplayOnTimer` | Every display update without a capture | True: `getCurrentImage` is called although nothing is capturing (the simulated fish makes its own frames). |

`CameraWindow`:

- `applyPluginCameraCrop()` (in start capture, before `reset()`): reads the Format7 settings, calls `setCameraImageArea`, asks `getCameraCropRequest`, rounds offsets down and sizes up to the camera's step sizes, validates and sets the Format7 configuration. If the frame rate was at its maximum (within 1 %), it raises it to the new maximum. Then it calls `setCameraCrop` with the crop actually set (or an empty rectangle).
- `restorePluginCameraCrop()` (in stop capture, after the plugin's `stop()`): sets the old Format7 settings and frame rate back, grabs one whole image, and hands it to `showStillImage` and to the camera preview.
- `drawPluginZoom()`: draws the zoom after the preview is scaled, so a camera pixel is at least one screen pixel. The zoom is 240 screen pixels; it asks for 240 / magnification camera pixels. `pluginWheelTurned()` doubles or halves `pluginZoomMagnification_` between 1 and 16. `pluginHoverChanged()` redraws the plugin preview when not capturing (while capturing, every frame redraws it).
- The frame count and the "logging queue overflow" warning moved from the image into the status line.

`ImageLabel`: mouse tracking is on; `mouseMoveEvent` and `leaveEvent` set `isHovering()` / `getHoverPos()` and emit `hoverChanged()`. `wheelEvent` emits `wheelTurned(steps)` only if something is connected to it; else the wheel goes to the parent as before. The camera window connects only the plugin preview label.

## The simulated fish

The panel next to the plugin preview has three radio buttons, **Real fish**, **Mouse follow** and **Simulate**. A simulated fish is pasted into the frames the tracker gets, so tracking, the track file and the closed-loop output can be tested without a fish. The mode is never saved: every start is "Real fish".

| Part | Where | What |
|---|---|---|
| `FishSimulator` | `fish_simulator.hpp/.cpp` | Sprite library, movement, painting. Depends on OpenCV only (tested by `test_fish_simulator`). Not thread safe; the plugin calls it under its lock. |
| Sprite library | `tools/fish_sprites` | Offline tool: cuts the fish out of recorded frames as contrast against the background ((frame - background) / background, 0 outside the fish) and stores the bouts of `bouts.csv`. Format in the header of `fish_sprites.cpp`. |
| Modes in the plugin | `fishtrack_plugin.cpp` | `setSimMode`, `processFramesImpl` (paints the fish), `simTimerTick` (synthetic frames), `setPreviewMouse`, the radio buttons in `FishPanel`, commands `set-sim-mode`, `set-sim-mouse`, `get-sim-state`. |

- **Painting:** the sprite nearest to the current speed and tail angle (also mirrored, with the sign of the tail angle changed) is scaled from the pixel size of the library (0.1356 mm) to `simMmPerPixel`, turned to the heading, and multiplied into the frame as `frame * (1 + contrast)`, so it takes on the brightness of the scene. Camera frames are copied first (the camera's buffer is also what the logger writes, so the fish is never in the video file).
- **Mouse follow:** while the left button is held over the video of the plugin preview, the fish turns towards the mouse (at most 900 deg/s) and swims there (at most 100 mm/s), slower when it still has to turn and when close; the sprite follows the speed and the tail beats while it swims. `ImageLabel` has `isLeftDown()`; `CameraWindow::pluginHoverChanged` hands the mouse position and button to `BiasPlugin::setPreviewMouse`, which the plugin turns into pixels of the background image.
- **Simulate:** bouts are drawn from the recorded ones (duration, distance and turn of one bout, rest from the interval of another). The speed over the bout is a quick start and a glide, the turn happens at the start. Near a wall (12 mm) the turn is replaced by one towards the middle of the tank. The tail bends to the side of the turn (about 2.3 degrees of turn per degree of mean tail angle).
- **Arena and scale:** the tank rectangle of the tracking parameters (`tankLeft` ...), else the ROI, else the whole background; `simMmPerPixel` (default 0.1356) sets the pixel size.
- **Without a camera capturing:** a timer (`simFps`, default 60) makes frames of the background image with the fish in them and runs them through `processFramesImpl(frames, true)`. The preview is refreshed as well (`BiasPlugin::wantsIdlePreview`). While the camera sends frames, no synthetic frames are made. A capture start restarts the simulation at time 0.
- **Track file and queue:** entries with a simulated fish have `"simulated": true`, and `sim_x`, `sim_y`, `sim_theta` where it was put (in the coordinates of `x`, `y`, `theta`: centre of the ellipse, not the point between the eyes).
- **Settings:** `simLibraryPath` (empty: `fish_sprites.bin` next to the program), `simSeed` (0: new every time), `simMmPerPixel`, `simFps`; the library path is also in the settings dialog ("Fish sprites").
- **Commands** (`plugin-cmd`): `set-sim-mode` with `"mode": "real" | "mouse" | "simulate"`, `set-sim-mouse` with `x`, `y` (pixels of the background image) and `down` (stands in for the mouse), `get-sim-state`.
- **Behaviour of the tracker:** it takes the simulated fish as it takes a real one. A fish that appears somewhere else (the mode was just switched: it starts in the middle of the tank) is a jump, and a fish that is lost is only picked up again when it moves.
- **Test:** `test_fish_simulator <fish_sprites.bin> <background.png> [seconds]` runs both modes against `FishTracker` (mean error below 1 px in the test).

## How to add a parameter

1. Add the member with its default and a comment to `FishTrackParams` (`fish_tracker.hpp`), or to `FishTrackConfig` if only the plugin uses it.
2. Use it in `fish_tracker.cpp`. If it changes what `setBackground` prepares, it is enough that the plugin calls `setBackground` after every configuration change (`applyConfig` does).
3. Add it to `FishTrackConfig::toMap()` and `fromMap()` (`fishtrack_config.cpp`) with the same name. Use `readInt` with a minimum where a small value would break the tracker.
4. If it is a position in pixels of the background image, shift it in `shiftRoi()` too.
5. For a dialog field: add the widget to `fishtrack_plugin.hpp`, create it in `setupUi()` (with a tooltip) and add a form row, set it in `updateUiFromConfig()`, read it in `getUiValues()`, and enable or disable it in `setUiEnabled()`.
6. Document it in [doc/fishtrack_plugin.md](../fishtrack_plugin.md).
7. Add a check to `test_fish_tracker.cpp` if it changes the tracking.

## Building and running test_fish_tracker

`test_fish_tracker` is built from `test_fish_tracker.cpp` and `fish_tracker.cpp` only; it links OpenCV and nothing else. It is built when the CMake option `with_tests` is on (the default).

```powershell
cmake --build build --config Release --target test_fish_tracker
build\Release\test_fish_tracker.exe [background image] [OpenCV threads]
```

- `build` is your CMake build folder; with Visual Studio the program is in `src\plugin\fishtrack\<config>` below it.
- Without a background image (or with `-`), it makes a 4504 x 4504 background.
- The second argument sets the number of OpenCV threads.
- The OpenCV DLLs must be on the PATH.

It draws a fish into the background at several positions and directions (with noise and specks), runs every algorithm, and prints the mean and maximum time per frame and the largest position and angle errors. Then it runs checks: a fish outside the ROI is ignored, the background alone gives no fish, the median removes the fish, a moving fish with a larger distractor, a fish that jumps 1500 px (with and without path tracking and with the speed limit), a round blob larger than the fish, a wrong thing learned first and then forgotten, a ghost in the background, a larva turning in place (head from the eyes, position between the eyes), fish brighter and darker than the background, a fading ghost, and a rectangle ROI. It prints "all checks passed" or "CHECKS FAILED" and returns 1 if a check failed.

## Pitfalls

- **Hold the plugin lock.** Functions marked "lock is held by the caller" must not take it again (`Lockable` is not recursive as used here). Do not call `applyConfig` or `updateUiFromConfig` while holding it: both take it.
- **No full-size image work on the GUI thread.** `getCurrentImage` reduces the frame before drawing. Keep it that way; a 4504 x 4504 frame takes too long to draw at full size.
- **`currentImage_` is not copied.** It shares the pixels of the frame. Do not change it in place.
- **`x`, `y` when not found.** `trackFrame` adds the crop offset also when the fish is not found, so in memory (HTTP commands, side panel) `x`, `y` are not 0 then. `fishTrackResultToJson` writes `null` for `x`, `y`, `a`, `b`, `theta` and `area` of a not-found entry.
- **Frames that cannot be tracked are still logged** as not found (for example a wrong frame size). Only one warning is printed per capture.
- **Coordinates.** `config_` is in background pixels; the tracker works in frame pixels. Use `shiftRoi` and `cameraCrop_` when moving between them, and `cameraImageOrigin()` when talking to the camera window.
- **Theta sign with an origin.** The track file and the side panel turn the sign of theta with an origin; the direction rose does not (it uses image directions).
- **Track file.** It is closed only in `stop()`. After a crash it lacks the closing `]}`.
- **The background preview in the dialog** is reduced once per background image (`bgPreviewSource_` is the data pointer). If you change `bgImage_` in place, the preview is not updated.
- **Changing parameters during a capture** calls `setBackground` again, which resets the prepared images and the fading background (`bg16_`) to the loaded background image. The fish mask is kept.
- **`stop()` in compute mode** runs the median on the GUI thread; with 31 large frames this takes a moment.
- **Plugin name.** HTTP commands and the configuration use `FishTrack` (`PLUGIN_NAME`), not the display name.
