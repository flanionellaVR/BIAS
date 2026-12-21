# Introduction

> [!WARNING]
> This current state of the documentation is rescued from an archive file, matched BIAS-v0.58 
> released on Jun 28, 2020 and was partially outdated at that time. 

## BIAS - Basic Image Acquisition Software

BIAS is a software application for recording video from IEEE 1394 and USB3 Cameras. BIAS was intially designed as image acquisition software for experiments in animial behavior. For example, recording the behavior of fruit flies in a walking arena.

### Features

BIAS provides the following features:

- Control of camera properties (brightness, shutter, gain, etc.)
- Timed video recordings
- Support for a variety of video file formats (avi,fmf, ufmf, mjpg, raw image files) etc.
- JSON based configuration files
- External control via http commands - start/stop recording, set camera configuration etc.
- A plugin system for machine vision applications and for controlling external instrumentation
- Multiple cameras
- Image alignment tools
- Cross platform - windows, linux

Examples of the BIAS’s basic camera control window is show below.

### Preview Tab

![Charlie the cat in BIAS](../images/bias_charlie.png)

### Histogram

![Histogram tab in BIAS](../images/histogram.png)

## Plugin system

BIAS’s plugin system enables the deveolopment of custom machine vision applications and control of external intrumentation. Plugins can be developed where external instrumentation is triggered based in realtime image processing alogorithms. For exmaple, triggering a laser an object is detected in a particular region of the image.

### Example plugin GUI

![Example plugin windows in BIAS](../images/grab_detector_live_plot.png)

- [Fish Track plugin: user guide](fishtrack_plugin.md)
- [Fish Track plugin: developer guide](dev/fishtrack_plugin.md)


## Backends

BIAS support to different backends for accessing the cameras

- Point Grey’s FlyCapture2 http://www.ptgrey.com/flycapture-sdk
- libdc1394 http://damien.douxchamps.net/ieee1394/libdc1394/
- LUCID Vision Labs' Arena SDK, see [LUCID cameras (Arena SDK backend)](arena_camera_backend.md)

Note, BIAS can only use one backend at a time and the software must be compiled for use with the backend.

## Developer documentation

- [Thread affinity](dev/thread_affinity.md)
- [ufmf background histogram](dev/ufmf_background_histogram.md)
- [FlyTrack with large images](dev/flytrack_large_images.md)
- [Dialog sizes and display scaling](dev/dialog_scaling.md)
- [Connection error messages](dev/connect_errors.md)
- [Multithreaded MJPG avi writer](dev/avi_mjpeg_writer.md)
- [Arena SDK backend](dev/arena_backend.md)
