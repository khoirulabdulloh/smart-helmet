# =============================================================================
#  Copies the Safety Helmet app into Waveshare's factory firmware source and
#  applies the small edits to main.cpp / CMakeLists.txt. Safe to run repeatedly.
#
#  ESP-IDF cannot build from paths with spaces, so the Waveshare tree lives in
#  C:\Espressif\work\amoled18 (see HANDOFF.md section 6.3). This project folder
#  stays the source of truth: edit files here, then run this script.
#
#  Usage (PowerShell):  .\tools\sync-wrist-app.ps1 [-Build]
# =============================================================================
param(
    [string]$WaveshareRoot = "C:\Espressif\work\amoled18\firmware\brookesia",
    [string]$BuildDir = "C:\Espressif\work\build-v2",
    [switch]$Build,
    # Factory apps removed from the launcher (kept: Settings, Clock, Safety Helmet).
    # Pass -RemoveApps @() to keep every factory app.
    [string[]]$RemoveApps = @("Calculator", "Draw", "Gravitysphere", "SpecAnalyzer", "Music",
                              "Gallery", "Video", "Recorder", "Xiaozhi")
)
$ErrorActionPreference = "Stop"

$appRoot  = Split-Path -Parent $PSScriptRoot                     # firmware/wrist-app
$repoFw   = Split-Path -Parent $appRoot                          # firmware
$compSrc  = Join-Path $appRoot "components\SafetyHelmet"
$protoSrc = Join-Path $repoFw "helmet\protocol.h"
$protoDst = Join-Path $compSrc "ssh_protocol.h"

if (-not (Test-Path $WaveshareRoot)) { throw "Waveshare source not found at $WaveshareRoot (see HANDOFF.md 6.3)" }

# 1) Shared protocol header must be identical to the helmet's
Copy-Item $protoSrc $protoDst -Force
Write-Host "protocol.h copied into the app"

# 2) Mirror the component into the Waveshare tree
$compDst = Join-Path $WaveshareRoot "components\SafetyHelmet"
if (Test-Path $compDst) { Remove-Item $compDst -Recurse -Force }
Copy-Item $compSrc $compDst -Recurse
Write-Host "Component copied to $compDst"

# 3) main.cpp: include, install the app, start overlay + service (marker-guarded)
$mainCpp = Join-Path $WaveshareRoot "main\main.cpp"
$src = Get-Content $mainCpp -Raw
if ($src -notmatch "SMART-SAFETY-HELMET") {
    $nl = "`n"
    # (a) includes
    $incPattern = '#include "XiaozhiApp\.hpp"'
    if ($src -notmatch $incPattern) { throw "main.cpp layout changed: XiaozhiApp include not found" }
    $src = [regex]::Replace($src, $incPattern,
        '#include "XiaozhiApp.hpp"' + $nl + '// SMART-SAFETY-HELMET: app, background service and alarm overlay' + $nl +
        '#include "SafetyHelmet.hpp"' + $nl + '#include "ssh_service.hpp"' + $nl + '#include "ssh_ui_common.hpp"', 1)
    # (b) install the app right after Xiaozhi, then create the overlay
    $instPattern = '(install_app\(phone, apps::XiaozhiApp::requestInstance\(\), "Xiaozhi"\), "Install Xiaozhi failed"\s*\r?\n\s*\);)'
    if ($src -notmatch $instPattern) { throw "main.cpp layout changed: Xiaozhi install line not found" }
    $install = $nl + $nl +
        '        // SMART-SAFETY-HELMET: launcher icon + system-wide alarm overlay (above every app)' + $nl +
        '        ESP_UTILS_CHECK_FALSE_EXIT(' + $nl +
        '            install_app(phone, apps::SafetyHelmet::requestInstance(), "Safety Helmet"),' + $nl +
        '            "Install Safety Helmet failed"' + $nl +
        '        );' + $nl +
        '        ssh::overlayInit();'
    $src = [regex]::Replace($src, $instPattern, { param($m) $m.Groups[1].Value + $install }, 1)
    # (c) start the background service just before "ready"
    $readyPattern = '(\n\s*ESP_UTILS_LOGI\("Brookesia firmware is ready"\);)'
    if ($src -notmatch $readyPattern) { throw "main.cpp layout changed: ready log line not found" }
    $service = $nl + '    // SMART-SAFETY-HELMET: background service (vitals, helmet link, Wi-Fi sharing)' + $nl +
        '    const esp_err_t ssh_result = ssh::start();' + $nl +
        '    if (ssh_result != ESP_OK) {' + $nl +
        '        ESP_UTILS_LOGW("Safety Helmet service failed: %s", esp_err_to_name(ssh_result));' + $nl +
        '    }' + $nl
    $src = [regex]::Replace($src, $readyPattern, { param($m) $service + $m.Groups[1].Value }, 1)
    [System.IO.File]::WriteAllText($mainCpp, $src, (New-Object System.Text.UTF8Encoding $false))
    Write-Host "main.cpp patched"
} else {
    Write-Host "main.cpp already patched"
}

# 4) v2/main/CMakeLists.txt: depend on the component
$cm = Join-Path $WaveshareRoot "v2\main\CMakeLists.txt"
$c = Get-Content $cm -Raw
if ($c -notmatch "SafetyHelmet") {
    $c = [regex]::Replace($c, '(\n(\s*)XiaozhiApp\r?\n)', { param($m) $m.Groups[1].Value + $m.Groups[2].Value + "SafetyHelmet`n" }, 1)
    if ($c -notmatch "SafetyHelmet") { throw "v2/main/CMakeLists.txt layout changed: XiaozhiApp line not found" }
    [System.IO.File]::WriteAllText($cm, $c, (New-Object System.Text.UTF8Encoding $false))
    Write-Host "v2/main/CMakeLists.txt patched"
} else {
    Write-Host "CMakeLists.txt already patched"
}

# 5) Remove the unwanted factory apps from the launcher (only their install calls are
#    removed; the components stay in the build, unreferenced code is dropped by the linker).
if ($RemoveApps.Count -gt 0) {
    $src = Get-Content $mainCpp -Raw
    $removed = @()
    foreach ($name in $RemoveApps) {
        $pat = '\s*ESP_UTILS_CHECK_FALSE_EXIT\(\s*install_app\(phone, apps::\w+::requestInstance\([^)]*\), "' +
               [regex]::Escape($name) + '"\),\s*"Install ' + [regex]::Escape($name) + ' failed"\s*\);'
        if ($src -match $pat) {
            $src = [regex]::Replace($src, $pat, "`n        // SSH-SLIM: $name removed from the launcher", 1)
            $removed += $name
        }
    }
    if ($removed.Count -gt 0) {
        [System.IO.File]::WriteAllText($mainCpp, $src, (New-Object System.Text.UTF8Encoding $false))
        Write-Host ("Removed from the launcher: " + ($removed -join ", "))
    } else {
        Write-Host "Factory apps already removed (or not found)"
    }
}

if ($Build) {
    $ErrorActionPreference = "Continue"     # ESP-IDF tools print progress on stderr
    $env:IDF_TOOLS_PATH = "C:\Espressif\tools"
    . C:\Espressif\esp-idf-v5.5.5\export.ps1 *> $null
    idf.py -C (Join-Path $WaveshareRoot "v2") -B $BuildDir build
    if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED ($LASTEXITCODE)"; exit $LASTEXITCODE }
    Write-Host "BUILD OK"
}
