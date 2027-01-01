#requires -Version 7.0
<#
.SYNOPSIS
Builds an isolated test executable and runs the built-in SCARLET_SELFTEST.

.DESCRIPTION
Compiles the native C sources without replacing the release executable, runs the
six screenshot stages in an interactive Windows desktop session, then verifies
the exit code, log markers, and generated BMP files.

.PARAMETER GccPath
Optional path to gcc.exe. By default the script checks the build.ps1 default
location and then gcc on PATH.

.PARAMETER OutputDirectory
Directory for selftest.log and the BMP screenshots. It must not exist or must be
empty. By default a unique directory under the system temp folder is created.
#>
[CmdletBinding()]
param(
    [string]$GccPath = '',
    [string]$OutputDirectory = ''
)

$ErrorActionPreference = 'Stop'
$sourceDir = $PSScriptRoot

if (-not $GccPath) {
    $GccPath = 'D:\Program_Files\mingw64\bin\gcc.exe'
}
if (-not (Test-Path -LiteralPath $GccPath)) {
    $gccCommand = Get-Command gcc -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $gccCommand) {
        throw 'gcc not found. Pass -GccPath or add MinGW-w64 to PATH.'
    }
    $GccPath = $gccCommand.Source
}
$gcc = (Resolve-Path -LiteralPath $GccPath).Path
$windres = Join-Path (Split-Path -Parent $gcc) 'windres.exe'
if (-not (Test-Path -LiteralPath $windres)) {
    $windresCommand = Get-Command windres -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $windresCommand) {
        throw 'windres not found next to gcc and not available on PATH.'
    }
    $windres = $windresCommand.Source
}

if (-not $OutputDirectory) {
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $OutputDirectory = Join-Path ([IO.Path]::GetTempPath()) "click-bat-selftest-$stamp-$PID"
}
if (Test-Path -LiteralPath $OutputDirectory) {
    $outputItem = Get-Item -LiteralPath $OutputDirectory
    if (-not $outputItem.PSIsContainer) {
        throw "OutputDirectory is not a directory: $OutputDirectory"
    }
    $existing = Get-ChildItem -LiteralPath $OutputDirectory -Force | Select-Object -First 1
    if ($existing) {
        throw "OutputDirectory must be empty: $OutputDirectory"
    }
} else {
    New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
}
$outDir = (Resolve-Path -LiteralPath $OutputDirectory).Path
$logPath = Join-Path $outDir 'selftest.log'
$expectedShots = @(
    '01-idle.bmp',
    '02-left.bmp',
    '03-right.bmp',
    '04-aim.bmp',
    '05-spear.bmp',
    '06-left-again.bmp'
)

$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$runName = 'ScarletFateTray'
$hadAutostart = $false
$previousAutostart = $null
if (Test-Path -LiteralPath $runKey) {
    try {
        $previousAutostart = Get-ItemPropertyValue -LiteralPath $runKey -Name $runName -ErrorAction Stop
        $hadAutostart = $true
    } catch {
        $hadAutostart = $false
    }
}

$tag = "selftest-build-$PID-" + [Guid]::NewGuid().ToString('N').Substring(0, 8)
$objName = "$tag.o"
$exeName = "$tag.exe"
$objPath = Join-Path $sourceDir $objName
$testExe = Join-Path $sourceDir $exeName
$oldEnvironment = @{}
$envNames = @('SCARLET_SELFTEST', 'SCARLET_SHOT_DIR', 'SCARLET_LOG')
foreach ($name in $envNames) {
    $oldEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
}

try {
    Push-Location -LiteralPath $sourceDir
    try {
        & $windres 'icon.rc' '-O' 'coff' '-o' $objName
        if ($LASTEXITCODE -ne 0) {
            throw "windres failed with exit code $LASTEXITCODE"
        }
        & $gcc '-O3' '-finput-charset=UTF-8' '-fexec-charset=UTF-8' '-s' '-static' '-mwindows' `
            '-o' $exeName 'gfx.c' 'sprites.c' 'fx.c' 'main.c' $objName `
            '-lgdiplus' '-lgdi32' '-luser32' '-lshell32' '-ladvapi32' '-lole32' '-lwinmm'
        if ($LASTEXITCODE -ne 0) {
            throw "gcc failed with exit code $LASTEXITCODE"
        }
    } finally {
        Pop-Location
    }

    [Environment]::SetEnvironmentVariable('SCARLET_SELFTEST', '1', 'Process')
    [Environment]::SetEnvironmentVariable('SCARLET_SHOT_DIR', $outDir, 'Process')
    [Environment]::SetEnvironmentVariable('SCARLET_LOG', $logPath, 'Process')

    $process = Start-Process -FilePath $testExe -PassThru
    if (-not $process.WaitForExit(30000)) {
        try { $process.Kill($true) } catch { try { $process.Kill() } catch {} }
        throw 'selftest timed out after 30 seconds'
    }
    $process.WaitForExit()
    $exitCode = $process.ExitCode
} finally {
    foreach ($name in $envNames) {
        [Environment]::SetEnvironmentVariable($name, $oldEnvironment[$name], 'Process')
    }
    if (Test-Path -LiteralPath $runKey) {
        try {
            if ($hadAutostart) {
                Set-ItemProperty -LiteralPath $runKey -Name $runName -Value $previousAutostart
            } else {
                $currentAutostart = Get-ItemPropertyValue -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue
                $expectedAutostart = '"' + $testExe + '"'
                if ($null -ne $currentAutostart -and $currentAutostart -eq $expectedAutostart) {
                    Remove-ItemProperty -LiteralPath $runKey -Name $runName
                }
            }
        } catch {
            Write-Warning "Could not restore autostart entry: $($_.Exception.Message)"
        }
    }
    foreach ($path in @($testExe, $objPath)) {
        if (Test-Path -LiteralPath $path) {
            Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        }
    }
}

$failures = [System.Collections.Generic.List[string]]::new()
if ($exitCode -ne 0) {
    $failures.Add("exit code is $exitCode, expected 0")
}

$requiredLogLines = @(
    'app ready native',
    'hook ready',
    'selftest shot 01-idle',
    'selftest shot 02-left',
    'selftest shot 03-right',
    'selftest shot 04-aim',
    'selftest shot 05-spear',
    'selftest shot 06-left-again',
    'selftest done',
    'exit'
)
if (-not (Test-Path -LiteralPath $logPath)) {
    $failures.Add("missing log: $logPath")
} else {
    $logText = Get-Content -LiteralPath $logPath -Raw -Encoding UTF8
    foreach ($line in $requiredLogLines) {
        $pattern = '(?m)^' + [Regex]::Escape($line) + '\r?$'
        if ($logText -notmatch $pattern) {
            $failures.Add("missing log line: $line")
        }
    }
}
foreach ($name in $expectedShots) {
    $shotPath = Join-Path $outDir $name
    if (-not (Test-Path -LiteralPath $shotPath)) {
        $failures.Add("missing screenshot: $name")
    } elseif ((Get-Item -LiteralPath $shotPath).Length -le 54) {
        $failures.Add("empty screenshot: $name")
    }
}

if ($failures.Count -gt 0) {
    Write-Host 'SELFTEST FAILED'
    foreach ($failure in $failures) {
        Write-Host " - $failure"
    }
    Write-Host "Artifacts kept for debugging: $outDir"
    exit 1
}

Write-Host 'SELFTEST PASSED'
[pscustomobject]@{
    Result          = 'PASS'
    ExitCode        = $exitCode
    OutputDirectory = $outDir
    Log             = $logPath
    Screenshots     = ($expectedShots -join ', ')
} | Format-List
exit 0
