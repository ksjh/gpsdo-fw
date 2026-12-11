cmake_minimum_required(VERSION 3.22)

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME gpsdo)

# Include toolchain file
include("cmake/gcc-arm-none-eabi.cmake")

# Core project settings (enable C and ASM compilers)
project(${CMAKE_PROJECT_NAME} LANGUAGES C ASM)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

message("Build type: " ${CMAKE_BUILD_TYPE})

add_subdirectory(lib)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    src/main.c
    src/eeprom.c
    src/frequency.c
    src/gps.c
    src/int.c
    src/menu.c
    src/core/civil_time.c
    src/core/display_clock.c
    src/core/fmt.c
    src/core/locator.c
    src/core/nmea.c
)


# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    src
)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    eeprom
    LCD
)
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32F103C8Tx_FLASH.ld
    -Wl,-Map=${CMAKE_PROJECT_NAME}.map
)

# ---------------------------------------------------------------------------
# New firmware: CMSIS headers and own drivers, no HAL (replaces gpsdo once
# it has been verified on hardware)
add_executable(gpsdo2
    src/app/main.c
    src/app/gnss.c
    src/app/ui.c
    src/hw/system.c
    src/hw/gpio.c
    src/hw/timebase.c
    src/hw/uart.c
    src/hw/flash.c
    src/hw/lcd.c
    src/hw/input.c
    src/hw/syscalls.c
    src/core/calibration.c
    src/core/civil_time.c
    src/core/display_clock.c
    src/core/fmt.c
    src/core/linfit.c
    src/core/locator.c
    src/core/nmea.c
    src/core/pll.c
    src/core/quadrature.c
    src/core/settings.c
    src/core/timescale.c
    src/core/status_nmea.c
    src/core/host_filter.c
    src/core/ubx.c
    src/core/gnss_demux.c
    src/core/qerr.c
    src/core/sats_view.c
    lib/stm32/startup_stm32f103xb.s
    lib/stm32/Core/Src/system_stm32f1xx.c
)
target_include_directories(gpsdo2 PRIVATE
    src
    lib/stm32/Drivers/CMSIS/Include
    lib/stm32/Drivers/CMSIS/Device/ST/STM32F1xx/Include
)
target_compile_definitions(gpsdo2 PRIVATE STM32F103xB)
target_compile_options(gpsdo2 PRIVATE -mthumb)
target_link_options(gpsdo2 PRIVATE
    -T${CMAKE_SOURCE_DIR}/src/app/gpsdo2.ld
    --specs=nosys.specs
    -Wl,-Map=gpsdo2.map
)
