# ==============================================================================
# FW-STM Helper Script (Windows PowerShell)
# Usage:
#   .\fw-stm.ps1 build         Configure and build STM32F103 firmware
#   .\fw-stm.ps1 flash         Flash firmware to STM32F103 via ST-Link
#   .\fw-stm.ps1 build flash   Build then flash in one step
#   .\fw-stm.ps1 clean         Remove build directory
# ==============================================================================

param(
    [Parameter(Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$Commands
)

$ErrorActionPreference = "Stop"
$ScriptDir     = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir      = Join-Path $ScriptDir "build"
$BinFile       = Join-Path $BuildDir "ZonalECU_FWv2_STM.bin"
$FlashBaseAddr = "0x08000000"
$SwdFreqKhz    = "400"

function Show-InstallHint {
    param([string]$ToolName)
    Write-Host "[ERROR] Missing required tool/component: '$ToolName'!" -ForegroundColor Red
    switch ($ToolName) {
        "arm-none-eabi-gcc" {
            Write-Host "  Install Arm GNU Toolchain:" -ForegroundColor Yellow
            Write-Host "    winget : winget install Arm.GnuArmEmbeddedToolchain"
            Write-Host "    choco  : choco install gcc-arm-embedded"
        }
        "cmake" {
            Write-Host "  Install CMake:" -ForegroundColor Yellow
            Write-Host "    winget : winget install Kitware.CMake"
            Write-Host "    choco  : choco install cmake"
        }
        "ninja" {
            Write-Host "  Install Ninja (or MinGW Make):" -ForegroundColor Yellow
            Write-Host "    winget : winget install Ninja-build.Ninja"
            Write-Host "    choco  : choco install ninja"
        }
        "st-flash" {
            Write-Host "  Install ST-Link CLI (stlink) or STM32CubeProgrammer:" -ForegroundColor Yellow
            Write-Host "    choco  : choco install stlink"
            Write-Host "    manual : https://github.com/stlink-org/stlink/releases"
        }
    }
}

function Assert-Tools {
    param([string[]]$Tools)
    $missing = $false
    foreach ($t in $Tools) {
        if (-not (Get-Command $t -ErrorAction SilentlyContinue)) {
            Show-InstallHint -ToolName $t
            $missing = $true
        }
    }
    if ($missing) {
        Write-Host "[ABORT] Please install the missing component(s) above and reopen PowerShell." -ForegroundColor Red
        exit 1
    }
}

function Invoke-Build {
    $genArgs = @()
    $needTools = @("arm-none-eabi-gcc", "cmake")
    if (Get-Command "ninja" -ErrorAction SilentlyContinue) {
        $genArgs = @("-G", "Ninja")
    } elseif (Get-Command "mingw32-make" -ErrorAction SilentlyContinue) {
        $genArgs = @("-G", "MinGW Makefiles")
    } elseif (Get-Command "make" -ErrorAction SilentlyContinue) {
        $genArgs = @("-G", "Unix Makefiles")
    } else {
        $needTools += "ninja"
    }

    Assert-Tools -Tools $needTools
    Write-Host "[BUILD] Configuring and building FW-STM..." -ForegroundColor Cyan
    & cmake -S $ScriptDir -B $BuildDir @genArgs "-DCMAKE_TOOLCHAIN_FILE=$ScriptDir\arm-toolchain.cmake"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & cmake --build $BuildDir
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "[OK] Build succeeded: $BinFile" -ForegroundColor Green
}

function Invoke-Flash {
    Assert-Tools -Tools @("st-flash")
    if (-not (Test-Path $BinFile)) {
        Write-Host "[INFO] Firmware binary not found. Building first..." -ForegroundColor Yellow
        Invoke-Build
    }
    Write-Host "[FLASH] Writing $BinFile @ $FlashBaseAddr (SWD $SwdFreqKhz kHz)..." -ForegroundColor Cyan
    & st-flash "--freq=$SwdFreqKhz" --reset write $BinFile $FlashBaseAddr
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "[OK] Flash verified!" -ForegroundColor Green
}

function Invoke-Clean {
    if (Test-Path $BuildDir) {
        Remove-Item -Recurse -Force $BuildDir
        Write-Host "[OK] Cleaned $BuildDir" -ForegroundColor Green
    } else {
        Write-Host "[INFO] Nothing to clean ($BuildDir does not exist)." -ForegroundColor Yellow
    }
}

function Show-Usage {
    Write-Host "Usage: .\fw-stm.ps1 <command> [command...]"
    Write-Host "Commands:"
    Write-Host "  build   Configure and build STM32F103 firmware"
    Write-Host "  flash   Flash firmware via ST-Link (builds first if missing)"
    Write-Host "  clean   Remove FW-STM\build directory"
    Write-Host "  help    Show this help message"
}

if (-not $Commands -or $Commands.Count -eq 0) {
    Show-Usage
    exit 1
}

foreach ($cmd in $Commands) {
    switch ($cmd.ToLower()) {
        "build" { Invoke-Build }
        "flash" { Invoke-Flash }
        "clean" { Invoke-Clean }
        { $_ -in @("-h", "--help", "help") } { Show-Usage }
        default {
            Write-Host "[ERROR] Unknown command: '$cmd'" -ForegroundColor Red
            Show-Usage
            exit 1
        }
    }
}
