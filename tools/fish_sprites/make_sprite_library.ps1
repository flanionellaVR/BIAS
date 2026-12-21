<#
.SYNOPSIS
    From fish recordings (.ufmf) to the sprite library of the simulated fish of the FishTrack plugin.

.DESCRIPTION
    The simulated fish ("Mouse follow" and "Simulate" in the plugin panel) is made of recorded fish.
    This script does everything between the recordings and the library file, in four steps:

      1. TRACK     fish_measure tracks the fish in every recording again with the code of the plugin
                   (src/plugin/fishtrack/fish_tracker.cpp) and the plugin settings of a BIAS configuration.
                   Per recording it writes into -Out:
                     <hh_mm_ss>_frames.csv      the tracking file: one row per frame (position, heading, tail
                                                angle, 15 midline segments, eyes, ...)
                     <hh_mm_ss>_info.txt        video path, size, pixel size, crop offset, ROI, tank walls
                     <hh_mm_ss>_background.png  the median background of the recording
                     <hh_mm_ss>_qc.jpg          a check image: look at it to see the fish was tracked
                   This is the slow step (minutes per recording). Recordings that already have a
                   _frames.csv in -Out are skipped (use -Force to track them again).
      2. BOUTS     fish_behavior finds the swim bouts in the tracking files and writes bouts.csv
                   (duration, distance, turn, rest to the next bout, ...) into <Out>\behavior. The
                   simulation draws its bouts from this table. Skipped if -Bouts names a file.
      3. SPRITES   fish_sprites cuts the fish out of frames of the recordings (rest, slow, swimming and
                   fast frames, spread over the tail angles) and writes the library -Library with
                   the sprites and the bouts.
      4. CHECK     the number of sprites and bouts is printed. To look at the sprites:
                   python tools\fish_sprites\preview_sprites.py <library> <montage.png>

    The tools are built if their .exe is missing: fish_measure and fish_behavior from tools\fish_analysis
    (-AnalysisTools; in the branch feature/fish-behavior-analysis), fish_sprites from this folder. OpenCV (-OpenCvDir)
    is the only dependency.

    Then put the library next to test_gui.exe as fish_sprites.bin, or set its path in the plugin settings
    ("Fish sprites"), and choose "Mouse follow" or "Simulate" in the panel next to the plugin preview.

.PARAMETER Recordings
    The .ufmf files to use. Without it, the recordings of -Videos between -Since and -Until.

.PARAMETER Videos
    Folder with bias_video_cam_*_date_<yyyy_MM_dd>_time_<hh_mm_ss>_*.ufmf files.

.PARAMETER Since
    First recording to use, as in the file name: 2026_12_04_time_15_00_00 (default: all).

.PARAMETER Until
    Last recording to use, in the same form (default: all).

.PARAMETER Out
    Folder for the tracking files and the check images (created). Use one folder per set of recordings:
    the library is made of all recordings tracked into it that are selected here.

.PARAMETER Library
    The library file to write. Default: <Out>\fish_sprites.bin.

.PARAMETER Config
    A BIAS configuration file (File > Save Configuration) with the plugin settings the fish was tracked
    with: ROI, thresholds, origin points.

.PARAMETER SensorBackground
    Background image of the whole sensor that the plugin used. It is matched with the background of each
    recording to place the ROI and the tank in the recording.

.PARAMETER SpritesPerStratum
    Sprites per recording in each of the four speed classes (default 7: about 28 per recording). Use more
    (40) for a library made of one or two recordings.

.PARAMETER Bouts
    A bouts.csv to use instead of making one (step 2), for example from tools\fish_analysis\python.

.PARAMETER Parallel
    Recordings tracked at the same time (default 4; each needs a few GB of memory for large videos).

.PARAMETER Force
    Track the recordings again even if their _frames.csv exists.

.EXAMPLE
    # All recordings of 2026-12-04 from 15:00: tracking files and library in D:\flanionellaVR\fish_analysis_out
    .\make_sprite_library.ps1 -Out D:\flanionellaVR\fish_analysis_out -Since 2026_12_04_time_15_00_00 -Until 2026_12_04_time_23_59_59

