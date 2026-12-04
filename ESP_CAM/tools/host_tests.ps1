#Requires -Version 5.1
<#
.SYNOPSIS
  Host checks for ESP_CAM (no hardware): C++ unit tests, API/lock scripts, optional firmware build.

.PARAMETER Firmware
  Also run PlatformIO build for env esp32_eth01 (no upload).
#>
param(
    [switch]$Firmware
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Continue"

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$LibsRoot = (Resolve-Path (Join-Path $ProjectRoot "..\libs")).Path
$CcamRoot = Join-Path $LibsRoot "ccam"
$IfaceRoot = Join-Path $LibsRoot "Interfaces"
# cJSON from ESP-IDF (PlatformIO). Compiled as C: *.c sources in a table row become separate objects.
$CJsonDir = Join-Path $env:USERPROFILE ".platformio\packages\framework-espidf\components\json\cJSON"
$BuildDir = Join-Path $ProjectRoot "build\host"

# Add a row here to register another host C++ test (test .cpp under tools/, plus link sources).
$HostTestDefs = @(
    @{
        Name    = "test_device_lock"
        TestCpp = Join-Path $PSScriptRoot "test_device_lock.cpp"
        Sources = @(
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\pt_device.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
        )
    }
    @{
        Name    = "test_motion"
        TestCpp = Join-Path $PSScriptRoot "test_motion.cpp"
        Sources = @(
            (Join-Path $ProjectRoot "src\motion_axes.cpp")
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\pt_device.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
        )
    }
    @{
        Name    = "test_http_reply"
        TestCpp = Join-Path $PSScriptRoot "test_http_reply.cpp"
        Includes = @((Join-Path $PSScriptRoot "mocks\http_reply"))
        Sources = @(
            (Join-Path $ProjectRoot "src\http_reply.cpp")
            (Join-Path $ProjectRoot "src\http_json.cpp")
            (Join-Path $CJsonDir "cJSON.c")
        )
    }
    @{
        Name    = "test_http_motion"
        TestCpp = Join-Path $PSScriptRoot "test_http_motion.cpp"
        Sources = @(
            (Join-Path $ProjectRoot "src\http_json.cpp")
            (Join-Path $ProjectRoot "src\http_motion_core.cpp")
            (Join-Path $ProjectRoot "src\motion_axes.cpp")
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\pt_device.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
            (Join-Path $CJsonDir "cJSON.c")
        )
    }
    @{
        Name    = "test_http_head"
        TestCpp = Join-Path $PSScriptRoot "test_http_head.cpp"
        Sources = @(
            (Join-Path $ProjectRoot "src\http_json.cpp")
            (Join-Path $ProjectRoot "src\http_head_core.cpp")
            (Join-Path $ProjectRoot "src\http_motion_core.cpp")
            (Join-Path $ProjectRoot "src\motion_axes.cpp")
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\pt_device.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
            (Join-Path $CJsonDir "cJSON.c")
        )
    }
    @{
        Name    = "test_http_camera"
        TestCpp = Join-Path $PSScriptRoot "test_http_camera.cpp"
        Sources = @(
            (Join-Path $ProjectRoot "src\http_json.cpp")
            (Join-Path $ProjectRoot "src\http_camera_core.cpp")
            (Join-Path $ProjectRoot "src\http_cap.cpp")
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\camera_device.cpp")
            (Join-Path $CcamRoot "src\camera_protocol.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
            (Join-Path $CcamRoot "src\cam_param_ranges.cpp")
            (Join-Path $CcamRoot "src\cam_menu_deps.cpp")
            (Join-Path $CcamRoot "src\osd_params.cpp")
            (Join-Path $CJsonDir "cJSON.c")
        )
    }
    @{
        Name    = "test_http_setup"
        TestCpp = Join-Path $PSScriptRoot "test_http_setup.cpp"
        Sources = @(
            (Join-Path $ProjectRoot "src\http_json.cpp")
            (Join-Path $ProjectRoot "src\http_setup_core.cpp")
            (Join-Path $ProjectRoot "src\http_head_core.cpp")
            (Join-Path $ProjectRoot "src\motion_axes.cpp")
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\pt_device.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
            (Join-Path $CJsonDir "cJSON.c")
        )
    }
    @{
        Name    = "test_http_diag"
        TestCpp = Join-Path $PSScriptRoot "test_http_diag.cpp"
        Sources = @(
            (Join-Path $ProjectRoot "src\http_json.cpp")
            (Join-Path $ProjectRoot "src\http_diag_core.cpp")
            (Join-Path $ProjectRoot "src\http_camera_core.cpp")
            (Join-Path $ProjectRoot "src\http_cap.cpp")
            (Join-Path $ProjectRoot "src\motion_axes.cpp")
            (Join-Path $CcamRoot "src\transport.cpp")
            (Join-Path $CcamRoot "src\pt_device.cpp")
            (Join-Path $CcamRoot "src\camera_device.cpp")
            (Join-Path $CcamRoot "src\camera_protocol.cpp")
            (Join-Path $CcamRoot "src\device_caps.cpp")
            (Join-Path $CcamRoot "src\cam_param_ranges.cpp")
            (Join-Path $CcamRoot "src\cam_menu_deps.cpp")
            (Join-Path $CcamRoot "src\osd_params.cpp")
            (Join-Path $CJsonDir "cJSON.c")
        )
    }
)

$CompileFlags = @(
    "-std=gnu++17"
    "-O1"
    "-Wall"
    "-Wextra"
    "-I$ProjectRoot\include"
    "-I$(Join-Path $CcamRoot 'include')"
    "-I$IfaceRoot"
    "-I$CJsonDir"
)

$Results = [System.Collections.Generic.List[object]]::new()

function Write-Step([string]$Message) {
    Write-Host ""
    Write-Host "== $Message =="
}

function Add-Result {
    param(
        [string]$Check,
        [bool]$Ok,
        [string]$Detail = ""
    )
    $Results.Add([pscustomobject]@{
            Check  = $Check
            Status = $(if ($Ok) { "PASS" } else { "FAIL" })
            Detail = $Detail
        }) | Out-Null
}

function Find-ClangPlusPlus {
    $cmd = Get-Command clang++ -ErrorAction SilentlyContinue
    if ($cmd -and $cmd.Source) {
        return $cmd.Source
    }

    $pattern = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW*\*\bin\clang++.exe"
    $found = Get-ChildItem -Path $pattern -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $found) {
        return $null
    }

    $binDir = $found.DirectoryName
    if ($binDir -and ($env:PATH -notlike "*$binDir*")) {
        $env:PATH = "$binDir;$env:PATH"
    }
    return $found.FullName
}

function Get-WarningLines {
    param([string[]]$Lines)
    $warn = @()
    foreach ($line in $Lines) {
        if ($line -match "warning:") {
            $warn += $line.Trim()
        }
    }
    return $warn
}

function Summarize-TestOutput {
    param([string[]]$Lines)
    $pass = @($Lines | Where-Object { $_ -match "^PASS " }).Count
    $fail = @($Lines | Where-Object { $_ -cmatch '^\s*FAIL\b' }).Count
    $tail = $Lines | Where-Object { $_ -match "^(all passed|\d+ failed)" } | Select-Object -Last 1
    if ($tail) {
        return "cases PASS=$pass FAIL=$fail; $tail"
    }
    return "cases PASS=$pass FAIL=$fail"
}

function Invoke-HostCppTest {
    param(
        [hashtable]$Def,
        [string]$Clang
    )

    $name = $Def.Name
    $exe = Join-Path $BuildDir "$name.exe"
    Write-Step "Host C++: $name"

    if (-not (Test-Path $Def.TestCpp)) {
        Add-Result -Check "host:$name" -Ok $false -Detail "missing $($Def.TestCpp)"
        return
    }
    foreach ($src in $Def.Sources) {
        if (-not (Test-Path $src)) {
            Add-Result -Check "host:$name" -Ok $false -Detail "missing source $src"
            return
        }
    }

    New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

    # C sources (cJSON) are built as C objects; everything else as C++ in one command.
    $cppSources = @($Def.Sources | Where-Object { $_ -notlike "*.c" })
    $cSources = @($Def.Sources | Where-Object { $_ -like "*.c" })
    $cObjects = @()
    $compileOut = @()
    $compileOk = $true
    foreach ($src in $cSources) {
        $obj = Join-Path $BuildDir ("{0}_{1}.o" -f $name, [IO.Path]::GetFileNameWithoutExtension($src))
        $cOut = & $Clang -x c -std=gnu11 -O1 -w "-I$CJsonDir" -c $src -o $obj 2>&1 | ForEach-Object { "$_" }
        $compileOut += $cOut
        if ($LASTEXITCODE -ne 0) { $compileOk = $false }
        $cObjects += $obj
    }
    if ($compileOk) {
        $extraIncludes = @()
        if ($Def.ContainsKey("Includes")) {
            $extraIncludes = @($Def.Includes | ForEach-Object { "-I$_" })
        }
        $compileArgs = @($CompileFlags) + $extraIncludes + @($Def.TestCpp) + $cppSources + $cObjects + @("-o", $exe)
        $compileOut += & $Clang @compileArgs 2>&1 | ForEach-Object { "$_" }
        $compileOk = ($LASTEXITCODE -eq 0)
    }
    $warnings = @(Get-WarningLines -Lines $compileOut)

    if (-not $compileOk) {
        $err = ($compileOut | Where-Object { $_ -match "error:" } | Select-Object -First 8) -join " | "
        if (-not $err) { $err = ($compileOut | Select-Object -Last 5) -join " | " }
        $detail = "compile failed: $err"
        if ($warnings.Count -gt 0) {
            $detail += "; warnings: " + (($warnings | Select-Object -First 3) -join " | ")
        }
        Add-Result -Check "host:$name" -Ok $false -Detail $detail
        return
    }

    if ($warnings.Count -gt 0) {
        Write-Host ("compiler warnings ({0}): {1}" -f $warnings.Count, (($warnings | Select-Object -First 5) -join " ; "))
    }

    # Source-scanning checks inside tests use paths relative to the project root.
    Push-Location $ProjectRoot
    try {
        $runOut = & $exe 2>&1 | ForEach-Object { "$_" }
        $runOk = ($LASTEXITCODE -eq 0)
    }
    finally {
        Pop-Location
    }
    $summary = Summarize-TestOutput -Lines $runOut

    if (-not $runOk) {
        $failLines = $runOut | Where-Object { $_ -cmatch '^\s*FAIL\b' }
        $detail = "$summary; " + (($failLines | Select-Object -First 6) -join " | ")
        if ($warnings.Count -gt 0) {
            $detail += "; warnings: " + (($warnings | Select-Object -First 2) -join " | ")
        }
        Add-Result -Check "host:$name" -Ok $false -Detail $detail
        return
    }

    $detail = $summary
    if ($warnings.Count -gt 0) {
        $wtxt = ($warnings | Where-Object { $_ } | Select-Object -First 2) -join " | "
        if ($wtxt) {
            $detail += "; warnings: $wtxt"
        }
    }
    Add-Result -Check "host:$name" -Ok $true -Detail $detail
}

function Invoke-PythonCheck {
    param(
        [string]$Label,
        [string]$RelPath
    )

    Write-Step "Python: $Label"
    $script = Join-Path $ProjectRoot $RelPath
    if (-not (Test-Path $script)) {
        Add-Result -Check $Label -Ok $false -Detail "missing $script"
        return
    }

    $py = Get-Command python -ErrorAction SilentlyContinue
    if (-not $py) {
        Add-Result -Check $Label -Ok $false -Detail "python not found on PATH"
        return
    }

    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $out = & python $script 2>&1 | ForEach-Object { "$_" }
    $ErrorActionPreference = $prev
    $ok = ($LASTEXITCODE -eq 0)

    if ($ok) {
        $tail = ($out | Select-Object -Last 3) -join " "
        Add-Result -Check $Label -Ok $true -Detail $tail
    }
    else {
        $tail = ($out | Select-Object -Last 12) -join " | "
        if (-not $tail) { $tail = "exit code $LASTEXITCODE" }
        Add-Result -Check $Label -Ok $false -Detail $tail
    }
}

function Invoke-NodeCheck {
    param(
        [string]$Label,
        [string[]]$NodeArgs
    )

    Write-Step "Node: $Label"
    $node = Get-Command node -ErrorAction SilentlyContinue
    if (-not $node) {
        Add-Result -Check $Label -Ok $false -Detail "node not found on PATH"
        return
    }

    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    Push-Location $ProjectRoot
    try {
        $out = & node @NodeArgs 2>&1 | ForEach-Object { "$_" }
        $ok = ($LASTEXITCODE -eq 0)
    }
    finally {
        Pop-Location
        $ErrorActionPreference = $prev
    }

    if ($ok) {
        $tail = ($out | Select-Object -Last 2) -join " "
        if (-not $tail) { $tail = "ok" }
        Add-Result -Check $Label -Ok $true -Detail $tail
    }
    else {
        $tail = ($out | Where-Object { $_ -match "FAIL|Error|error" } | Select-Object -First 6) -join " | "
        if (-not $tail) { $tail = ($out | Select-Object -Last 6) -join " | " }
        Add-Result -Check $Label -Ok $false -Detail $tail
    }
}

function Invoke-FirmwareBuild {
    Write-Step "Firmware: pio run -e esp32_eth01"
    $pio = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\pio.exe"
    if (-not (Test-Path $pio)) {
        Add-Result -Check "firmware:esp32_eth01" -Ok $false -Detail "pio not found at $pio"
        return
    }

    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    Push-Location $ProjectRoot
    try {
        & $pio run -e esp32_eth01 2>&1 | ForEach-Object { "$_" } | Out-Null
        $ok = ($LASTEXITCODE -eq 0)
    }
    finally {
        Pop-Location
        $ErrorActionPreference = $prev
    }

    if ($ok) {
        Add-Result -Check "firmware:esp32_eth01" -Ok $true -Detail "pio exit 0"
    }
    else {
        Add-Result -Check "firmware:esp32_eth01" -Ok $false -Detail "pio exit $LASTEXITCODE (see pio output above)"
    }
}

Write-Host "ESP_CAM host checks"
Write-Host "Project: $ProjectRoot"

$clang = Find-ClangPlusPlus
if (-not $clang) {
    Add-Result -Check "clang++" -Ok $false -Detail "clang++ not found (PATH or WinGet LLVM-MinGW)"
}
else {
    Write-Host "clang++: $clang"
    foreach ($def in $HostTestDefs) {
        Invoke-HostCppTest -Def $def -Clang $clang
    }
}

Invoke-PythonCheck -Label "validate_api" -RelPath "tools\validate_api.py"
Invoke-PythonCheck -Label "check_http_routes" -RelPath "tools\check_http_routes.py"
Invoke-PythonCheck -Label "test_lock_scope" -RelPath "tools\test_lock_scope.py"
Invoke-PythonCheck -Label "test_http_stream_headers" -RelPath "tools\test_http_stream_headers.py"
Invoke-PythonCheck -Label "check_ui_api" -RelPath "tools\check_ui_api.py"
Invoke-PythonCheck -Label "check_ui" -RelPath "tools\check_ui.py"
Invoke-PythonCheck -Label "test_http_auth" -RelPath "tools\test_http_auth.py"

Write-Step "Python: check_samples"
$sampleDirs = @(
    (Join-Path $ProjectRoot "build\host\samples"),
    (Join-Path $ProjectRoot "build\hw\samples")
)
$sampleArgs = $sampleDirs | ForEach-Object { $_.ToString() }
$pyCmd = Get-Command python -ErrorAction SilentlyContinue
if (-not $pyCmd) {
    Add-Result -Check "check_samples" -Ok $false -Detail "python not found on PATH"
} elseif (-not (Test-Path (Join-Path $ProjectRoot "build\host\samples"))) {
    Add-Result -Check "check_samples" -Ok $false -Detail "run host C++ tests first (build/host/samples missing)"
} else {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $out = & python (Join-Path $ProjectRoot "tools\check_samples.py") @sampleArgs 2>&1 | ForEach-Object { "$_" }
    $ErrorActionPreference = $prev
    $ok = ($LASTEXITCODE -eq 0)
    if ($ok) {
        $tail = ($out | Select-Object -Last 2) -join " "
        Add-Result -Check "check_samples" -Ok $true -Detail $tail
    } else {
        $tail = ($out | Select-Object -Last 10) -join " | "
        Add-Result -Check "check_samples" -Ok $false -Detail $tail
    }
}

foreach ($js in @("hold.js", "app.js", "osd.js", "auth.js")) {
    Invoke-NodeCheck -Label "node_check:$js" -NodeArgs @("--check", (Join-Path $ProjectRoot "src\www\js\$js"))
}
Invoke-NodeCheck -Label "test_ui_hold" -NodeArgs @((Join-Path $PSScriptRoot "test_ui_hold.mjs"))
Invoke-NodeCheck -Label "test_ui_camera_stream" -NodeArgs @((Join-Path $PSScriptRoot "test_ui_camera_stream.mjs"))

if ($Firmware) {
    Invoke-FirmwareBuild
}

Write-Step "Summary"
$Results | Format-Table -AutoSize Check, Status, Detail

$failed = @($Results | Where-Object { $_.Status -eq "FAIL" })
if ($failed.Count -gt 0) {
    Write-Host ""
    Write-Host "FAILED ($($failed.Count)/$($Results.Count))"
    exit 1
}

Write-Host ""
Write-Host "ALL PASS ($($Results.Count) checks)"
exit 0
