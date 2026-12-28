param(
    [string]$ToolDir = 'C:\.platformio\packages\toolchain-atmelavr\bin',
    [string]$OutputDir = (Join-Path ([IO.Path]::GetTempPath()) 'modbus20-avr')
)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
$repo=(Resolve-Path "$PSScriptRoot\..\..\..").Path
$nano="$repo\third_party\nanoMODBUS"
New-Item -ItemType Directory -Force $OutputDir | Out-Null
$flags=@('-mmcu=atmega328p','-DF_CPU=16000000UL','-Os','-ffunction-sections','-fdata-sections',
         '-fstack-usage','-DNMBS_CLIENT_DISABLED','-DNMBS_STRERROR_DISABLED',"-I$nano")
foreach($fc in 'READ_COILS','READ_DISCRETE_INPUTS','READ_HOLDING_REGISTERS','WRITE_SINGLE_COIL',
               'WRITE_SINGLE_REGISTER','WRITE_MULTIPLE_COILS','WRITE_MULTIPLE_REGISTERS',
               'READ_WRITE_REGISTERS','READ_FILE_RECORD','WRITE_FILE_RECORD','READ_DEVICE_IDENTIFICATION'){
    $flags+="-DNMBS_SERVER_${fc}_DISABLED"
}
Push-Location $OutputDir
try {
    & "$ToolDir\avr-gcc.exe" @flags -std=c99 -c "$nano\nanomodbus.c" -o nano.o
    & "$ToolDir\avr-g++.exe" @flags -std=c++14 -Wall -Wextra -Werror -fno-rtti -fno-exceptions -fno-threadsafe-statics "-I$repo\modbus20\include" "-I$repo\time20\include" -c "$PSScriptRoot\main.cpp" -o main.o
    & "$ToolDir\avr-g++.exe" -mmcu=atmega328p '-Wl,--gc-sections,-Map,slave.map' main.o nano.o -o slave.elf
    & "$ToolDir\avr-size.exe" -C --mcu=atmega328p slave.elf
    & "$ToolDir\avr-objcopy.exe" -O ihex -R .eeprom slave.elf slave.hex
} finally {
    Pop-Location
}
