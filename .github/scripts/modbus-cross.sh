#!/usr/bin/env bash
# Run from the repository root. These builds never flash a device.
set -euo pipefail
target=${1:?expected stm32 or avr}
out=build/modbus-cross/$target
nano=third_party/nanoMODBUS
example=modbus20/examples/$target
flags=(-Os -ffunction-sections -fdata-sections -DNMBS_CLIENT_DISABLED -DNMBS_STRERROR_DISABLED -I"$nano")
cxx=(-Wall -Wextra -Werror -fno-exceptions -fno-rtti -Imodbus20/include -Itime20/include)

case "$target" in
stm32)
    mkdir -p "$out"
    core=${CMSIS_CORE:-build/cmsis/CMSIS/Core/Include}
    device=${CMSIS_DEVICE:-build/device}
    cpu=(-mcpu=cortex-m4 -mthumb -mfloat-abi=soft)
    flags+=("${cpu[@]}" -DSTM32F407xx -DNDEBUG -isystem "$core" -isystem "$device/Include")
    cxx+=(-std=c++20 -Iserial20/include -Iio20/include -Imisc20/include -Imem20/include)
    arm-none-eabi-g++ "${flags[@]}" "${cxx[@]}" -Iboot20/include -c boot20/tests/cross_manager.cpp -o "$out/boot-manager.o"
    for enabled in 0 1; do
        arm-none-eabi-g++ "${flags[@]}" "${cxx[@]}" -Iboot20/include \
            -DWITH_RESUME="$enabled" -c boot20/tests/cross_resume.cpp -o "$out/resume-$enabled.o"
        arm-none-eabi-size "$out/resume-$enabled.o"
    done
    for bits in 8 9 10; do
        arm-none-eabi-g++ "${flags[@]}" "${cxx[@]}" -Iboot20/include \
            -DHS_BITS="$bits" -c boot20/tests/cross_heatshrink.cpp -o "$out/hs-$bits.o"
        arm-none-eabi-size "$out/hs-$bits.o"
    done
    arm-none-eabi-gcc "${cpu[@]}" -c "$device/Source/Templates/gcc/startup_stm32f407xx.s" -o "$out/startup.o"
    arm-none-eabi-gcc "${flags[@]}" -std=c11 -c "$device/Source/Templates/system_stm32f4xx.c" -o "$out/system.o"
    arm-none-eabi-gcc "${flags[@]}" -std=c99 -c "$nano/nanomodbus.c" -o "$out/nano.o"
    arm-none-eabi-g++ "${flags[@]}" "${cxx[@]}" -c "$example/main.cpp" -o "$out/main.o"
    arm-none-eabi-g++ "${cpu[@]}" -nostartfiles --specs=nano.specs --specs=nosys.specs \
        -T"$example/f407vg.ld" -Wl,--gc-sections "$out"/{startup,system,main,nano}.o -o "$out/slave.elf"
    arm-none-eabi-g++ "${cpu[@]}" "${cxx[@]}" -Os -c modbus20/tests/utf8.cpp -o "$out/utf8.o"
    arm-none-eabi-size "$out/slave.elf" "$out/utf8.o"
    ;;
avr)
    mkdir -p "$out"
    flags+=(-mmcu=atmega328p -DF_CPU=16000000UL)
    # GCC 5 accepts C++14 but does not yet recognize time20's [[nodiscard]].
    if (( $(avr-g++ -dumpversion | cut -d. -f1) < 7 )); then
        cxx+=(-Wno-error=attributes)
    fi
    # Match the FC04-only configuration in examples/avr/check.ps1 for both languages.
    for fc in READ_COILS READ_DISCRETE_INPUTS READ_HOLDING_REGISTERS WRITE_SINGLE_COIL \
              WRITE_SINGLE_REGISTER WRITE_MULTIPLE_COILS WRITE_MULTIPLE_REGISTERS \
              READ_WRITE_REGISTERS READ_FILE_RECORD WRITE_FILE_RECORD READ_DEVICE_IDENTIFICATION; do
        flags+=("-DNMBS_SERVER_${fc}_DISABLED")
    done
    avr-g++ "${flags[@]}" "${cxx[@]}" -std=c++14 -Iboot20/include -Iio20/include -c boot20/tests/cross_manager.cpp -o "$out/boot-manager.o"
    for enabled in 0 1; do
        avr-g++ "${flags[@]}" "${cxx[@]}" -std=c++14 -Iboot20/include -Iio20/include \
            -DWITH_RESUME="$enabled" -c boot20/tests/cross_resume.cpp -o "$out/resume-$enabled.o"
        avr-size "$out/resume-$enabled.o"
    done
    for bits in 8 9 10; do
        avr-g++ "${flags[@]}" "${cxx[@]}" -std=c++14 -Iboot20/include -Iio20/include \
            -DHS_BITS="$bits" -c boot20/tests/cross_heatshrink.cpp -o "$out/hs-$bits.o"
        avr-size "$out/hs-$bits.o"
    done
    avr-g++ "${flags[@]}" "${cxx[@]}" -std=c++14 -Iboot20/include -Iio20/include \
        -Wl,--gc-sections boot20/tests/avr_link.cpp -o "$out/boot-link.elf"
    avr-size "$out/boot-link.elf"
    avr-gcc "${flags[@]}" -std=c99 -c "$nano/nanomodbus.c" -o "$out/nano.o"
    avr-g++ "${flags[@]}" "${cxx[@]}" -std=c++14 -fno-threadsafe-statics -c "$example/main.cpp" -o "$out/main.o"
    avr-g++ -mmcu=atmega328p -Wl,--gc-sections "$out/main.o" "$out/nano.o" -o "$out/slave.elf"
    avr-g++ -mmcu=atmega328p -Os "${cxx[@]}" -std=c++11 modbus20/examples/utf8_small.cpp -o "$out/utf8.elf"
    avr-size "$out/slave.elf" "$out/utf8.elf"
    ;;
*)
    echo "Expected stm32 or avr" >&2
    exit 2
    ;;
esac
