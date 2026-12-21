# The integration branch of the lab computer

The lab computer (fish tracking, LUCID Atlas ATV204S-M) did not run `trackfly` but a branch made of `trackfly` and all the
feature and fix branches that were not merged yet (it was called `main-2W353-20261204`). That branch is not pushed and
nothing in it is unique: every change is in one of the branches below. This page and `tools/make_integration_branch.ps1`
make the same branch again on any computer.

```powershell
git clone https://github.com/flanionellaVR/BIAS.git      # or: git fetch origin
cd BIAS
git show origin/chore/integration-branch-recipe:tools/make_integration_branch.ps1 > $env:TEMP\make_integration_branch.ps1
powershell -ExecutionPolicy Bypass -File $env:TEMP\make_integration_branch.ps1 -Branch main-integration
```

(Once this branch is merged, the script is `tools\make_integration_branch.ps1` in `trackfly`.)

The script needs a clean working tree and only reads `origin/*`: it creates the branch from `origin/trackfly` (the default branch)
and does not push.

## What is merged, in this order

| Branch | PR | What |
|---|---|---|
| `fix/dialog-scaling` | #51 | Settings dialogs on scaled displays |
| `fix/flytrack-large-images` | #50 | FlyTrack crash on stop, memory and dialog layout with large images |
| `fix/ufmf-histogram-large-images` | #49 | ufmf background histogram, 32 bit overflow |
| `feature/fishtrack-plugin` | #55 | Fish Track plugin (with the side panel and the colour camera fix) |
| `feature/video-writer-performance` | #53 | Multithreaded MJPG avi writer |
| `fix/thread-affinity-64-cpus` | #48 | Grabber thread affinity |
| `fix/struct-forward-declarations` | #46 | struct forward declarations |
| `fix/build-warnings` | #47 | MSVC warnings |
| `fix/clearer-connect-error` | #52 | Plain-words connection errors |
| `feature/arena-camera-backend` | #54 | LUCID Arena SDK backend, start without a camera SDK |
| `feature/fishtrack-simulated-fish` | #59 | Fish Track simulated fish (Mouse follow, Simulate), `tools/fish_sprites` |
| `feature/fish-behavior-analysis` | none | Offline fish tracking and behaviour analysis tools (`tools/fish_analysis`), the analysis of issue #56 |

`feature/arena-backend` (#42, the first Arena version) is not in it: `feature/arena-camera-backend` replaced it.

## Conflicts and how they are resolved

- `README.md`, `doc/intro.md`, `doc/basic_usage.md`, `.gitignore`: each branch adds a line or a section at the same place.
  Both sides are kept (union merge). The union merge of the ufmf note and the avi section of `basic_usage.md` leaves out a blank
  line before `#### avi with the MJPG codec`, which the script puts back.
- `src/gui/camera_window.cpp`, merging `fix/build-warnings` after `feature/fishtrack-plugin`: two places. The side that is already
  in the branch is kept (the status message with the frame count, and `drawPluginZoom`), and the three `QString().sprintf(`
  of the status message become `QString::asprintf(`.

Any other conflict stops the script; resolve it, `git commit`, and run the script again with `-Continue -Branch <name>`.

## Check

The result differs from the lab computer's tree only in what `trackfly` got after it (`CONTRIBUTING.md`, the OpenCV and
Spinnaker DLL copy step, the Spinnaker acquisition fix), in the order of list entries in `README.md` and `doc/intro.md`, and in the
analysis tools. No source file differs otherwise.

## Not in git

Needed for the fish work, copy them from the lab computer (`C:\Users\labadmin\Desktop`, `D:\flanionellaVR`):

- BIAS configurations with the plugin settings of the experiments: `fish_config*.json`, `fishtrack_larva_config.json`, and the
  sensor backgrounds `fish*.png` (and their `_upd` videos).
- The `.ufmf` recordings (`C:\Users\labadmin\Videos`) and the per-frame tracking tables of the analysis
  (`D:\flanionellaVR\fish_analysis_out2`, 19 recordings of 2026-12-04, 256 MB). The sprite library made from them is
  `D:\flanionellaVR\fish_sprites\fish_sprites.bin`; an example for one recording is `Desktop\fish-track-examples`.
- Build dependencies: Qt 5.15.2 `C:\Qt\5.15.2\msvc2019_64`, OpenCV 4.14 `D:\flanionellaVR\opencv\build`, the LUCID Arena SDK
  1.0.85.12. Configure with `-Dwith_arena=ON -Dwith_spin=OFF` (the defaults are Spinnaker).
- Windows Firewall asks once for every new path of `test_gui.exe` that receives the camera stream.
