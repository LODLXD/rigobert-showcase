cmake_minimum_required(VERSION 3.16)

# Bestehende lokale sdkconfig einmalig auf die neue Partitionstabelle umstellen
# (WLAN-Daten bleiben erhalten) - siehe tools/sdkconfig_migrate.cmake
include(${CMAKE_CURRENT_LIST_DIR}/tools/sdkconfig_migrate.cmake)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(huehnerklappe)
