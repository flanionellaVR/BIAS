# LUCID cameras (Arena SDK backend)

BIAS can control LUCID Vision Labs cameras through the Arena SDK. The camera SDK is chosen when BIAS is built: a build supports either FLIR cameras (Spinnaker) or LUCID cameras (Arena SDK), not both. The video backend (playback of video files) works in both builds.

## Supported cameras

The backend uses the GenICam features of the Arena SDK C API, so it should work with LUCID cameras that have these features. It was developed and tested with Arena SDK 1.0.85.12 and an Atlas ATV204S-M (monochrome, GigE Vision, 4504 × 4504). Other models have not been tested.

## Installing the Arena SDK

Install the Arena SDK from LUCID on every computer that runs the LUCID build of BIAS. The default location is `C:\Program Files\Lucid Vision Labs\Arena SDK`. The installer puts its `x64Release` folder on the system `PATH`, and BIAS loads the Arena DLLs from there; they are not copied next to `test_gui.exe`.

If the Arena SDK is not installed, a build made with MSVC still starts. The console prints `Arena SDK runtime (ArenaC_v140.dll) not found - LUCID cameras are not available`, BIAS finds no cameras, and `test_gui.exe -i <video-file>` still plays video files. The **Help -> About** dialog shows "not installed" in place of the SDK version.

## Building

Configure CMake with `-Dwith_spin=OFF -Dwith_arena=ON`. Enabling `with_spin` and `with_arena` together is a configure error. If the SDK is not in its default location, pass `-DArena_ROOT_DIR=<path>`. The full command is in the README, section "Arena SDK build (LUCID cameras)".

## Before connecting

- GigE cameras: the first time a newly built `test_gui.exe` runs, Windows Firewall asks whether to allow network access. Allow it, otherwise the image stream can be blocked. The rule is tied to the path of the exe.
- Close ArenaView and any other program that uses the camera. Only one program can control a camera at a time.

## Behaviour

- The camera is identified by its serial number. In the JSON configuration the serial number is the value of `camera.guid`.
- On connect BIAS switches automatic exposure and automatic gain off, selects the internal trigger (trigger selector `FrameStart`) and enables the frame rate control.
- For GigE cameras BIAS switches on packet size negotiation and packet resend.
- Camera properties map to these Arena features:

| BIAS property | Arena feature |
|---|---|
| Brightness | `BlackLevel` |
| Gamma | `Gamma` (with `GammaEnable`) |
| Shutter | `ExposureTime` (with `ExposureAuto`) |
| Gain | `Gain` (with `GainAuto`) |
| Trigger Delay | `TriggerDelay` |
| Frame Rate | `AcquisitionFrameRate` |
| Temperature | `DeviceTemperature` (read only) |

- The shutter can be set between 100 µs and 200 ms, and within the range the camera allows at the current frame rate.
- The region of interest and the pixel format are set in **Camera -> Format7 Settings**. Only image mode 0 is offered.
- Images are converted to a format OpenCV can use: Mono8, Mono16, BGR8 or BGR16 are passed on unchanged, RGB16 becomes BGR16, other colour formats become BGR8, other monochrome formats become Mono8 (8 bits or less) or Mono16 (more than 8 bits).
- The external trigger uses input `Line0`, rising edge.
- Time stamps come from the camera clock.
- The camera buffers are handed out oldest first (`OldestFirstOverwrite`). If BIAS does not keep up, the oldest waiting frames are overwritten.
- The Arena SDK writes a small `persist.json` file into the working directory.

## Error messages

If the Arena SDK is installed but fails to start or to list cameras, the error is printed to the console and BIAS starts without cameras.

## Test program

With `-Dwith_tests=ON` the build also contains `test_arena.exe`. It runs checks against the first connected camera (enumeration, capture, shutter, gain, region of interest, frame rate, pixel formats, trigger, reconnect) and prints PASS or FAIL for each. It restores the settings it changes.

- `test_arena`: run all tests.
- `test_arena --info`: only list the cameras and print their information.
- `test_arena --nodes`: also print all features of the camera with their values and ranges.
- `test_arena --save <dir>`: also save a few frames as PNG files to `<dir>`.
