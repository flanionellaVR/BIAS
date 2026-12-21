# Connection error messages

When `CameraWindow::connectCamera()` fails, the message starts with a plain explanation, followed by the driver message as details. The same message goes to the error dialog and to `RtnStatus::message`, so the HTTP `connect` command returns it as well.

## Files

- `src/gui/camera_window.cpp`: `CameraWindow::connectErrorExplanation()` and the file-local helper `otherCameraPrograms()`.
- `src/gui/camera_window.hpp`: declaration of `connectErrorExplanation()` (static).

## Design

- `connectErrorExplanation(errorMsg)` matches the driver text against GenICam / GenTL error names and codes: `GC_ERR_ACCESS_DENIED` or `(-1005)`, `GC_ERR_TIMEOUT` or `(-1011)`, `GC_ERR_NOT_AVAILABLE`, `(-1014)` or `GC_ERR_INVALID_ID`. Anything else gets a generic sentence. Matching on text keeps the change inside the GUI; the backends need no new error IDs.
- For access denied, `otherCameraPrograms()` runs `tasklist /FO CSV /NH` (Windows only, 3 s timeout) and looks for known executables: `test_gui.exe`, `bias.exe`, `bias_gui.exe`, and names starting with `arenaview`, `spinview` or `flycap`. The own process id is skipped. On other platforms, or if `tasklist` fails, the list is empty and the message says that no other program was found.

## Pitfalls

- The list shows only programs on this computer. A GigE camera can also be held by another computer, or by a program that just exited, until the camera's heartbeat times out.
- If the executable has another name (for example a renamed BIAS build), it is not found. Extend the name list in `otherCameraPrograms()`.
- `tasklist` blocks the GUI thread for up to 3 s, only on the access denied path.

## Testing

Open a camera in ArenaView (or a second BIAS), then press **Connect** in BIAS. The dialog should name the other program and its process id.
