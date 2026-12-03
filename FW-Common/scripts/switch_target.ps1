<#
.SYNOPSIS
    Switch ESP-IDF build target between esp32 and esp32s3 cleanly.

.DESCRIPTION
    Removes stale sdkconfig in FW-ESP so ESP-IDF regenerates configuration from
    sdkconfig.defaults and sdkconfig.defaults.<Target>, then runs `idf.py set-target <Target>`.

.PARAMETER Target
    Target chip: "esp32" or "esp32s3".

.EXAMPLE
    .\FW-Common\scripts\switch_target.ps1 esp32

.EXAMPLE
    .\FW-Common\scripts\switch_target.ps1 esp32s3
#>

param(
    [Parameter(Position = 0, Mandatory = $true)]
    [ValidateSet("esp32", "esp32s3")]
    [string]$Target
)

$fwEspDir = Resolve-Path (Join-Path $PSScriptRoot "..\..\FW-ESP")
Push-Location $fwEspDir
try {
    if (Test-Path "sdkconfig") {
        Remove-Item "sdkconfig" -Force
    }
    if (Test-Path "sdkconfig.old") {
        Remove-Item "sdkconfig.old" -Force
    }

    & idf.py set-target $Target
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
