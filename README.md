# BIAS

BIAS is a software application for recording video from FLIR IEEE 1394 and USB3 Cameras. BIAS 
is being developed with requirements of experiments in animal behaviors in mind, for example 
recording the behavior of fruit flies in walking arenas.

BIAS was based on an image acquisition software for Point Grey USB cameras developed by 
[Kristin Branson](https://github.com/kristinbranson) in the early 2010's. 
[Will Dickson](https://github.com/iorodeo) added support for firewire cameras (IEEE 1394)
and added graphical configuration. Development of BIAS continues in the 
[Branson Lab at Janelia](https://www.janelia.org/lab/branson-lab).


![Charlie the cat in BIAS](images/bias_charlie.png)


## Features

BIAS provides the following features: 

* Control of camera properties (brightness, shutter, gain, etc.)
* Timed video recordings
* Support for a variety of video file formats (avi,fmf, ufmf, mjpg, raw image
* files) etc. 
* JSON based configuration files 
* External control via http commands - start/stop recording, set camera
* configuration etc.
* A plugin system for machine vision applications and for controlling external
* instrumentation
* Multiple cameras
* Image alignment tools
* Cross platform - windows, linux


## Documentation

> [!WARNING]
> The current state of the documentation is rescued from an archive file, matched BIAS-v0.58 
> released on Jun 28, 2020 and was partially outdated at that time. 


- [Introduction](doc/intro.md)
- [Basic Usage](doc/basic_usage.md)
- [External Control HTTP Commands](doc/ext_control_http_cmds.md)
- [BIAS JSON configuration](doc/bias_json_config.md)
- [Setting up a build environment on Windows 7 & 8](doc/build_environ_setup_win.md)
- [Developer: thread affinity](doc/dev/thread_affinity.md)
- [Developer: ufmf background histogram](doc/dev/ufmf_background_histogram.md)
- [Developer: FlyTrack with large images](doc/dev/flytrack_large_images.md)
- [Developer: dialog sizes and display scaling](doc/dev/dialog_scaling.md)
- [Developer: connection error messages](doc/dev/connect_errors.md)
- [Developer: multithreaded MJPG avi writer](doc/dev/avi_mjpeg_writer.md)
- [LUCID cameras (Arena SDK backend)](doc/arena_camera_backend.md)
- [Developer: Arena SDK backend](doc/dev/arena_backend.md)

## Installation

### Windows 

- Download the release zip file `BIAS_exe_<version>.zip` from the "Releases" github page.
- Unzip this somewhere
- Run `test_gui.exe` (someday this will get a better name...)

## FlyTrack plugin

![FlyTrack Plugin Demo](images/DemoRTFlyTrack.gif)

Step-by-step instructions for doing real-time tracking of a single fly:

- Start BIAS
- Connect the camera
- (Camera should be stopped for the following.)
- Under the **Plugins** menu, select **FlyTrack**.
- Under the **Plugins** menu, select **Enabled** and make sure that there is a check mark next to it.
- *Compute the background model image*. This step can be skipped if you have a pre-computed background image from a previous run. 
    - Access the plugin settings from the menu **Plugins->Settings**.
    - Choose **Mode: Compute Background Image**
    - Choose a location to save the background image to at the field **Bkgd Image Path**. There is currently limited error checking. Make sure that this is a reasonable path (file does not have to exist, but the parent directory does). Example: `C:/Code/BIAS/testdata/20240409T155835_P1_movie1_bg_v0.png`.
    - Click "Done"
    - Click **Start** to start the camera running. Switch to the **Plugin Preview** tab to see the current estimate of the background image. You can **Stop** the camera when the background image looks correct -- like what the video would look like without any flies in it. 
- Set up tracking mode:
    - Go back to **Plugins->Settings**.
    - Switch to **Mode: Track Fly**
    - If you skipped the "Compute the background model image" step above, select an existing **Bkgd Image Path** and click **Load**. This will be pre-loaded if you followed the "Compute the background model image" step above. The background image should be visible on the right side of the Settings dialog.
    - Modify the following parameters as needed:
        - **Background subtraction** (used to find the fly body):
            - **Comparison Mode**: Whether flies are darker than the background (`FLY_DARKER_THAN_BG`), lighter (`FLY_BRIGHTER_THAN_BG`), or either (`FLY_ANY_DIFFERENCE_BG`).
            - **Background Threshold**: Minimum difference from the background for a pixel to count as foreground (the body). Higher = stricter.
        - **Region of Interest (ROI)**: where the fly can be; drawn in the preview with a red outline. Pixels outside are ignored.
            - **ROI Type**: `CIRCLE` (a circular arena) or `NONE` (whole frame).
            - **ROI Center X**, **ROI Center Y**, **ROI Radius**: center and radius (pixels) of the circular ROI.
        - **Head/tail resolution** (which end is the head): decided each frame from the fly's velocity, its recent orientation, and — if wing tracking is on — the wings (which trail behind the head).
            - **History Buffer Length**: number of past frames used to smooth velocity and orientation.
            - **Min. Speed**: minimum speed (pixels/frame) before the velocity cue is trusted (a slow/stationary fly gives no velocity cue).
            - **Speed Weight**: weight of the velocity cue in the head/tail decision.
            - **Wing Weight (head/tail)**: weight of the wing cue in the head/tail decision (only active when **Track Wings** is on).
        - **Wing tracking** (estimates the two wing angles; enable **Track Wings**):
            - **Track Wings**: turn wing-angle tracking (and the wing-aided head/tail) on/off.
            - **Normalize wing diff by background brightness**: divide the background difference by the local background brightness before thresholding, so the wing thresholds are invariant to the arena's illumination gradient (recommended for backlit arenas). When **on**, the wing thresholds below are on a 0–255 "fraction of light blocked × 255" scale; when **off**, they are raw intensity-difference counts. (The thresholds need different values in the two modes.)
            - **Wing High Thresh** / **Wing Low Thresh**: hysteresis thresholds for wing pixels — a wing region must contain at least one pixel above *High* and grows out through pixels above *Low*.
            - **Body Thresh**: pixels whose difference exceeds this are treated as body, not wing. Keep it above the wings' brightness so the abdomen isn't mis-counted as wing.
            - **Max Wing Px Angle (deg)**: only pixels within this angle of the rear axis are considered wing pixels (the window for the wing-angle histogram).
            - **Num Angle Bins**: number of bins in the wing-angle histogram.
            - **Min Wing Area**: minimum number of wing pixels needed to attempt a fit / to keep a detected wing.
            - **Min Peak Dist (bins)**: minimum separation (histogram bins) required between the two wing peaks.
            - **2nd Peak Frac Factor**: a second wing is accepted only if its peak holds at least `factor / Num Angle Bins` of the wing pixels.
            - **Min Nonzero Angle (deg)**: guards against detecting two wings on the same side of the body.
            - **Min Peak Frac**: minimum fraction of pixels in the primary peak bin (`0` = always pass).
            - **Body Dilate Radius**: radius (px) the body mask is grown by before excluding it from the wing search; larger removes more near-body penumbra (and legs) at the edge of the body.
            - **Wing Open Radius**: radius (px) of the morphological open/close on the wing mask; larger erodes thin structures such as legs and noise.
            - **Quadfit Radius (bins)**: ± bins used for the sub-bin quadratic refinement of each wing-angle peak.
            - **Smoothing Filter (comma-sep)**: smoothing kernel applied to the wing-angle histogram (e.g. `0.25,0.5,0.25`).
        - **Preview** (display only; do not affect tracking):
            - **Show wing segmentation**: in the Plugin Preview, draw the body/wing pixel classification (body blue, wings orange, translucent over the real image) plus the wing-fit lines, with no ellipse — useful for tuning the wing thresholds.
            - **Zoom in on the fly**: crop the Plugin Preview to a box around the fly and upscale it so the fly fills the view (works with either the segmentation or ellipse view).
        - **Output file**:
            - **Output Trajectory File Name**: Base name of the output trajectory. By default, this will go in the same directory as the video being logged. Example value: `track`.
            - **Absolute Path**: If you prefer to specify the absolute path to the output file, specify it here.
            - **Debug Output Folder**: Where to output debug information. Only needs to be set if the **Debug** flag is true.
            - **Debug**: when checked, write diagnostic images (background difference, foreground mask, and the wing/body segmentation under `wingseg/`) to the **Debug Output Folder**.
    - Click **Done**
- If you want to reuse this configuration later, select **File->Save Configuration**. The FlyTrack plugin configuration will be part of the general BIAS configuration file. You can load this configuration later by choosing **File->Load Configuration**. 
- If you want to record video as well, enable logging under the **Logging** menu. 
- **Start** the camera running. If you switch again to the **Plugin Preview** tab, you should see the foreground/background classification, the ellipse fit to this, and an asterisk plotted at the side of the fly assigned to tbe the head. 

## Command-line arguments

`test_gui.exe` accepts the following options. These are mainly for **offline tracking of recorded videos** (and for batch/headless runs); with no options BIAS starts normally and captures from an attached camera. When `-i`/`--in-video` is given, BIAS runs entirely from the video file and **no camera needs to be attached**.

| Option | Argument | Description |
| --- | --- | --- |
| `-i`, `--in`, `--in-video` | `<in-video-file>` | Capture from a video file instead of a camera. |
| `-c`, `--config` | `<config-file>` | Load a BIAS configuration (camera + plugin settings, including FlyTrack) from a JSON file at startup. |
| `-s`, `--start-frame` | `<start-frame>` | When reading from a video (`-i`), seek to and begin tracking at this frame instead of the beginning (video input only). Useful for jumping to a segment of interest without tracking from frame 0. |
| `-o`, `--out-track` | `<out-track-file>` | Write the FlyTrack trajectory to this path, overriding the output path in the config. |
| `--debug-seg-all-frames` | _(flag)_ | Dump the wing-segmentation debug image for **every** frame (to `<Debug Output Folder>/wingseg/wingseg_<frame>.png`) instead of only the first tracked frame. Requires **Debug** enabled in the config. Writes one PNG per frame — run short segments. |
| `--play-fps` | `<fps>` | When reading from a video (`-i`), throttle playback to this many frames per second so it plays at a realistic rate like a real camera, instead of as fast as the machine can decode/track. `0` (default) = flat out. Useful when testing live behavior (e.g. HTTP polling) against a recorded video. |
| `-h`, `--help` | _(flag)_ | Show the help message and exit. |

Example — track a recorded video with a saved configuration, starting at frame 15000 and writing the trajectory to a chosen file:

```powershell
C:\Code\BIAS\build-vs\Release\test_gui.exe `
    -i C:\path\to\video.avi `
    -c C:\path\to\bias_config.json `
    -s 15000 `
    -o C:\path\to\trx.json
```

The FlyTrack plugin must be enabled (in the loaded config, or via the **Plugins -> Enabled** menu) for tracking to run.

## External control over HTTP

BIAS exposes an HTTP server for external control — start/stop capture, configuration, and reading tracking results. Each camera window runs its own server. The port is `5000 + 10 × (camera number + 1)`, so **5010** for the first camera (camera 0); it can be overridden in the configuration (allowed range 5000–20000).

Commands are sent as URL query parameters; the response is a JSON array of `{command, success, message, value}` objects:

```
http://127.0.0.1:5010/?get-status
http://127.0.0.1:5010/?start-capture
```

### Reading the FlyTrack trajectory

FlyTrack results are read with `plugin-cmd`, whose value is a URL-encoded JSON object `{"plugin":"FlyTrack","cmd":"<cmd>"}`. The tracker pushes one ellipse per tracked frame onto a queue; the commands differ in how they read it:

| `cmd` | Returns | Effect on the queue |
| --- | --- | --- |
| `pop-back-track` | newest entry | removes it |
| `pop-front-track` | oldest entry | removes it (drains in order) |
| `get-last-clear-track` | newest entry | clears the whole queue |

Each returned ellipse is a JSON object with these keys:

| Key | Unit | Meaning |
| --- | --- | --- |
| `frame` | count | Frame number from the image grabber, counted from 0 at every capture start. |
| `timestamp` | ms | Wall clock (ms since the Unix epoch) at the moment the JSON was built; for an HTTP reply that is the time of the request. Not the capture time. |
| `capture_time` | s | Capture time of the tracked frame in seconds since the capture started, from the camera's image timestamp (for video input: frame index times frame interval), with 6 decimals. Restarts near 0 at every capture start. `0.000000` for `get-arena-params`, which involves no frame. Added in 0.80.1. |
| `x`, `y` | px | Ellipse center in image coordinates. |
| `a`, `b` | px | Semi-major and semi-minor axis (twice the standard deviation of the foreground pixels along each axis). |
| `theta` | rad | Body orientation, pointing to the end assigned to the head. |
| `wing_anglel`, `wing_angler` | rad | Left and right wing angle, relative to the rear body axis (`theta` + pi). |
| `wing_trough_angle` | rad | Angle of the trough between the two wings, relative to the rear body axis. |
| `nwings` | count | Number of wings detected: 0, 1 or 2. |
| `wing_areal`, `wing_arear` | px | Pixel area of the left and right wing. |

The wing fields are 0 when wing tracking is off. `get-arena-params` returns the circular ROI in the same format (`x`, `y` = center, `a` = `b` = radius, `theta` = 0; all 0 when the ROI type is `NONE`). The same keys appear in every entry of the FlyTrack track log (the `"track"` array of the output trajectory file).

### Polling faster than the frame rate (keep-alive)

By default the server closes the TCP connection after each response. Opening a new connection for every poll caps the rate (~50 Hz in practice) and adds latency — a problem when you want to poll *faster* than the camera so the consumer always has the newest frame.

To avoid this, a polling client can request **HTTP keep-alive**: reuse one TCP connection and append `&keep-alive=1` to each `plugin-cmd` request. The server then leaves the connection open for the next request. Measured against a 120 fps video, this raised polling from ~50 Hz to ~500 Hz at ~1–2 ms latency, with **0% of produced frames dropped** when reading with `get-last-clear-track`.

- Keep-alive is honored **only** for `plugin-cmd` requests that include `keep-alive=1`; every other command always closes the connection, and clients that don't opt in are unaffected.
- A kept-open connection is closed automatically after 5 s of inactivity, so an abandoned client doesn't leak a connection.
- Send `keep-alive=0` (or just close the socket) on the final poll for a clean shutdown.

The reference polling client is `tools/stress_test_bias.py` (next section); it uses keep-alive by default and `--no-keep-alive` reverts to a new connection per poll.

### Stress testing the tracking endpoint

`tools/stress_test_bias.py` polls a FlyTrack track command as hard as it can and reports dropped frames, empty polls, request latency, hangs and the reported capture times (ordering and camera interval). It needs `pip install requests` and a running BIAS window with FlyTrack enabled and capturing (video mode with `-i` works without a camera). It first empties the track queue so frames tracked before the run don't count, then runs two phases back to back: max speed (no delay), then paced to the camera's reported FPS (120 if none is reported). With `--csv`, each phase also gets a CSV and a markdown report.

`--cmd` picks what to poll and therefore what a frame-number jump means: `pop-back-track` (default, what BIASBridge polls) mixes "polled too slowly" with tracker drops; `pop-front-track` drains the queue in order, so jumps are genuine tracker drops; `get-last-clear-track` counts every produced frame the consumer never saw.

```powershell
python tools\stress_test_bias.py --track-guid 23577160 --duration 300
python tools\stress_test_bias.py --track-host http://127.0.0.1:5020 --duration 3600 --csv stress.csv
python tools\stress_test_bias.py --track-host http://127.0.0.1:5010 --cmd pop-front-track --duration 20
python tools\stress_test_bias.py --track-host http://127.0.0.1:5010 --no-keep-alive --duration 20
```

## Developer Build Instructions

### Requirements
- Visual Studio 2022 Community Edition
- CMake 3.29.2
- Qt 5
- OpenCV 4
- Spinnaker 2.6.0 

### Notes
  
Here is how I built BIAS on Windows, May 2024. 

- Installed Visual Studio 2022 Community Edition.
- Selected the following workloads during install
    - Desktop development with C++
    - Universal Windows Platform development (not sure if this is necessary)
    - Python development (probably not necessary)
    - Github copilot workloads (definitely not necessary)
- Installed CMake 3.29.2 https://cmake.org/download/
- Install Qt5
    - if Anaconda is installed this comes with Qt:
        - Anaconda version 2023.07.1 was installed on my machine already, used its build of Qt
        - Added Qt to my PATH environment variable:
        - \<anaconda3>\Library\Lib\cmake\Qt5
        - \<anaconda3>\Library\plugins\platforms
        - \<anaconda3>\Library\bin
    - otherwise get the online installer from https://www.qt.io/download-open-source
        - activate the installation from "Archive"
        - choose the latest Qt5 version (e.g. 5.15.2)
        - select the build environment you want to use (e.g. MSVC 2019 64-bit)
        - deselect all other environments to save time and space
        - add to PATH: <qt5>\msvc2019_64\lib\cmake, <qt5>\msvc2019_64\bin, <qt5>\msvc2019_64\plugins\platform
- Cloned OpenCV 4 from https://github.com/opencv/opencv
- Built OpenCV:
  - In CMake, set <opencv> as source directory and <opencv>/build as build directory
  - Clicked Configure
  - Made sure WITH_FFMPEG was checked (default)
  - Made sure CMAKE_INSTALL_PREFIX was \<opencv>/build/install (default)
  - Clicked Configure
  - Clicked Generate
  - Opened the project in VisualStudio
  - Chose Release x64 and Build
- Added \<opencv>\build\bin\Release to PATH environment variable
- Downloaded and installed Spinnaker 2.6.0. There are newer versions, code might not be compatible.
- Opened BIAS in CMake, configured, made sure Spinnaker and Video backends were selected, generated, opened in VisualStudio, and built. 
- This builds test_gui.exe, which can be run by double-clicking or from the command line.
    - With the vanilla Qt5 installation, I also had to follow the [Qt Windows Deployment step](https://wiki.qt.io/Deploy_an_Application_on_Windows) and run: `<qt5>\msvc2019_64\bin\windeployqt.exe test_gui.exe`

![screenshot from the Qt5 installer](images/qt5-inasdasdstaller.png)

#### Notes KB 2026-06-22

Installing dependencies
- Already had Visual Studio 2022 Community Edition.
- Installed CMake 4.4.0-rc2
- Already had /c/Code/opencv4
- Added C:\Code\opencv4\build\bin\Release to PATH environment variable
- Installed Spinnaker 2.6.0, selected SDK, added third party and C source, added GigE interface (made a copyin BIAS/resources)
- Installing Qt 5:
  - Downloaded the Online installer
  - Selected Custom
  - Under Show, selected Archived
  - Selected Qt for Development -> Qt -> Qt 5.15.2 -> MSVC 2019 64-bit
- Added C:\Qt\5.15.2\msvc2019_64\bin to PATH environment variable

 CMake compatibility updates needed for CMake 4:
- Updated all `cmake_minimum_required(VERSION 2.8 FATAL_ERROR)` calls to `VERSION 3.10`.
- Removed `cmake_policy(SET CMP0046 OLD)`, because CMake 4 no longer supports OLD behavior for CMP0046.
- Removed invalid `add_dependencies(... ${*_FORMS})` calls where `.ui` files were being treated as CMake targets. The generated UI headers are already included in the target source lists via `qt5_wrap_ui`.

Configure from PowerShell:

```powershell
cd C:\Code\BIAS
cmake -S . -B build-vs `
    -G "Visual Studio 17 2022" `
    -A x64 `
    -DOpenCV_DIR=C:\Code\opencv4\build `
    -DQt5_DIR=C:\Qt\5.15.2\msvc2019_64\lib\cmake\Qt5 `
    -Dwith_spin=ON `
    -Dwith_fc2=OFF `
    -Dwith_dc1394=OFF `
    -Dwith_qt_gui=ON `
    -Dwith_video_backend=ON `
    -Dwith_tests=OFF
```

Build:
`cmake --build build-vs --config Release`

Deploy Qt runtime files next to the executable:
`C:\Qt\5.15.2\msvc2019_64\bin\windeployqt.exe C:\Code\BIAS\build-vs\Release\test_gui.exe`

Open project in Visual Studio:
- Open project `BIAS\build-vs\bias.sln`
- Set configuration to Release | x64

OpenCV's DLLs are copied next to test_gui.exe by the build, after windeployqt: every DLL
of the OpenCV that BIAS was configured with (`OpenCV_DIR`), in its version, and its FFmpeg
plugin `opencv_videoio_ffmpeg<version>_64.dll`, which video input (`-i`) needs. The build
prints "Copying OpenCV <version>'s DLLs and its FFmpeg plugin next to test_gui.exe". Do not
copy OpenCV DLLs by hand: their names carry the version (`opencv_core4120.dll` for 4.12.0),
and DLLs of another version make test_gui.exe stop at startup with "The code execution
cannot proceed because opencv_video4120.dll was not found" on a computer without OpenCV on
the PATH (#17). This needs CMake 3.21 or newer; older versions print a warning instead.

With the Spinnaker backend (`with_spin`), the build also copies the Spinnaker SDK's runtime
DLLs next to test_gui.exe, from `bin64\vs2015` of the SDK it found
(`C:\Program Files\FLIR Systems\Spinnaker\bin64\vs2015`): SpinnakerC_v140.dll,
Spinnaker_v140.dll, the GenICam DLLs (GCBase, GenApi, Log, log4cpp, MathParser,
NodeMapData, XmlParser, `_MD_VC140_v3_0`) and libiomp5md.dll. GenICam's license goes to
`licenses\GenICam` next to them, because the GenICam runtime may only be redistributed with
its notice; keep that folder in a release zip. The build prints "Copying Spinnaker's runtime
DLLs next to test_gui.exe, and GenICam's license to licenses/GenICam". Configuring stops
with an error if one of the DLLs is missing, e.g. with a Spinnaker version that names them
differently. A computer with a camera still needs the Spinnaker SDK installed, for FLIR's
USB3 driver.

Program was crashing in the StampedePlugin, commented out. 

### Video-only build (no camera backend)

BIAS can be configured with every camera backend switched off and only the
video backend enabled. No camera SDK (Spinnaker, FlyCapture2, libdc1394) is
needed, so this is the configuration for CI runners and for developing against
recorded videos on a machine without cameras:

```powershell
cmake -S . -B build-video `
    -G "Visual Studio 17 2022" `
    -A x64 `
    -DOpenCV_DIR=C:\Code\opencv4\build `
    -DQt5_DIR=C:\Qt\5.15.2\msvc2019_64\lib\cmake\Qt5 `
    -Dwith_spin=OFF `
    -Dwith_fc2=OFF `
    -Dwith_dc1394=OFF `
    -Dwith_video_backend=ON `
    -Dwith_qt_gui=ON `
    -Dwith_tests=OFF
cmake --build build-video --config Release
```

Notes:

- CMake prints `No camera backend enabled: video-only build` at configure
  time. Switching the video backend off as well is an error (at least one
  backend must be enabled).
- The camera facade (`src/facade`) compiles through its `#else` stubs: the
  per-backend `createCameraDevice_*` methods become no-ops and
  `CameraFinder` finds no cameras.
- In this build `test_gui` has no cameras to enumerate, so start it with a
  video file: `test_gui.exe -i path\to\video.avi`. The GUI then creates a
  single camera window that captures from the file.
- `with_tests` should stay OFF: the per-backend test programs (`test_spin`,
  `test_fc2`, `test_dc1394`) are only added when their backend is on, so the
  option builds nothing here. They are also the only remaining callers of
  OpenCV highgui window functions (`cv::namedWindow`, `cv::imshow`), which a
  headless OpenCV may lack. The former `fly_sorter` demo and its `with_demos`
  option were removed (#35), so there is no demo flag to turn off for CI.

### Arena SDK build (LUCID cameras)

BIAS can be built for LUCID Vision Labs cameras, using the Arena SDK, instead of
for FLIR cameras with Spinnaker. The camera SDK is chosen at configure time and a
build contains one of the two: switching `with_spin` and `with_arena` on together
is a configure error. The video backend can stay on in either build.

Requirements: the Arena SDK installed in its default location
(`C:\Program Files\Lucid Vision Labs\Arena SDK`; pass `-DArena_ROOT_DIR=...`
otherwise). Developed and tested with Arena SDK 1.0.85.12 and an Atlas
ATV204S-M (monochrome, GigE Vision).

```powershell
cmake -S . -B build `
    -G "Visual Studio 17 2022" `
    -A x64 `
    -DOpenCV_DIR=C:\Code\opencv4\build `
    -DCMAKE_PREFIX_PATH=C:\Qt\5.15.2\msvc2019_64 `
    -Dwith_spin=OFF `
    -Dwith_arena=ON `
    -Dwith_fc2=OFF `
    -Dwith_dc1394=OFF `
    -Dwith_video_backend=ON `
    -Dwith_qt_gui=ON `
    -Dwith_tests=ON
cmake --build build --config Release
```

Notes:

- The Arena runtime DLLs are not copied next to `test_gui.exe`. The Arena SDK
  installer puts its `x64Release` folder on the system `PATH` and that is where
  they are loaded from, so the SDK has to be installed on the machine BIAS
  runs on. The OpenCV DLLs still have to be next to the exe or on the `PATH`.
- GigE cameras: the first time a newly built `test_gui.exe` (or
  `test_arena.exe`) runs, Windows Firewall asks whether to allow it network
  access. Allow it, otherwise the image stream from the camera can be blocked.
  The rule is tied to the path of the exe.
- Close ArenaView (and any other program using the camera) first - only one
  program can control the camera at a time.
- The camera is identified by its serial number, which is the `guid` in the
  BIAS configuration file.
- On connect BIAS switches automatic exposure and automatic gain off, selects
  the internal trigger and enables the frame rate control, as it does for
  Spinnaker cameras.
- The external trigger uses input `Line0` with the rising edge
  (`CameraDevice_arena::ExternalTriggerSource`).
- Image buffers are handed out oldest first (the Arena SDK default,
  `OldestFirstOverwrite`). If BIAS can't keep up, the oldest waiting frames
  are overwritten.
- The Arena SDK writes a small `persist.json` file into the working directory.
- `with_tests=ON` builds `test_arena.exe`, which checks the backend against a
  connected camera (enumeration, capture, shutter, gain, region of interest,
  frame rate, pixel formats, trigger, reconnect) and prints PASS/FAIL for each
  check. It restores the settings it changes. `test_arena --nodes` also lists
  all features of the camera with their values and ranges, 
  `test_arena --save <dir>` saves a few frames as PNG files.

### Running on a machine without the camera SDK

With MSVC the camera SDK library (`SpinnakerC_v140.dll` or `ArenaC_v140.dll`)
is linked delay loaded (`/DELAYLOAD`), so Windows does not need it to start
`test_gui.exe`. Before the first call into the SDK, `CameraFinder` checks that
the library can be loaded (`isRuntimeLibraryAvailable` in
`src/facade/runtime_library.cpp`). If it can't, the console prints e.g.
`Spinnaker runtime (SpinnakerC_v140.dll) not found - FLIR cameras are not available`,
BIAS reports "No cameras found" and `test_gui.exe -i <video-file>` still works.

The same applies if the SDK is installed but fails to start or to list its
cameras: the error is printed to the console and BIAS starts without cameras.
The About dialog shows "not installed" in place of the SDK version.

This is set up for Windows/MSVC only. With other compilers the SDK has to be
installed to start the program.

### Deploying the Qt runtime (windeployqt)

This now runs automatically as a CMake post-build step for `test_gui` (see `WINDEPLOYQT_EXECUTABLE` in the top-level `CMakeLists.txt`), copying the matching Qt DLLs next to the exe so it can't pick up an incompatible Qt bundled with another SDK (e.g. Spinnaker's Qt 5.7) via `PATH`.
To run it manually instead, e.g. for deployment to a machine without Qt installed: `<qt5>\msvc2019_64\bin\windeployqt.exe --no-translations path\to\test_gui.exe`.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for how to file an issue and get a change merged into `trackfly`. Reviews are risk-based: the reviewer decides how deep to look, and the author owns the change.
