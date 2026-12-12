# TinyDeck Home, the CYD side, on the NiceMCU-C5 2.8" IPS (ESP32-C5): the same sources as ../cyd (built
# here with ESP-IDF; arduino_compat stands in for the Arduino calls they make), CYD_C5 picks the board.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tinydeck_home_cyd_c5)
