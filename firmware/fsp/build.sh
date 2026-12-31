#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
# RASC_EXE_PATH may contain spaces (the macOS bundle uses a spaced name).
: "${RASC_EXE_PATH:?Set RASC_EXE_PATH to the FSP 6.7.0 Smart Configurator executable}"
: "${ARM_CC:=arm-none-eabi-gcc}"
: "${ARM_CXX:=arm-none-eabi-g++}"
: "${IMGTOOL:=imgtool}"
if [[ $# -ne 3 && $# -ne 5 ]]; then
    printf 'Usage: %s OUTPUT PROVISION WOLFSSL [SIGNING_KEY VERSION]\n' "$0" >&2
    exit 2
fi
root=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$root/../.." && pwd)
output=$(mkdir -p "$1" && cd "$1" && pwd)
provision=$(cd "$2" && pwd)
wolfssl=$(cd "$3" && pwd)
compiler_version=$("$ARM_CC" -dumpfullversion)
umask 077
if [[ $# -eq 5 ]]; then
    if ! "$IMGTOOL" getpub --encoding raw --key "$4" | cmp -s - "$provision/firmware-pub.der"; then
        printf 'The signing key does not match firmware-pub.der.\n' >&2
        exit 2
    fi
fi

for role in bootloader app; do
    project="$output/$role"
    mkdir -p "$project/src"
    cp "$root/$role/configuration.xml" "$project/"
    cp "$root/$role/src/"* "$project/src/"
    cp "$root/CMakeLists.txt" "$project/"
    "$RASC_EXE_PATH" -nosplash --launcher.suppressErrors -data "$output/rasc-$role" \
        --generate --devicefamily ra --compiler GCC --toolchainversion "$compiler_version" \
        --buildconfiguration Release "$project/configuration.xml"
    cmake -S "$project" -B "$project/build" -G Ninja \
        -DCMAKE_C_COMPILER="$ARM_CC" -DCMAKE_CXX_COMPILER="$ARM_CXX" \
        -DCMAKE_BUILD_TYPE=Release -DEK_ROLE="$role" -DEK_SOURCE="$repo" \
        -DEK_PROVISION="$provision" -DEK_WOLFSSL="$wolfssl"
    cmake --build "$project/build" --parallel 6
done

objcopy=$("$ARM_CC" -print-prog-name=objcopy)
layout="$root/include/remote_flash_map.h"
layout_value() {
    awk -v key="$1" '$2 == key {print $3}' "$layout"
}
slot=$(layout_value EK_SLOT_SIZE)
sector=$(layout_value EK_MRAM_SECTOR)
header=$(layout_value EK_IMAGE_HEADER)
primary=$(layout_value EK_PRIMARY_ADDRESS)
boot_address=$(layout_value EK_MRAM_BASE)
boot_size=$(layout_value EK_BOOT_SIZE)
"$objcopy" -O binary --remove-section='.option_setting_*' --remove-section='__option_setting_*' \
    "$output/bootloader/build/ek-remote-bootloader.elf" "$output/bootloader.bin"
"$objcopy" -O binary --remove-section='.option_setting_*' --remove-section='__option_setting_*' \
    "$output/app/build/ek-remote-app.elf" "$output/app.bin"
if (( $(wc -c < "$output/bootloader.bin") > boot_size ||
      $(wc -c < "$output/app.bin") > slot - sector - header )); then
    printf 'A linked binary exceeds its assigned MRAM range.\n' >&2
    exit 1
fi
"$objcopy" -I binary -O ihex --change-addresses "$boot_address" \
    "$output/bootloader.bin" "$output/bootloader.hex"
if [[ $# -eq 5 ]]; then
    args=(--key "$4" --version "$5" --header-size "$header" --pad-header
          --slot-size "$slot" --align 32 --max-align 32 --max-sectors "$((slot / sector))")
    "$IMGTOOL" sign "${args[@]}" "$output/app.bin" "$output/update.signed.bin"
    "$IMGTOOL" sign "${args[@]}" --pad --confirm "$output/app.bin" "$output/factory.signed.bin"
    "$IMGTOOL" verify --key "$4" "$output/update.signed.bin"
    "$IMGTOOL" verify --key "$4" "$output/factory.signed.bin"
    if (( $(wc -c < "$output/update.signed.bin") > slot - sector )); then
        printf 'The signed update would overlap the MCUboot trailer sector.\n' >&2
        exit 1
    fi
    "$objcopy" -I binary -O ihex --change-addresses "$primary" \
        "$output/factory.signed.bin" "$output/factory-app.hex"
fi
