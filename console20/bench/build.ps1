#requires -Version 7.4
param(
    [switch]$Flash,
    [switch]$Msc,
    [switch]$Sd,
    [switch]$SdDma,
    [switch]$SdAsync,
    [switch]$SdWrite,
    [switch]$SpiDisk,
    [switch]$RamDisk,
    [switch]$DiskService,
    [switch]$Partitioned,
    [switch]$ProvisionNor,
    [string]$Etl,
    [switch]$NoLto,
    [switch]$RamTrial,
    [ValidateSet('App','Loader')][string]$Single,
    $Ecc = "../../../svcUpdateECC",
    $Trial = "../../../svcTrial",
    $Bin = "$PSScriptRoot/../../../arm-io20/bin",
    $Cube = "$HOME/.platformio/packages/framework-stm32cubef4",
    $OutputDir = "$PSScriptRoot/../../../console-cdc"
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Push-Location $PSScriptRoot
try {
    if ($Partitioned) { $DiskService = $true }
    if ($DiskService) {
        if (!$SdWrite -or $ProvisionNor) { throw 'DiskService needs -SdWrite and excludes provisioning' }
        $RamDisk = $true
    }
    if ($RamDisk) {
        if (!$Flash) { throw 'RamDisk needs -Flash for the firmware' }
        $SpiDisk = $true
    }
    if ($ProvisionNor -and !($SpiDisk -and $SdWrite -and $Flash)) {
        throw 'ProvisionNor requires -Flash -SpiDisk -SdWrite'
    }
    if ($SpiDisk) { $SdAsync = $true }
    if ($SdAsync) { $SdDma = $true }
    if ($SdDma -or $SdWrite) { $Sd = $true }
    if ($SdDma -and (!$Etl -or !(Test-Path "$Etl/etl/delegate.h"))) {
        throw 'Pass -Etl with the absolute ETL include directory'
    }
    if ($Sd) {
        if ($Single -or $RamTrial) { throw 'SD volume cannot share a loader profile' }
        $Msc = $true
    }
    $drivers = "$Cube/Drivers"
    $hal = "$drivers/STM32F4xx_HAL_Driver"
    $usb = "$Cube/Middlewares/ST/STM32_USB_Device_Library"
    # Keep object paths relative for the Windows LTO plugin under Cyrillic workspace paths.
    $OutputDir = [IO.Path]::GetRelativePath($PWD.Path, [IO.Path]::GetFullPath($OutputDir, $PWD.Path))
    $out = if ($NoLto) { "$OutputDir/nolto" } else { "$OutputDir/lto" }
    $out = if ($Flash) { "$out/flash" } else { "$out/ram" }
    New-Item -ItemType Directory -Force $out | Out-Null

    $platform = "../../platform/stm32f4"
    $cdc = "$platform/src/usb_cdc"
    $flags = @(
        "-I$platform/include", "-I$platform/config/usb_cdc",
        '-mcpu=cortex-m4', '-mthumb', '-mfloat-abi=soft', '-Os', '-g',
        '-ffunction-sections', '-fdata-sections', '-DSTM32F407xx', '-DUSE_HAL_DRIVER',
        '-Wall', '-Wextra', '-Wno-unused-parameter', '-Werror',
        '-I.', "-I$hal/Inc", "-I$drivers/CMSIS/Include",
        "-I$drivers/CMSIS/Device/ST/STM32F4xx/Include", "-I$usb/Core/Inc", "-I$usb/Class/CDC/Inc"
    )
    if (!$NoLto) { $flags += '-flto' }

    $sources = @(
        'board.c', 'startup.c', 'irq.c', 'clock.c', 'usb_descriptors.c',
        "$cdc/usb_device.c", "$cdc/cdc.c", "$cdc/usb_irq.c",
        "$hal/Src/stm32f4xx_hal_pcd.c", "$hal/Src/stm32f4xx_hal_pcd_ex.c",
        "$hal/Src/stm32f4xx_ll_usb.c", "$usb/Core/Src/usbd_core.c",
        "$usb/Core/Src/usbd_ctlreq.c", "$usb/Core/Src/usbd_ioreq.c", "$usb/Class/CDC/Src/usbd_cdc.c"
    )
    $cpp = @("$cdc/stream.cpp")
    if ($Msc -and $Single -eq "App") {
        $flags += "-DMSC_TEST_APP"
    } elseif ($Msc) {
        if (!$Single -and !$Sd -and ($Flash -or $RamTrial)) { throw 'Standalone -Msc example requires RAM' }
        $cpp += "$cdc/composite.cpp"
        $flags += @('-DBENCH_MSC','-DUSE_USBD_COMPOSITE','-DUSBD_COMPOSITE_USE_IAD=1','-DUSBD_CMPSIT_ACTIVATE_CDC=1',
                    '-DUSBD_CMPSIT_ACTIVATE_MSC=1','-DUSBD_MAX_SUPPORTED_CLASS=2',
                    '-DMSC_EPIN_ADDR=0x83','-DMSC_EPOUT_ADDR=3','-I../../time20/include',
                    "-I$usb/Class/CompositeBuilder/Inc", "-I$usb/Class/MSC/Inc")
        $sources += @("$usb/Class/CompositeBuilder/Src/usbd_composite_builder.c", "$usb/Class/MSC/Src/usbd_msc.c",
            "$usb/Class/MSC/Src/usbd_msc_bot.c", "$usb/Class/MSC/Src/usbd_msc_scsi.c",
            "$usb/Class/MSC/Src/usbd_msc_data.c")
    }
    if ($Sd) {
        $flags += '-DBENCH_SD'
        if ($SdWrite) { $flags += '-DBENCH_SD_WRITE' }
        if ($SdDma) {
            $flags += @('-DBENCH_SD_DMA', "-I$Etl")
            if ($RamDisk) {
                $flags += @('-DBENCH_SD_ASYNC','-DBENCH_RAM_DISK','-DMSC_BOT_MAX_LUN=3','-DMSC_MEDIA_PACKET=4096')
            } elseif ($SdAsync) { $flags += @('-DBENCH_SD_ASYNC', '-DMSC_MEDIA_PACKET=4096') }
            $cpp += @('sd_dma_board.cpp', "$platform/src/sd_dma.cpp")
            $sources += "$hal/Src/stm32f4xx_hal_dma.c"
        }
        $cpp += "$platform/src/sd.cpp"
        $sources += @("$hal/Src/stm32f4xx_hal_sd.c", "$hal/Src/stm32f4xx_ll_sdmmc.c",
                      "$hal/Src/stm32f4xx_hal_gpio.c")
    }
    if ($SpiDisk) {
        if ($ProvisionNor) { $flags += '-DBENCH_PROVISION_NOR' }
        $flags += @('-DBENCH_NOR','-I../../drivers/w25q16/include')
        $cpp += @("$platform/src/spi.cpp","$platform/src/gpio.cpp",'../../drivers/w25q16/src/w25q16.cpp')
        $sources += "$hal/Src/stm32f4xx_hal_spi.c"
    }
    if ($DiskService) {
        if ($Partitioned) { $flags += '-DBENCH_PARTITIONED' }
        $flags += @('-DBENCH_DISK_SERVICE','-I../adapters/fatfs','-Istorage','-I../../third_party/FatFs','-I../../io20/adapters/fatfs')
        $cpp += @('../../io20/adapters/fatfs/diskio.cpp','../../io20/adapters/fatfs/fat.cpp')
        $sources += @('../../third_party/FatFs/ff.c','../../third_party/FatFs/option/unicode.c')
    }
    $ld = 'ram.ld'
    $main = 'main.cpp'
    if ($Single) {
        if (!$Flash -or $RamTrial) { throw 'Single requires -Flash and excludes -RamTrial' }
        $out = "$out/single"
        if ($Single -eq 'App') { $out += '/app' }
        New-Item -ItemType Directory -Force $out | Out-Null
    }
    if ($RamTrial -or $Single -eq 'Loader') {
        if ($RamTrial) {
        if ($Flash) { throw 'Trial loader is SRAM-only' }
        $out = "$out/trial"
        New-Item -ItemType Directory -Force $out | Out-Null
        $main = 'update/receiver.cpp'
        $ld = 'update/receiver.ld'
        } else {
            $main = 'single/loader.cpp'
            $flags += @("-I$out", '-I../../boot20/include', '-DSINGLE_LOADER',
                        '-I../../mem20/include', '-I../../serial20/include', '-I../../serial20/adapters')
            $sources += @("$hal/Src/stm32f4xx_hal_flash.c","$hal/Src/stm32f4xx_hal_flash_ex.c")
        }
        $tls = "$Cube/Middlewares/Third_Party/mbedTLS"
        $flags += @("-I$Ecc", "-I$Trial", "-I$tls/include", '-DuECC_SUPPORTS_secp160r1=0',
                    '-DuECC_SUPPORTS_secp192r1=0', '-DuECC_SUPPORTS_secp224r1=0',
                    '-DuECC_SUPPORTS_secp256k1=0')
        $sources += @("$Ecc/uECC.c", "$tls/library/sha256.c", "$tls/library/platform_util.c")
    }
    if ($Flash) {
        $ld = if ($Single) { "single/$Single.ld" } else { 'flash.ld' }
        $flags += '-DBENCH_FLASH'
        if ($Sd) {
            (Get-Content flash.ld -Raw).Replace('LENGTH = 16K','LENGTH = 64K') |
                Set-Content "$out/storage.ld" -Encoding ascii
            $ld = "$out/storage.ld"
        }
    }

    $objects = @()
    foreach ($file in $sources) {
        $obj = "$out/$(Split-Path $file -Leaf).o"
        $localFlags = @()
        if ($file -like '*/FatFs/ff.c') { $localFlags += '-Wno-misleading-indentation' }
        if ($Sd -and $file -like '*/stm32f4xx_hal_sd.c') {
            $localFlags += '-DSDMMC_CmdAppCommand=embedded_sd_cmd55'
        }
        & "$Bin/arm-none-eabi-gcc" @flags @localFlags -c $file -o $obj
        $objects += $obj
    }
    foreach ($file in @($main) + $cpp) {
        & "$Bin/arm-none-eabi-g++" @flags -std=c++20 -fno-exceptions -fno-rtti `
            -I../include -I../../io20/include -I../../misc20/include -c $file -o "$out/$(Split-Path $file -Leaf).o"
        $objects += "$out/$(Split-Path $file -Leaf).o"
    }
    & "$Bin/arm-none-eabi-gcc" @flags -nostartfiles -T $ld '-Wl,--gc-sections' `
        @objects -o "$out/bench.elf"
    & "$Bin/arm-none-eabi-size" "$out/bench.elf"
    & "$Bin/arm-none-eabi-objcopy" -O binary "$out/bench.elf" "$out/bench.bin"
    # Verify the final linked addresses, including the Thumb bit, with and without LTO.
    $symbols = @{}
    & "$Bin/arm-none-eabi-nm" -n "$out/bench.elf" | ForEach-Object {
        if ($_ -match '^([0-9a-fA-F]+) \w (vectors|reset_handler|SysTick_Handler|OTG_FS_IRQHandler|USART1_IRQHandler|SDIO_IRQHandler|DMA2_Stream[36]_IRQHandler|bench_metrics)$') {
            $symbols[$Matches[2]] = [Convert]::ToUInt32($Matches[1], 16)
        }
    }
    $image = [IO.File]::ReadAllBytes((Resolve-Path "$out/bench.bin").Path)
    $base = if ($Single -eq "App") { 0x08020000 } elseif ($Flash) { 0x08000000 } elseif ($RamTrial) { 0x20010000 } else { 0x20000000 }
    if ($Msc -and $Single -eq 'App' -and $image.Length -gt 768KB) { throw 'Application overlaps staging sector 11' }
    if ($Flash) {
        # Inspect actual instructions, not literal pools or data resembling WFI.
        $waits = & "$Bin/arm-none-eabi-objdump" -d "$out/bench.elf" |
            Select-String '^\s*([0-9a-fA-F]+):\s+bf[23]0\s+wf[ie]\b'
        if (!$waits) { throw 'No sleep instruction found in Flash image' }
        foreach ($wait in $waits) {
            $address = [Convert]::ToUInt32($wait.Matches[0].Groups[1].Value, 16)
            foreach ($delta in 2,4,6) {
                if ([BitConverter]::ToUInt16($image, $address - $base + $delta) -ne 0xbf00) {
                    throw ('ES0182: missing NOP after sleep at 0x{0:X8}' -f $address)
                }
            }
        }
        "PASS ES0182, checked $(@($waits).Count) sleep sites"
    }
    $flashLimit = if ($Sd) { 64KB } else { 16KB }
    $offset = $symbols.vectors - $base
    $withUart = $Single -eq "Loader"
    if ($symbols.Count -ne (5 + [int]$withUart + 3 * [int]$SdDma.IsPresent) -or $offset -lt 0 -or ($offset % 512) -or
        ($Flash -and ($offset -ne 0 -or $image.Length -gt $flashLimit -and !$Single)) -or
        [BitConverter]::ToUInt32($image, $offset) -ne 0x20020000) {
        throw 'Invalid image layout or incomplete symbol table'
    }
    $indices = @{ reset_handler=1; SysTick_Handler=15; OTG_FS_IRQHandler=83 }
    if ($withUart) { $indices.USART1_IRQHandler = 53 }
    if ($SdDma) {
        $indices.SDIO_IRQHandler = 65
        $indices.DMA2_Stream3_IRQHandler = 75
        $indices.DMA2_Stream6_IRQHandler = 85
    }
    foreach ($name in $indices.Keys) {
        $entry = [BitConverter]::ToUInt32($image, $offset + 4 * $indices[$name])
        if ($entry -ne ($symbols[$name] -bor 1)) { throw "Wrong vector for $name" }
    }
    "PASS vectors, image {0} bytes, bench_metrics 0x{1:X8}" -f $image.Length, $symbols.bench_metrics
    Get-FileHash "$out/bench.bin" | Format-List
} finally {
    Pop-Location
}
