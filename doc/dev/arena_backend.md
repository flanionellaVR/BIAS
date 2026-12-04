# Arena SDK backend (developer notes)

User documentation: [LUCID cameras (Arena SDK backend)](../arena_camera_backend.md). Build command: README, section "Arena SDK build (LUCID cameras)".

## Files

- `cmake/Modules/FindArena.cmake`: finds the SDK (`Arena_ROOT_DIR`, default `C:\Program Files\Lucid Vision Labs\Arena SDK`), sets `Arena_LIBRARY` / `Arena_LIBRARIES`.
- `CMakeLists.txt`: option `with_arena` (default `OFF`), define `WITH_ARENA`, configure error if `with_spin` and `with_arena` are both on, delay loading of the SDK DLLs (see below).
- `src/backend/arena/`
  - `camera_device_arena.cpp/.hpp`: `CameraDevice_arena`, the `CameraDevice` implementation.
  - `utils_arena.cpp/.hpp`: process-wide Arena system, camera enumeration, `Node_arena` (wrapper for GenICam nodes), pixel format conversion, error strings.
  - `guid_device_arena.cpp/.hpp`: `GuidDevice_arena`, a guid that holds the serial number.
- `src/facade/`: `CAMERA_LIB_ARENA`, `ERROR_ARENA_*` codes and `throw_ERROR_NO_ARENA` (`basic_types.hpp`, `exception.*`), `Camera::createCameraDevice_arena`, `Guid::fromSerialNumber_arena`, `CameraFinder::update_arena` and the query context, `runtime_library.cpp/.hpp`.
- `src/gui/camera_window.*`, `src/gui/main.cpp`: `CameraWindow::cameraSdkVersionString` (was `spinnakerVersionString`) for the About dialog, filled from `CameraFinder::getCameraSdkVersionString()`.
- `src/test/test_arena.cpp`: facade-level test program.

## Design decisions

- **C API.** The backend uses ArenaC, like the Spinnaker backend uses SpinnakerC.
- **SDK headers only in .cpp files.** The Arena handles are `void*` typedefs, so the backend headers use `void*`. This keeps the SDK's global typedefs (for example `bool8_t`, which clashes with Spinnaker's) out of the rest of BIAS. The SDK include path is set only in `src/backend/arena/CMakeLists.txt`.
- **One system per process.** The Arena SDK allows one open system per process. `acquireSystem_arena()` / `releaseSystem_arena()` reference-count it, shared by the camera finder and every camera device.
- **Guid = serial number.** `camera.guid` in the configuration is the serial number.
- **Property mapping.** BIAS properties are mapped to GenICam features (Brightness → `BlackLevel`, Shutter → `ExposureTime`, Frame Rate → `AcquisitionFrameRate`, ...). `Node_arena` maps float features onto the integer range BIAS uses for the property sliders. The shutter range is cut to `MinAllowedShutterUs` (100) and `MaxAllowedShutterUs` (200000) to keep the slider usable.
- **Grab timeout.** `grabImage()` waits at most `GrabTimeoutMs` (100 ms). The image grabber holds the camera lock while it grabs, so this bounds how long a property change from the GUI waits.
- **Pixel formats.** The pixel format is read in `startCapture()` (it cannot change while streaming). `getSuitablePixelFormat_arena()` picks the target format and `acImageFactoryConvert` converts when needed.
- **Only image mode 0**, as in the Spinnaker backend.

## Starting without the SDK

With MSVC the Spinnaker and Arena DLLs are linked with `/DELAYLOAD` (plus `delayimp`, and `/IGNORE:4199`). `BIAS_SPIN_RUNTIME_LIB` and `BIAS_ARENA_RUNTIME_LIB` hold the DLL names, derived from the import library names. Before the first SDK call, `CameraFinder` calls `isRuntimeLibraryAvailable()` (`src/facade/runtime_library.cpp`), which tries `LoadLibraryA` with the "DLL not found" system dialog suppressed and caches the result. If the DLL is missing, that SDK is skipped. If the SDK fails to start or to list cameras, the error goes to `stderr` and the camera list stays empty; this replaces the "Camera enumeration failed" dialog for these two SDKs. On other platforms and compilers `isRuntimeLibraryAvailable()` returns `true` and the SDK must be installed.

Pitfall: any call into the SDK before the check (for example a static initialiser) would fail with a delay-load exception. Keep all SDK calls behind `CameraFinder`'s availability flags.

## Loading a configuration: properties are set twice

Also on this branch (`src/gui/camera_window.cpp`, `CameraWindow::setCameraFromMap`): the frame rate range depends on the region of interest, and the shutter range on the frame rate. The properties were set before the Format7 settings, limited to the old ranges, so a configuration with a smaller ROI and a higher frame rate had to be loaded twice. Now the properties are set again after the Format7 settings, up to two more passes, each with freshly read property ranges. This applies to all backends.

## Testing

Build with `-Dwith_tests=ON` and run `test_arena.exe` with a camera connected (see the user documentation for its options). Allow the firewall prompt for GigE cameras, and close ArenaView first.
