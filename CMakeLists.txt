cmake_minimum_required(VERSION 3.24)
project(ndrive LANGUAGES C CXX ASM)

find_package(Ndless 0.1 CONFIG REQUIRED)

set(NDRIVE_SOURCES
    src/main.c src/usbhook.c src/usbhook_gate.S src/usbbg.c src/mtp.c src/msc.c src/vfat.c
    src/calcfs.c src/notify.c
    third_party/fatfs/ff.c third_party/fatfs/ffunicode.c)
include(${CMAKE_SOURCE_DIR}/nlayer/cmake/nLayer.cmake)

add_nspire_program(ndrive
    SOURCES ${NDRIVE_SOURCES}
    NAME "nDrive"
    AUTHOR "rcdri"
    GENZEHN_FLAGS --240x320-support true --uses-lcd-blit true
    GC_SECTIONS)
layer_program(ndrive)
target_include_directories(ndrive PRIVATE src third_party/fatfs)
target_compile_options(ndrive PRIVATE -marm -Os -Wall -Wextra -ffunction-sections -fdata-sections
    $<$<COMPILE_LANGUAGE:C>:-std=gnu99>)
