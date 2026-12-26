# Checks of the firmware's own code on ESP-IDF in Espressif's ESP32-S3
# emulator. Built and run by tools/check_release.py; never part of a release.
cmake_minimum_required(VERSION 3.16)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.txt")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(meshable_emulator)
