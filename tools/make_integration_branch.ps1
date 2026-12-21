<#
.SYNOPSIS
    Builds an integration branch: origin/trackfly plus all the open feature and fix branches, in the order
    and with the conflict resolutions the lab computer used (see doc/dev/integration_branch.md).

.DESCRIPTION
    The lab computer ran a branch (main-2W353-20261204) that was trackfly with these branches merged into it. That
    branch is not pushed. This script makes the same thing on any computer from the pushed branches:

      1. creates -Branch from -Base (default origin/trackfly), which must not exist yet;
      2. merges the branches in -Branches, in this order (one that is not on origin is skipped with a warning);
      3. resolves the conflicts that are known:
           - README.md, doc/intro.md, doc/basic_usage.md, .gitignore: every branch adds a line or a section at the same
             place; both sides are kept (git's "union" merge, set up temporarily in .git/info/attributes);
           - src/gui/camera_window.cpp when merging fix/build-warnings: the side that is already in the
             branch is kept in the two conflicting places, and the three "QString().sprintf(" of the status
             message become "QString::asprintf(" (what fix/build-warnings does elsewhere in the file);
         any other conflict stops the script with the merge in progress, for you to resolve and finish
         with "git commit", then run the script again with -Continue to merge the rest;
      4. puts the blank line back before "#### avi with the MJPG codec" in doc/basic_usage.md, which the
         union merge of two branches leaves out.

    It does not push anything.

.PARAMETER Branch
    Name of the branch to make. Default main-integration.

.PARAMETER Base
    What to start from. Default origin/trackfly.

.PARAMETER Branches
    Branches of origin to merge, in order. The default is the list of the lab computer, plus the simulated fish
    and the fish behaviour analysis tools.

.PARAMETER Continue
    Go on with an integration branch that stopped at a conflict you resolved and committed: the
    branches already merged into -Branch are skipped.

.EXAMPLE
    git fetch origin
    .\tools\make_integration_branch.ps1
#>
[CmdletBinding()]
param(
    [string]$Branch = "main-integration",
    [string]$Base = "origin/trackfly",
    [string[]]$Branches = @(
        "fix/dialog-scaling",
        "fix/flytrack-large-images",
        "fix/ufmf-histogram-large-images",
        "feature/fishtrack-plugin",
        "feature/video-writer-performance",
        "fix/thread-affinity-64-cpus",
        "fix/struct-forward-declarations",
        "fix/build-warnings",
        "fix/clearer-connect-error",
        "feature/arena-camera-backend",
        "feature/fishtrack-simulated-fish",
        "feature/fish-behavior-analysis"
    ),
    [switch]$Continue
)

$ErrorActionPreference = "Stop"
function Invoke-Git { & git @args; if ($LASTEXITCODE -ne 0) { throw "git $($args -join ' ') failed" } }


$latin1 = [System.Text.Encoding]::GetEncoding(28591) # bytes in, bytes out: keeps the line endings and any odd characters

# the merge drivers for the files every branch adds to
$gitCommon = (& git rev-parse --git-common-dir).Trim()
$attributesFile = Join-Path $gitCommon "info\attributes"
New-Item -ItemType Directory -Force (Split-Path $attributesFile) | Out-Null
$attributesBefore = if (Test-Path $attributesFile) { [System.IO.File]::ReadAllBytes($attributesFile) } else { $null }
$union = "README.md merge=union`ndoc/intro.md merge=union`ndoc/basic_usage.md merge=union`n.gitignore merge=union`n"

try {
    if ((& git status --porcelain).Length -gt 0) { throw "the working tree is not clean" }
    if ($Continue) {
        if ((& git rev-parse --abbrev-ref HEAD).Trim() -ne $Branch) { Invoke-Git switch $Branch }
    }
    else {
        Invoke-Git fetch origin
        if ((& git branch --list $Branch).Length -gt 0) { throw "branch $Branch exists already (use -Continue, or -Branch with another name)" }
        Invoke-Git switch -c $Branch $Base
    }
    [System.IO.File]::AppendAllText($attributesFile, $union)

    foreach ($name in $Branches) {
        $ref = "origin/$name"
        & git rev-parse --verify --quiet $ref | Out-Null
        if ($LASTEXITCODE -ne 0) { Write-Warning "$ref does not exist, skipped"; continue }
        & git merge-base --is-ancestor $ref HEAD
        if ($LASTEXITCODE -eq 0) { Write-Host "already merged: $name"; continue }
        Write-Host "merging $name"
        & git merge --no-edit -q $ref 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) { continue }

        $conflicts = @(& git diff --name-only --diff-filter=U)
        if ($name -eq "fix/build-warnings" -and $conflicts.Count -eq 1 -and $conflicts[0] -eq "src/gui/camera_window.cpp") {
            $file = "src/gui/camera_window.cpp"
            $text = $latin1.GetString([System.IO.File]::ReadAllBytes($file))
            # keep the side that was in the branch before, in each conflict
            $text = [regex]::Replace($text, "(?s)<<<<<<< [^\r\n]*\r?\n(.*?)=======\r?\n.*?>>>>>>> [^\r\n]*\r?\n", '$1')
            $text = $text.Replace('QString().sprintf(', 'QString::asprintf(')
            [System.IO.File]::WriteAllBytes($file, $latin1.GetBytes($text))
            Invoke-Git add $file
            Invoke-Git commit --no-edit -q
            Write-Host "  resolved the conflict in $file as the lab computer did"
            continue
        }
        Write-Host ""
        Write-Host "Conflict merging $name in: $($conflicts -join ', ')" -ForegroundColor Yellow
        Write-Host "Resolve it, 'git add' the files, 'git commit', then run this script again with -Continue -Branch $Branch" -ForegroundColor Yellow
        exit 2
    }

    # the blank line the union merge of the ufmf note and the avi section leaves out
    $usage = "doc/basic_usage.md"
    if (Test-Path $usage) {
        $text = $latin1.GetString([System.IO.File]::ReadAllBytes($usage))
        $fixed = [regex]::Replace($text, "([^\r\n])(\r?\n)(#### avi with the MJPG codec)", '$1$2$2$3')
        if ($fixed -ne $text) {
            [System.IO.File]::WriteAllBytes($usage, $latin1.GetBytes($fixed))
            Invoke-Git add $usage
            Invoke-Git commit -q -m "docs: blank line between two merged sections of basic_usage.md"
            Write-Host "added the blank line before '#### avi with the MJPG codec' in $usage"
        }
    }
    Write-Host ""
    Write-Host "Done: branch $Branch" -ForegroundColor Green
    & git log --oneline -1
}
finally {
    if ($null -ne $attributesBefore) { [System.IO.File]::WriteAllBytes($attributesFile, $attributesBefore) }
    elseif (Test-Path $attributesFile) { Remove-Item $attributesFile }
}
