# TinyDeck Flight, the CYD side, for the CYD-C5 (NiceMCU-C5 2.8" IPS, ESP32-C5): the same sources as ../cyd,
# built with ESP-IDF on the C5 board support Home's CYD-C5 build keeps (LovyanGFX, arduino_compat,
# cyd_c5_board). Goes on the SD card as /tinydeck/cyd-c5/flight.bin; Home copies it into the C5's "sd" slot.
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../../home/tinydeck-home/cyd-c5/components)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(flight_cyd_c5)
