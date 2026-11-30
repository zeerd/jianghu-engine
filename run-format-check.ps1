# run-format-check.ps1 - zero-warning gate for project sources under /analyze
#
# Builds Release|x64 (jianghu + tests) with RunCodeAnalysis=true and fails on
# ANY code-analysis warning reported in project-owned sources: no diagnostic
# code list, no severity tiers - zero warnings is the requirement.
#
# Third-party trees (3rd\ vendored sources, packages\ NuGet headers) are not
# ours to fix: findings inside them are excluded from the gate and from its
# console output. The raw build log, unfiltered, lands in
# bin\format-check.result.txt.
#
# The log_message format/argument contract (src/util/Logger.h annotation) is
# one of the contracts this gate covers, not a separate list.
#
# Usage:
#   .\run-format-check.ps1             # jianghu + tests (CI scope)
#   .\run-format-check.ps1 -CoreOnly   # skip tests.vcxproj (faster local run)
#
# Full /analyze log: bin\format-check.result.txt (CI uploads it as an artifact).

param(
    [switch]$CoreOnly
)

$ErrorActionPreference = "Stop"
$RootDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $RootDir

# Find MSBuild (same locator as run-unit-tests.ps1)
$msbuildExe = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" 2>$null
if (-not $msbuildExe) {
    $msbuildExe = "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
}
if (-not (Test-Path $msbuildExe)) {
    Write-Error "MSBuild not found"
    exit 1
}

$projects = @("jianghu.vcxproj")
if (-not $CoreOnly) {
    $projects += "tests\unit\tests.vcxproj"
}

$resultFile = Join-Path $RootDir "bin\format-check.result.txt"
$allLog = New-Object System.Collections.Generic.List[string]

# Zero-warning gate: every ": warning " line counts the same, no code filtering.
# Third-party trees are excluded - not ours to fix, not reported here.
$warningPattern = ": warning "
$thirdPartyPattern = '\\3rd\\|\\packages\\'

$failed = $false
foreach ($proj in $projects) {
    Write-Host "=== $proj (Release|x64, /analyze) ===" -ForegroundColor Cyan
    $log = @(& $msbuildExe $proj /p:Configuration=Release /p:Platform=x64 /p:RunCodeAnalysis=true /nologo /verbosity:minimal 2>&1 | ForEach-Object { "$_" })
    $allLog += $log

    if ($LASTEXITCODE -ne 0) {
        Write-Host "BUILD FAILED: $proj (exit=$LASTEXITCODE)" -ForegroundColor Red
        $failed = $true
    }

    $warnings = @($log | Select-String -Pattern $warningPattern)
    $inProject = @($warnings | Where-Object { $_.Line -notmatch $thirdPartyPattern })

    if ($inProject.Count -gt 0) {
        Write-Host "warnings: $($inProject.Count)" -ForegroundColor Red
        $inProject | ForEach-Object { Write-Host "  $($_.Line.Trim())" -ForegroundColor Red }
        $failed = $true
    } else {
        Write-Host "warnings: 0"
    }
}

$dir = Split-Path -Parent $resultFile
if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
[IO.File]::WriteAllText($resultFile, (($allLog -join [char]10) + [char]10), (New-Object Text.UTF8Encoding($false)))

if ($failed) {
    Write-Host "ZERO-WARNING CHECK FAILED - see $resultFile" -ForegroundColor Red
    exit 1
}
Write-Host "zero-warning check passed (log: $resultFile)" -ForegroundColor Green
exit 0
