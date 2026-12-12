cmake_minimum_required(VERSION 3.16)
project(gpsdo_monitor LANGUAGES CXX)

# Default to a Release build (-O2/NDEBUG) when the caller doesn't specify
# one -- CMake's own default is an unoptimized build (no -O flag at all),
# which is noticeably sluggish for the QML/Canvas-heavy UI (skyplot, trend
# charts) on a Pi 3B+. Override with -DCMAKE_BUILD_TYPE=Debug for actual
# debugging.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core SerialPort Quick)

# Core logic (FllLink + Mcp3426Adc + GpsLink + Tsic506Driver + BiteLockDriver
# + the shared PigpioGuard), independent of any UI — can be used by both the
# CLI smoke-test program below and the real QML app.
add_library(gpsdo_core STATIC
    src/FllLink.h
    src/FllLink.cpp
    src/Mcp3426Adc.h
    src/Mcp3426Adc.cpp
    src/GpsLink.h
    src/GpsLink.cpp
    src/PigpioGuard.h
    src/PigpioGuard.cpp
    src/Tsic506Driver.h
    src/Tsic506Driver.cpp
    src/BiteLockDriver.h
    src/BiteLockDriver.cpp
)
target_link_libraries(gpsdo_core PUBLIC Qt6::Core Qt6::SerialPort pigpio pthread)
target_include_directories(gpsdo_core PUBLIC src)

# Small headless CLI program to verify FllLink/Mcp3426Adc/GpsLink/
# Tsic506Driver/BiteLockDriver against real hardware before the QML app is
# in place. See README.md for usage.
add_executable(gpsdo_test_cli src/main_test_cli.cpp)
target_link_libraries(gpsdo_test_cli PRIVATE gpsdo_core)

# Standalone hardware test program for the PLANNED FLL software-serial link
# on GPIO5/6 (see PROJECT_NOTES.md "Future plans") — directly against
# pigpio, no Qt/gpsdo_core needed. Not meant to stay around permanently.
add_executable(gpsdo_fll_gpio_test src/main_fll_gpio_test.cpp)
target_link_libraries(gpsdo_fll_gpio_test PRIVATE pigpio pthread)

# The real QML app. QML is deliberately loaded directly from disk
# (QUrl::fromLocalFile in app/main.cpp) instead of via the Qt Resource
# System — see app/main.cpp for the rationale. QML_DIR gives main.cpp the
# absolute path to the qml/ directory in the source tree, so it never needs
# to be hardcoded and just follows along if the repo is cloned somewhere
# else.
add_executable(gpsdo_app
    app/main.cpp
    app/GpsdoModel.h
    app/GpsdoModel.cpp
    app/TimeModeSupervisor.h
    app/TimeModeSupervisor.cpp
)
target_link_libraries(gpsdo_app PRIVATE gpsdo_core Qt6::Quick)
target_include_directories(gpsdo_app PRIVATE app)
target_compile_definitions(gpsdo_app PRIVATE QML_DIR="${CMAKE_CURRENT_SOURCE_DIR}/qml")
