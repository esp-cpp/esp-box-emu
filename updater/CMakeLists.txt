# The ESP-Box-Emu updater, for boxes still on the older partition table (ota_0
# 12M, this app in a 2M ota_1): there an update reboots into it (the emulator's
# test control ENTER_UPDATER request); it takes the new emulator image over
# the USB link (espp OTA service), writes ota_0 and boots it. With nothing to
# do it boots the emulator again after a while. See tools/emulink. The box's
# screen shows what it is doing (main/screen.cpp: no LVGL here; the font is
# main/updater_fonts.h, from LVGL's Montserrat by main/make_font.py).
#
# The current partition table has two emulator slots instead, and the emulator
# takes updates itself (DevLink's OTA service): the build no longer flashes this
# app. It stays for the boxes that have it, until they move to the new table (a
# serial flash: idf.py flash, or the web console's Full flash), and builds
# against their table, partitions-old.csv.
cmake_minimum_required(VERSION 3.20)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

set(COMPONENTS main esptool_py CACHE STRING "List of components to include" FORCE)

project(esp-box-emu-updater)

set(CMAKE_CXX_STANDARD 23)
