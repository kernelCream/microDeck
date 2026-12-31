cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.1")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# a scan asks for a whole network's addresses; ESP-IDF has no setting for how many are remembered
idf_build_set_property(COMPILE_DEFINITIONS "ARP_TABLE_SIZE=64" APPEND)
project(tandem_core2)
