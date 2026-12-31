# SPDX-License-Identifier: MIT
# This file is used at the root of a project generated from app/ or bootloader/.
cmake_minimum_required(VERSION 3.22)
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
project(ek-remote-${EK_ROLE} LANGUAGES C CXX ASM)
set(root "${EK_SOURCE}/firmware/fsp")
set(connector "${EK_SOURCE}/firmware/freertos")
set(RASC_EXE_PATH echo)
include(cmake/GeneratedCfg.cmake)
list(REMOVE_ITEM RASC_CMAKE_C_FLAGS "-std=c99")
list(APPEND RASC_CMAKE_C_FLAGS "-std=gnu11")
include(cmake/GeneratedSrc.cmake)
set(target ${PROJECT_NAME}.elf)
target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:C>:-Os>)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/hal_warmstart.c")
    target_sources(${target} PRIVATE "${root}/include/pin_init.c")
endif()
target_include_directories(${target} PRIVATE "${root}/include" "${CMAKE_CURRENT_BINARY_DIR}")
# RASC's default settings leave filesystem and console syscalls to the project.
target_link_options(${target} PRIVATE --specs=nosys.specs)

# FSP's flat-device generator leaves flash_map empty without a Solution project.
# Both generated projects get the same map and independently bounded link ranges.
file(READ "${root}/include/remote_flash_map.h" layout)
function(value macro output)
    string(REGEX MATCH "#define ${macro} +([^ \n]+)" matched "${layout}")
    if(NOT matched)
        message(FATAL_ERROR "Missing memory layout value ${macro}")
    endif()
    set(${output} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
value(EK_MRAM_BASE boot_base)
value(EK_BOOT_SIZE boot_size)
value(EK_PRIMARY_ADDRESS primary)
value(EK_SECONDARY_ADDRESS secondary)
value(EK_SCRATCH_ADDRESS scratch)
value(EK_SLOT_SIZE slot_size)
value(EK_IMAGE_HEADER header_size)
value(EK_MRAM_SECTOR sector)
string(CONCAT flash_map
    "static const struct flash_area flash_map[] =\n{\n"
    "    { .fa_id = FLASH_AREA_BOOTLOADER, .fa_device_id = FLASH_DEVICE_INTERNAL_FLASH, .fa_off = ${boot_base}, .fa_size = ${boot_size} },\n"
    "    { .fa_id = FLASH_AREA_0P_ID, .fa_device_id = FLASH_DEVICE_INTERNAL_FLASH, .fa_off = ${primary}, .fa_size = ${slot_size} },\n"
    "    { .fa_id = FLASH_AREA_0S_ID, .fa_device_id = FLASH_DEVICE_INTERNAL_FLASH, .fa_off = ${secondary}, .fa_size = ${slot_size} },\n"
    "    { .fa_id = FLASH_AREA_S_ID, .fa_device_id = FLASH_DEVICE_INTERNAL_FLASH, .fa_off = ${scratch}, .fa_size = ${sector} },\n"
    "};")
file(READ bsp_linker_info.h linker_header)
string(REGEX REPLACE "#define RM_MCUBOOT_LARGEST_SECTOR [^\n]+" "#define RM_MCUBOOT_LARGEST_SECTOR ${slot_size}" linker_header "${linker_header}")
string(REGEX REPLACE "static const struct flash_area flash_map\\[\\] =[^#]+#endif   // FLASH_MAP_C" "${flash_map}\n#endif   // FLASH_MAP_C" linker_header "${linker_header}")
if(NOT linker_header MATCHES "fa_off = ${secondary}")
    message(FATAL_ERROR "RASC has not generated the expected MCUboot map")
endif()
file(WRITE bsp_linker_info.h "${linker_header}")
if(EK_ROLE STREQUAL "app")
    math(EXPR rom_start "${primary}+${header_size}" OUTPUT_FORMAT HEXADECIMAL)
    math(EXPR rom_size "${slot_size}-${sector}-${header_size}" OUTPUT_FORMAT HEXADECIMAL)
else()
    set(rom_start ${boot_base})
    set(rom_size ${boot_size})
endif()
file(READ memory_regions.ld memory)
string(REGEX REPLACE "\n  FLASH_START = [^;]+;" "\n  FLASH_START = ${rom_start};" memory "${memory}")
string(REGEX REPLACE "\n  FLASH_LENGTH = [^;]+;" "\n  FLASH_LENGTH = ${rom_size};" memory "${memory}")
file(WRITE memory_regions.ld "${memory}")

function(bytes path name output)
    file(READ "${path}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," list "${hex}")
    set(${output} "static const unsigned char ${name}[] = {${list}};\n" PARENT_SCOPE)
endfunction()
bytes("${EK_PROVISION}/firmware-pub.der" public_key key_c)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/remote_keys.c"
     "#include <bootutil/sign_key.h>\n${key_c}"
     "static const unsigned int key_length = sizeof(public_key);\n"
     "const struct bootutil_key bootutil_keys[] = {{public_key, &key_length}};\n"
     "const int bootutil_key_cnt = 1;\n")
target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/remote_keys.c")
if(EK_ROLE STREQUAL "app")
    bytes("${EK_PROVISION}/board.der" board_cert cert_c)
    bytes("${EK_PROVISION}/board-key.der" board_key private_c)
    bytes("${EK_PROVISION}/operator-ca.der" operator_ca ca_c)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/provisioning.c"
         "#include \"provisioning.h\"\n${cert_c}${private_c}${ca_c}"
         "const struct ek_remote_credentials ek_fsp_credentials = {"
         "{board_cert, sizeof(board_cert)}, {board_key, sizeof(board_key)},"
         "{operator_ca, sizeof(operator_ca)}};\n")
    target_sources(${target} PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/provisioning.c"
        "${connector}/http.c" "${connector}/tls.c"
        "${connector}/freertos_log.c" "${connector}/freertos_transport.c")
    target_include_directories(${target} PRIVATE "${connector}")
    target_link_options(${target} PRIVATE -Wl,--undefined=ek_fsp_set_utc)
    get_target_property(board_includes ${target} INCLUDE_DIRECTORIES)
    set(BUILD_SHARED_LIBS OFF)
    set(WOLFSSL_USER_SETTINGS yes CACHE STRING "")
    set(WOLFSSL_SINGLE_THREADED yes CACHE STRING "")
    set(WOLFSSL_MLDSA yes CACHE STRING "")
    set(WOLFSSL_MLKEM yes CACHE STRING "")
    set(WOLFSSL_EXAMPLES no CACHE STRING "")
    set(WOLFSSL_CRYPT_TESTS no CACHE STRING "")
    set(WOLFSSL_SYS_CA_CERTS no CACHE STRING "")
    add_subdirectory("${EK_WOLFSSL}" "${CMAKE_CURRENT_BINARY_DIR}/wolfssl")
    target_compile_options(wolfssl PRIVATE -mcpu=cortex-m85 -mthumb -mfloat-abi=hard -Os
                           -ffunction-sections -fdata-sections -Wno-error=array-bounds)
    target_include_directories(wolfssl PRIVATE ${board_includes})
    target_compile_definitions(${target} PRIVATE WOLFSSL_USER_SETTINGS)
    target_link_libraries(${target} PRIVATE wolfssl)
endif()
