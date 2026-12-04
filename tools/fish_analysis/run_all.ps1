# Runs fish_measure over all ufmf recordings of a folder from a given time on, a few at a time.
#
#   .\run_all.ps1 -Videos C:\Users\labadmin\Videos -Since 2026_12_04_time_15_00_00 `
#       -Config C:\Users\labadmin\Desktop\fish_config_12.json -SensorBackground C:\Users\labadmin\Desktop\fish11.png `
#       -Out D:\flanionellaVR\fish_analysis_out
param(
    [string]$Videos = "C:\Users\labadmin\Videos",
    [string]$Since = "2026_12_04_time_15_00_00",
    [string]$Until = "2026_12_04_time_23_59_59",
    [string]$Config = "C:\Users\labadmin\Desktop\fish_config_12.json",
    [string]$SensorBackground = "C:\Users\labadmin\Desktop\fish11.png",
    [string]$Out = "D:\flanionellaVR\fish_analysis_out",
    [string]$OpenCvBin = "D:\flanionellaVR\opencv\build\x64\vc16\bin",
    [int]$Parallel = 4
)
$env:PATH = "$OpenCvBin;$env:PATH"
$exe = Join-Path $PSScriptRoot "build\Release\fish_measure.exe"
New-Item -ItemType Directory -Force $Out | Out-Null
$files = Get-ChildItem $Videos -Filter "bias_video_cam_*.ufmf" | Where-Object {
    $_.Name -match 'date_(\d{4}_\d\d_\d\d_time_\d\d_\d\d_\d\d)' -and $Matches[1] -ge $Since -and $Matches[1] -le $Until
} | Sort-Object Length -Descending
$jobs = @()
foreach ($f in $files) {
    $null = $f.Name -match 'time_(\d\d_\d\d_\d\d)'
    $prefix = Join-Path $Out $Matches[1]
    if (Test-Path "$prefix`_frames.csv") { Write-Output "skip $($f.Name) (done)"; continue }
    while (($jobs | Where-Object { $_.State -eq 'Running' }).Count -ge $Parallel) { Start-Sleep -Seconds 5 }
    Write-Output "start $($f.Name)"
    $jobs += Start-Job -ScriptBlock {
        param($exe, $video, $config, $bg, $prefix, $path)
        $env:PATH = $path
        & $exe $video $config $bg "$prefix.part" *> "$prefix`_log.txt"
        foreach ($s in "_frames.csv", "_info.txt", "_qc.jpg", "_background.png") {
            if (Test-Path "$prefix.part$s") { Move-Item -Force "$prefix.part$s" "$prefix$s" }
        }
    } -ArgumentList $exe, $f.FullName, $Config, $SensorBackground, $prefix, $env:PATH
}
$jobs | Wait-Job | Out-Null
Write-Output "all done"
