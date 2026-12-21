# FlyTrack with large images

Found while running FlyTrack with a LUCID Atlas camera at 4504 × 4504.

## Crash on stop without a background file

`FlyTrackPlugin::finishComputeBgMode()` (`src/plugin/flytrack/flytrack_plugin.cpp`) called `cv::imwrite` with `config_.bgImageFilePath`. For an empty path `cv::imwrite` throws, and the exception left a Qt event handler, which ends the program.

Now:

- If the path is empty, a `QFileDialog` asks for one.
- The image is written with `saveBgMedianImage()`, which catches the OpenCV exceptions.
- If saving fails, a `QMessageBox` warns.
- The computed median is passed to `setBackgroundModel()` under the plugin lock in every case, then `bgImageComputed_` is set.

## Slow connected components

`largestConnectedComponent()` counted each component with `cv::countNonZero(ccLabels == i)`: one full image scan per component, about 5.5 ms per component at this size. It now uses `cv::connectedComponentsWithStats` and reads `CC_STAT_AREA`.

## Unbounded plugin queue

`ImageDispatcher::run()` (`src/gui/image_dispatcher.cpp`) pushed every frame to the plugin queue without a limit. While FlyTrack was busy, the queue grew until memory ran out (379 GB committed in one run), and Stop froze the GUI. The dispatcher now pops the oldest frames while the queue holds `PluginHandler::MAX_IMAGE_QUEUE_SIZE` (500) or more, and prints a message to `stderr` once per run. This applies to all plugins, not only FlyTrack.

## Settings dialog layout

- `flytrack_plugin.ui`: the fixed dialog minimum size (907 × 472) and the preview minimum height (500) are removed, so the layout's own minimum applies and the rows are no longer squeezed.
- The preview label no longer uses `setScaledContents(true)`, which stretched the image. `setPreviewImage()` keeps a copy in `previewPixmap_` (at most 2048 pixels on a side), and `updatePreviewPixmap()` scales it with the aspect ratio kept. An `eventFilter` on the label calls it again on resize.

## Open points

Tracking at 4504 × 4504 is still slower than the camera frame rate. Queue size 500 can still need about 10 GB with 8-bit images of this size.
