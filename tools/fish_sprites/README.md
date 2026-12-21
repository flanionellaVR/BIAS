# fish_sprites: sprite library for the simulated fish

Makes the library the FishTrack plugin uses for **Mouse follow** and **Simulate** (see `doc/dev/fishtrack_plugin.md`
and `doc/fishtrack_plugin.md`). It cuts the fish out of recorded frames and stores it as contrast against the background,
together with the bouts the simulated swimming is drawn from.

## The easy way: `make_sprite_library.ps1`

```powershell
# one recording, many sprites from it
tools\fish_sprites\make_sprite_library.ps1 -Out D:\fish\one -SpritesPerStratum 40 `
    -Recordings C:\Users\labadmin\Videos\bias_video_cam_0_date_2026_12_04_time_17_15_47_v001.ufmf

# all recordings of a day from 15:00
tools\fish_sprites\make_sprite_library.ps1 -Out D:\flanionellaVR\fish_analysis_out `
    -Since 2026_12_04_time_15_00_00 -Until 2026_12_04_time_23_59_59
```

`Get-Help .\make_sprite_library.ps1 -Full` lists all parameters. The script

1. tracks every recording again with `fish_measure` (slow; skipped for recordings that already have their `_frames.csv`
   in `-Out`; `-Force` to redo): `<hh_mm_ss>_frames.csv` (the **tracking file**), `_info.txt`, `_background.png`, `_qc.jpg`;
2. finds the swim bouts with `fish_behavior` into `<Out>\behavior\bouts.csv` (or uses `-Bouts`);
3. makes the library `<Out>\fish_sprites.bin` with `fish_sprites` (this tool).

It builds the tools if their `.exe` is missing. `fish_measure` and `fish_behavior` are in `tools/fish_analysis` of the
branch `feature/fish-behavior-analysis` (`-AnalysisTools`; default: the worktree `D:\flanionellaVR\BIAS-wt-analysis`),
`fish_sprites` is built in `tools\fish_sprites\build`. OpenCV is the only dependency (`-OpenCvDir`).

Needs: the `.ufmf` recordings (BIAS logging, ufmf format), a BIAS configuration file with the plugin settings the fish was
tracked with (`-Config`), and the background image of the whole sensor (`-SensorBackground`).

A few hundred sprites are enough. Put the library next to `test_gui.exe` as `fish_sprites.bin`, or set its path in the
plugin settings ("Fish sprites"). To look at the sprites:

    pixi run python ..\..\fish_sprites\preview_sprites.py library.bin montage.png      (in tools\fish_analysis\python)

## By hand

Input: recordings analysed by `fish_measure`: `<prefix>_frames.csv`, `_info.txt` and `_background.png` in one folder,
the `.ufmf` recordings where `_info.txt` says, and a `bouts.csv` (from `fish_behavior` or the Python analysis).

    cmake -S tools/fish_sprites -B tools/fish_sprites/build -DOpenCV_DIR=<OpenCV build dir>
    cmake --build tools/fish_sprites/build --config Release
    fish_sprites <out.bin> <bouts.csv> <analysis_dir> [sprites_per_stratum=7] [prefix ...]

Without prefixes every `*_info.txt` of `analysis_dir` is used; a prefix is the path of one recording without `_info.txt`.

## What is in a library

Per recording the tool takes `sprites_per_stratum` frames in each of four speed classes (rest below 4 mm/s, slow below
25, swimming below 60, fast), spread over the range of tail angles, where the fish and its eyes were tracked well and the
fish was not near a wall (within 35 mm of it). A sprite is a 100 x 60 pixel canvas with the ellipse centre at (64, 30) and the
head to the right: the contrast (frame - background) / background, 0 outside the fish. The plugin multiplies it into a frame
as `frame * (1 + contrast)`. The library of the 19 recordings of 2026-12-04 (450 sprites, 5,987 bouts) is 2.8 MB; libraries are
not in the repository. The file format is described at the top of `fish_sprites.cpp`.
