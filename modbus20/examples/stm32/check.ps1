param(
    [string]$ToolDir='C:\.platformio\packages\toolchain-gccarmnoneeabi\bin',
    [string]$CubeDir='C:\.platformio\packages\framework-stm32cubef4',
    [string]$OutputDir=(Join-Path ([IO.Path]::GetTempPath()) 'modbus20-stm32')
)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
$repo=(Resolve-Path "$PSScriptRoot\..\..\..").Path
$cmsis="$CubeDir\Drivers\CMSIS"
$chip="$cmsis\Device\ST\STM32F4xx"
$nano="$repo\third_party\nanoMODBUS"
$cc="$ToolDir\arm-none-eabi-gcc.exe"
$cxx="$ToolDir\arm-none-eabi-g++.exe"
$cpu=@('-mcpu=cortex-m4','-mthumb','-mfloat-abi=soft')
$flags=$cpu+@('-DSTM32F407xx','-DNMBS_CLIENT_DISABLED','-DNMBS_STRERROR_DISABLED',
              '-DNDEBUG','-Os','-ffunction-sections','-fdata-sections','-fstack-usage',
              "-I$nano",'-isystem',"$cmsis\Include",'-isystem',"$chip\Include")
foreach ($lib in 'modbus20','serial20','io20','time20','misc20','mem20') { $flags+="-I$repo\$lib\include" }
New-Item -ItemType Directory -Force $OutputDir | Out-Null
Push-Location $OutputDir
try {
    & $cc @cpu -c "$chip\Source\Templates\gcc\startup_stm32f407xx.s" -o startup.o
    & $cc @flags -std=c11 -c "$chip\Source\Templates\system_stm32f4xx.c" -o system.o
    & $cc @flags -std=c99 -c "$nano\nanomodbus.c" -o nano.o
    & $cxx @flags -std=c++20 -fno-rtti -fno-exceptions -Wall -Wextra -Werror -c "$PSScriptRoot\main.cpp" -o main.o
    & $cxx @cpu -nostartfiles '--specs=nano.specs' '--specs=nosys.specs' "-T$PSScriptRoot\f407vg.ld" '-Wl,--gc-sections,-Map,slave.map' startup.o system.o main.o nano.o -o slave.elf
    & "$ToolDir\arm-none-eabi-size.exe" slave.elf
    & "$ToolDir\arm-none-eabi-objcopy.exe" -O binary slave.elf slave.bin
} finally {
    Pop-Location
}