.EXAMPLE
    # One recording, many sprites from it
    .\make_sprite_library.ps1 -Out D:\fish\one -SpritesPerStratum 40 `
        -Recordings C:\Users\labadmin\Videos\bias_video_cam_0_date_2026_12_04_time_17_15_47_v001.ufmf
#>
[CmdletBinding()]
param(
    [string[]]$Recordings,
    [string]$Videos = "C:\Users\labadmin\Videos",
    [string]$Since = "",
    [string]$Until = "",
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$Library = "",
    [string]$Config = "C:\Users\labadmin\Desktop\fish_config_12.json",
    [string]$SensorBackground = "C:\Users\labadmin\Desktop\fish11.png",
    [string]$AnalysisTools = "D:\flanionellaVR\BIAS-wt-analysis\tools\fish_analysis",
    [string]$OpenCvDir = "D:\flanionellaVR\opencv\build",
    [int]$SpritesPerStratum = 7,
    [string]$Bouts = "",
    [int]$Parallel = 4,
    [switch]$Force
)

$ErrorActionPreference = "Stop"
$opencvBin = Join-Path $OpenCvDir "x64\vc16\bin"
$env:PATH = "$opencvBin;$env:PATH"
if (-not $Library) { $Library = Join-Path $Out "fish_sprites.bin" }

function Fail($message) { Write-Error $message; exit 1 }
function Step($text) { Write-Host ""; Write-Host "== $text" -ForegroundColor Cyan }

# the tools, built if needed
function Get-Tool($sourceDir, $name) {
    $exe = Join-Path $sourceDir "build\Release\$name.exe"
    if (-not (Test-Path $exe)) {
        Write-Host "building $name in $sourceDir"
        cmake -S $sourceDir -B (Join-Path $sourceDir "build") "-DOpenCV_DIR=$OpenCvDir" | Out-Host
        if ($LASTEXITCODE -ne 0) { Fail "cmake failed for $sourceDir" }
        cmake --build (Join-Path $sourceDir "build") --config Release | Out-Host
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $exe)) { Fail "build failed for $name" }
    }
    return $exe
}

foreach ($file in @($Config, $SensorBackground)) {
    if (-not (Test-Path $file)) { Fail "not found: $file" }
}
if (-not (Test-Path (Join-Path $AnalysisTools "fish_measure.cpp"))) {
    Fail "fish_measure.cpp not found in -AnalysisTools $AnalysisTools (it is in the branch feature/fish-behavior-analysis)"
}
$measure = Get-Tool $AnalysisTools "fish_measure"
$behavior = Get-Tool $AnalysisTools "fish_behavior"
$sprites = Get-Tool $PSScriptRoot "fish_sprites"
New-Item -ItemType Directory -Force $Out | Out-Null

# the recordings and their prefixes: <Out>\<hh_mm_ss>
Step "Recordings"
if ($Recordings) {
    $files = $Recordings | ForEach-Object { Get-Item $_ }
}
else {
    $files = Get-ChildItem $Videos -Filter "bias_video_cam_*.ufmf" | Where-Object {
        $_.Name -match 'date_(\d{4}_\d\d_\d\d_time_\d\d_\d\d_\d\d)' -and
        (-not $Since -or $Matches[1] -ge $Since) -and (-not $Until -or $Matches[1] -le $Until)
    }
}
$files = @($files | Sort-Object Name)
if ($files.Count -eq 0) { Fail "no recordings selected" }
$items = @()
foreach ($f in $files) {
    if ($f.Name -notmatch 'time_(\d\d_\d\d_\d\d)') { Fail "cannot read the time from the file name $($f.Name)" }
    $items += [pscustomobject]@{ File = $f; Prefix = Join-Path $Out $Matches[1] }
}
$dups = $items | Group-Object Prefix | Where-Object { $_.Count -gt 1 }
if ($dups) { Fail "two recordings with the same time of day ($($dups[0].Name)); select them separately into different -Out folders" }
$items | ForEach-Object { Write-Host ("{0,-70} {1,8:N0} MB" -f $_.File.Name, ($_.File.Length / 1MB)) }

# 1. tracking
Step "1. Tracking (fish_measure)"
$jobs = @()
foreach ($item in $items) {
    $done = Test-Path "$($item.Prefix)_frames.csv"
    if ($done -and -not $Force) { Write-Host "skip $($item.File.Name) (tracked already)"; continue }
    while (($jobs | Where-Object { $_.State -eq 'Running' }).Count -ge $Parallel) { Start-Sleep -Seconds 5 }
    Write-Host "start $($item.File.Name)"
    $jobs += Start-Job -ScriptBlock {
        param($exe, $video, $config, $bg, $prefix, $path)
        $env:PATH = $path
        & $exe $video $config $bg "$prefix.part" *> "$($prefix)_log.txt"
        foreach ($s in "_frames.csv", "_info.txt", "_qc.jpg", "_background.png") {
            if (Test-Path "$prefix.part$s") { Move-Item -Force "$prefix.part$s" "$prefix$s" }
        }
    } -ArgumentList $measure, $item.File.FullName, $Config, $SensorBackground, $item.Prefix, $env:PATH
}
if ($jobs.Count -gt 0) { $jobs | Wait-Job | Out-Null; $jobs | Remove-Job }
foreach ($item in $items) {
    if (-not (Test-Path "$($item.Prefix)_frames.csv")) { Fail "tracking failed for $($item.File.Name), see $($item.Prefix)_log.txt" }
    Write-Host ("tracked: {0}  ({1} rows)" -f (Split-Path $item.Prefix -Leaf), ((Get-Content "$($item.Prefix)_frames.csv" | Measure-Object -Line).Lines - 1))
}

# 2. bouts
if ($Bouts) {
    if (-not (Test-Path $Bouts)) { Fail "not found: $Bouts" }
    $boutsFile = $Bouts
    Step "2. Bouts: using $boutsFile"
}
else {
    Step "2. Bouts (fish_behavior)"
    $behaviorDir = Join-Path $Out "behavior"
    New-Item -ItemType Directory -Force $behaviorDir | Out-Null
    & $behavior $behaviorDir ($items | ForEach-Object { $_.Prefix }) | Out-Host
    $boutsFile = Join-Path $behaviorDir "bouts.csv"
    if (-not (Test-Path $boutsFile)) { Fail "fish_behavior wrote no bouts.csv (recordings too short, or the fish was found in less than half of the frames)" }
    Write-Host ("bouts: {0}" -f ((Get-Content $boutsFile | Measure-Object -Line).Lines - 1))
}

# 3. sprites
Step "3. Sprites (fish_sprites)"
$libDir = Split-Path -Parent ([System.IO.Path]::GetFullPath($Library))
New-Item -ItemType Directory -Force $libDir | Out-Null
& $sprites $Library $boutsFile $Out $SpritesPerStratum ($items | ForEach-Object { $_.Prefix }) | Out-Host
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $Library)) { Fail "fish_sprites failed" }

Step "Done"
Write-Host "library:        $Library"
Write-Host "tracking files: $Out\*_frames.csv (with _info.txt, _background.png, _qc.jpg)"
Write-Host "bouts:          $boutsFile"
Write-Host "next:           copy the library next to test_gui.exe as fish_sprites.bin, or set it in the plugin settings (Fish sprites)"
