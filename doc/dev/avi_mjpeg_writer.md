# Multithreaded MJPG avi writer

`cv::VideoWriter` compresses MJPG on one thread: about 17 fps at 4504 × 4504, so the logger queue overflowed at the camera frame rate. `AviMjpegWriter` compresses on a thread pool and writes the .avi file itself: about 155 fps at the same size.

## Files

- `src/gui/avi_mjpeg_writer.hpp`, `src/gui/avi_mjpeg_writer.cpp`: the writer (added to `src/gui/CMakeLists.txt`).
- `src/gui/video_writer_avi.cpp`, `.hpp`: `VideoWriter_avi` uses it when the codec is `MJPG`; other codecs still go to `cv::VideoWriter`.

## Design

- `open(fileName, width, height, fps, quality = 90, threads = 0)`. `threads <= 0` means half of `std::thread::hardware_concurrency()`, at least 1 and at most 24. `VideoWriter_avi` passes `MJPG_QUALITY` (90) and the default thread count.
- `write()` queues a frame with a sequence number. It blocks while `2 × threads` frames are queued or encoded but not yet written, so memory grows in the image logger's queue, not here.
- Encoder threads run `cv::imencode(".jpg", ...)`. One writer thread writes the JPEGs in sequence order.
- File layout: OpenDML (AVI 2.0). RIFF segments of at most 1 GB (`MAX_SEGMENT_BYTES`), each with a standard index `ix00`. The header has a super index `indx` with 1024 entries (`SUPER_INDEX_ENTRIES`, so about 1 TB). The first segment also has an `idx1` index for AVI 1.0 readers. Header fields (frame counts, max frame size) are patched in `close()`.
- `VideoWriter_avi::finish()` (called by the image logger when logging stops) calls `close()`, so the file is complete then. The destructor also calls `close()`.
- Errors set `failed()`. `VideoWriter_avi` then throws `RuntimeError` (`ERROR_VIDEO_WRITER_ADD_FRAME` or `ERROR_VIDEO_WRITER_FINISH`). A failed JPEG encode gives an empty buffer.

## Pitfalls

- `write()` stores a shallow `cv::Mat` copy. The caller must not overwrite the image buffer until the frame is encoded.
- AVI 1.0 readers see only the first segment's frames.
- Only 8-bit gray or BGR images are supported.

## Testing

Log a few minutes at full resolution with format avi and codec MJPG. Check that the file opens in VLC and with `ffprobe`, that the frame count matches the BIAS frame counter (taking frame skip into account), and that files larger than 4 GB play to the end.
