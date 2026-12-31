#requires -Version 7.4
param(
    [Parameter(Mandatory)] [string]$Bin,
    [Parameter(Mandatory)] [string]$Ecc,
    [Parameter(Mandatory)] [string]$Out,
    [string]$Etl,
    $Cube = "$HOME/.platformio/packages/framework-stm32cubef4",
    $Esp = "$HOME/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32-elf-g++"
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$bench = "$root/console20/bench"
$pair = "$Out/lto/flash/single"
if (Test-Path "$pair/key.h") { throw 'Use a fresh output directory for the disposable key' }
& "$bench/build.ps1" -Flash -Single App -Bin $Bin -Cube $Cube -OutputDir $Out
& python "$bench/single/package.py" $pair
& "$bench/build.ps1" -Flash -Single Loader -Bin $Bin -Cube $Cube -OutputDir $Out -Ecc $Ecc
if ((Get-Item "$pair/bench.bin").Length -gt 65536) { throw 'Loader exceeds 64 KiB' }
if ((Get-Item "$pair/update.bin").Length -ne (116 + (Get-Item "$pair/app/bench.bin").Length)) {
    throw 'Invalid package size'
}
& $Esp -std=c++20 -Os -fno-exceptions -fno-rtti -Wall -Wextra -Werror `
    "-I$root/boot20/include" "-I$root/io20/include" "-I$root/misc20/include" `
    -c "$root/boot20/tests/portable.cpp" -o "$Out/esp-contract.o"

# Exercise all composite clients with the same Cube release.
& "$bench/build.ps1" -Msc -Bin $Bin -Cube $Cube -OutputDir $Out
& "$bench/build.ps1" -Sd -Bin $Bin -Cube $Cube -OutputDir "$Out/sd"
if ($Etl) {
    & "$bench/build.ps1" -SdAsync -SdWrite -Etl $Etl -Bin $Bin -Cube $Cube -OutputDir "$Out/sd-async"
    & "$bench/build.ps1" -Flash -SpiDisk -SdWrite -Etl $Etl -Bin $Bin -Cube $Cube -OutputDir "$Out/twin"
    & "$bench/build.ps1" -Flash -RamDisk -SdWrite -Etl $Etl -Bin $Bin -Cube $Cube -OutputDir "$Out/triple"
    & "$bench/build.ps1" -Flash -DiskService -SdWrite -Etl $Etl -Bin $Bin -Cube $Cube -OutputDir "$Out/disk-service"
    & "$bench/build.ps1" -Flash -Partitioned -SdWrite -Etl $Etl -Bin $Bin -Cube $Cube -OutputDir "$Out/partitioned"
    & "$bench/build.ps1" -SdDma -SdWrite -Etl $Etl -Bin $Bin -Cube $Cube -OutputDir "$Out/sd-dma"
}
New-Item -ItemType Directory -Force "$Out/composite/lto/flash/single" | Out-Null
Copy-Item "$pair/key.h" "$Out/composite/lto/flash/single/key.h"
& "$bench/build.ps1" -Flash -Single Loader -Msc -Bin $Bin -Cube $Cube -OutputDir "$Out/composite" -Ecc $Ecc
