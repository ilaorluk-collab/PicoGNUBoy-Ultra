cmake_minimum_required(VERSION 3.13)

set(TARGET_NAME rp2040gnuboy)

include(pico_sdk_import.cmake)

project(${TARGET_NAME} C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

add_compile_options(-Wall
        -Wno-format          # int != int32_t as far as the compiler is concerned because gcc has int32_t as long int
        -Wno-unused-function # we have some for the docs that aren't called
        -Wno-maybe-uninitialized
        )

set(PLATFORM_IMPL
    sys/pico/video.cpp
    sys/pico/input.cpp
    sys/pico/rp2040.c
    sys/pico/menu.cpp
    sys/pico/audio.c
    sys/pico/sdrom.c
    sys/pico/hw_config.c
    sys/dummy/io.c)

# #If Linux / UNIX / BSD / APPLE / etc...
# if(UNIX OR APPLE) 
#         set(PLATFORM_IMPL sys/nix/io_network.c sys/nix/io_none.c sys/nix/io_pipe.c sys/nix/io.c sys/nix/nix.c)
# #If not unix probably windows?
# else() 
#         set(PLATFORM_IMPL sys/windows/windows.c sys/dummy/io.c)
#         add_definitions(-DALT_PATH_SEP)
# endif()

# set(CMAKE_C_STANDARD 99)

# set(CMAKE_C_FLAGS "-Wall")

# set(CMAKE_C_FLAGS_RELEASE "-O3")

# set(CMAKE_C_FLAGS_DEBUG "-g3")

include_directories(./include)
include_directories(./lib)
include_directories(./)
include_directories("/usr/local/include/")

# include_directories(${SDL2_INCLUDE_DIR})

# add_definitions(-DIS_LITTLE_ENDIAN -D_GNU_SOURCE=1 -D_REENTRANT)
add_definitions(-DGNUBOY_NO_MINIZIP -DGNUBOY_NO_SCREENSHOT -DIS_LITTLE_ENDIAN)

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/sys/pico pico)

# Define FatFs_SPI manually to exclude src/rtc.c, which conflicts with our
# own include/rtc.h.  get_fattime() is provided in sys/pico/sdrom.c instead.
set(FATFS_ROOT ${CMAKE_CURRENT_LIST_DIR}/lib/no-OS-FatFS-SD-SPI-RPi-Pico/FatFs_SPI)
add_library(FatFs_SPI INTERFACE)
target_sources(FatFs_SPI INTERFACE
    ${FATFS_ROOT}/ff15/source/ff.c
    ${FATFS_ROOT}/ff15/source/ffsystem.c
    ${FATFS_ROOT}/ff15/source/ffunicode.c
    ${FATFS_ROOT}/sd_driver/sd_spi.c
    ${FATFS_ROOT}/sd_driver/demo_logging.c
    ${FATFS_ROOT}/sd_driver/spi.c
    ${FATFS_ROOT}/sd_driver/sd_card.c
    ${FATFS_ROOT}/sd_driver/crc.c
    ${FATFS_ROOT}/src/glue.c
    ${FATFS_ROOT}/src/f_util.c
    ${FATFS_ROOT}/src/ff_stdio.c
    ${FATFS_ROOT}/src/my_debug.c
    # src/rtc.c intentionally omitted – conflicts with include/rtc.h
)
target_include_directories(FatFs_SPI INTERFACE
    ${FATFS_ROOT}/ff15/source
    ${FATFS_ROOT}/sd_driver
    ${FATFS_ROOT}/include
)
target_link_libraries(FatFs_SPI INTERFACE
    hardware_spi
    hardware_dma
    pico_stdlib
)

add_executable(${TARGET_NAME}
        ${PLATFORM_IMPL}
        ./assets/rom.c
        ./src/lcd.c ./src/refresh.c ./src/palette.cpp
        ./src/lcdc.c ./src/cpu.c ./src/mem.c ./src/rtc.c ./src/hw.c ./src/sound.c
        ./src/events.c ./src/keytable.c ./src/loader.c ./src/save.c ./src/io.c
        ./src/emu.c ./src/main.c ./src/rccmds.c ./src/rckeys.c ./src/rcvars.c ./src/exports.c
        ./src/split.c)

add_compile_definitions(${TARGET_NAME}
    PICO
    SD_MOSI_PIN=19
    SD_MISO_PIN=20
    SD_CS_PIN=21
    SD_SCK_PIN=22
)

# sdrom.h lives in sys/pico
target_include_directories(${TARGET_NAME} PRIVATE sys/pico)

# pico-sdk defaults to -O2 for Release; force -O3 for the emulator binary.
# The CPU interpreter (cpu.c) is the primary hotspot – -O3 gives better
# loop unrolling and inlining for the Z80-like dispatch table, typically
# yielding 10-15% faster emulation on Cortex-M0+.
target_compile_options(${TARGET_NAME} PRIVATE -O3)

# target_link_libraries(${TARGET_NAME} pico_stdlib)

# target_link_libraries(${TARGET_NAME} ${SDL2_LIBRARIES})
target_link_libraries(${TARGET_NAME} PicoRail FatFs_SPI pico_multicore)

pico_enable_stdio_usb(${TARGET_NAME} 1)

pico_add_extra_outputs(${TARGET_NAME})
