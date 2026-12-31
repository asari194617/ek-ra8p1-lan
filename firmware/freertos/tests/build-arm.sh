#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
: "${ARM_CC:=arm-none-eabi-gcc}"
kernel=$1
tcp=$2
wolfssl=$3
repo=$(cd -- "$(dirname -- "$0")/.." && pwd)
output=$4
mkdir -p "$output"
includes=(-I"$repo" -I"$repo/tests" -I"$kernel/include"
          -I"$kernel/portable/GCC/ARM_CM85/non_secure"
          -I"$tcp/source/include" -I"$tcp/source/portable/Compiler/GCC")
flags=(-mcpu=cortex-m85 -mthumb -std=c11 -Os -DWOLFSSL_USER_SETTINGS
       -ffunction-sections -fdata-sections)
for source in http tls freertos_transport freertos_log; do
    "$ARM_CC" "${flags[@]}" "${includes[@]}" -isystem "$wolfssl" -Wall -Wextra -Werror \
        -c "$repo/$source.c" -o "$output/$source.o"
done

cmake_includes=""
for include in "${includes[@]}"; do
    cmake_includes+=" \"$include\""
done
cmake -S "$wolfssl" -B "$output/wolfssl" -G Ninja \
    -DCMAKE_C_COMPILER="$ARM_CC" -DCMAKE_SYSTEM_NAME=Generic \
    -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    "-DCMAKE_C_FLAGS=-mcpu=cortex-m85 -mthumb -Os -Wno-error=array-bounds$cmake_includes" \
    -DBUILD_SHARED_LIBS=OFF -DWOLFSSL_USER_SETTINGS=yes -DWOLFSSL_MLDSA=yes -DWOLFSSL_MLKEM=yes \
    -DWOLFSSL_EXAMPLES=no -DWOLFSSL_CRYPT_TESTS=no -DWOLFSSL_SYS_CA_CERTS=no
cmake --build "$output/wolfssl" --parallel 4
"$ARM_CC" -mcpu=cortex-m85 -mthumb -nostdlib -r "$output"/{http,tls,freertos_transport,freertos_log}.o \
    "$output/wolfssl/libwolfssl.a" -o "$output/connector.elf"
if "$("$ARM_CC" -print-prog-name=nm)" -u "$output/connector.elf" |
    grep -Ei '[[:space:]](wolfSSL_|wc_|sp_)'; then
    printf '%s\n' 'The embedded wolfSSL archive has unresolved library symbols.' >&2
    exit 1
fi
