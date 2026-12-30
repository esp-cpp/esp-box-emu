# The following lines of boilerplate have to be in your project's CMakeLists
# in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.15)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# add the component directories that we want to use
set(EXTRA_COMPONENT_DIRS
  # "components/espp/components"
)

# add compile definition ARDUINO_ARCH_ESP32, enabling jpegdec simd support
add_compile_definitions(ARDUINO_ARCH_ESP32)

### NES: an emulator-SDK core file, nes.core, which the build makes from
### components/nes/nofrendo/sdk and ships with its other core files (see the
### SDK cores below, components/emu-sdk, main/sdk_cart.hpp) ###
set(NES_SDK_CORE ON)

### Genesis / Mega Drive (gwenesis): likewise genesis.core, from
### components/genesis/gwenesis/sdk ###
set(GENESIS_SDK_CORE ON)

### Game Boy / Color (gnuboy): likewise gb.core and gbc.core, from
### components/gbc/gnuboy/sdk ###
set(GBC_SDK_CORE ON)

### Master System / Game Gear (SMS Plus): likewise sms.core and gg.core, from
### components/sms/smsplus/sdk ###
set(SMS_SDK_CORE ON)

### MSX (fMSX): likewise msx.core, from components/msx/fmsx/sdk ###
set(MSX_SDK_CORE ON)

### Doom (PrBoom): likewise doom.core, from components/doom/prboom/sdk ###
set(DOOM_SDK_CORE ON)

### DARK FORCES ###
set(DARKFORCES_SDK_CORE ON)

### Metal Gear Solid (its decompilation on psyz, native, shared with tab5-emu):
### likewise mgs.core, from components/mgs/mgs_reversing/sdk ###
set(MGS_SDK_CORE ON)

### Star Wars Episode I: The Phantom Menace (its decompilation on the same
### psyz, native, shared with tab5-emu): likewise tpm.core, from
### components/tpm/tpm-decomp/sdk ###
set(TPM_SDK_CORE ON)

### PICO-8 (femto8): likewise pico8.core, from components/pico8/femto8/sdk ###
set(PICO8_SDK_CORE ON)

### SNES ###
# set(SNES_COMPONENTS "snes")

add_compile_definitions(BOARD_HAS_PSRAM)

if(NES_SDK_CORE)
  add_compile_definitions(ENABLE_NES)
endif()

if(GBC_SDK_CORE)
  add_compile_definitions(ENABLE_GBC)
endif()

if(SMS_SDK_CORE)
  add_compile_definitions(ENABLE_SMS)
endif()

# if SNES_COMPONENTS is set, add compile definitions for the SNES
if(SNES_COMPONENTS)
  add_compile_definitions(ENABLE_SNES)
endif()

if(MSX_SDK_CORE)
  add_compile_definitions(ENABLE_MSX)
endif()

if(GENESIS_SDK_CORE)
  add_compile_definitions(ENABLE_GENESIS)
endif()

if(DOOM_SDK_CORE)
  add_compile_definitions(ENABLE_DOOM)
endif()

if(DARKFORCES_SDK_CORE)
  add_compile_definitions(ENABLE_DARKFORCES)
endif()

if(MGS_SDK_CORE)
  add_compile_definitions(ENABLE_MGS)
endif()

if(TPM_SDK_CORE)
  add_compile_definitions(ENABLE_TPM)
endif()

if(PICO8_SDK_CORE)
  add_compile_definitions(ENABLE_PICO8)
endif()

# make the components list for the emulators we want
set(EMULATOR_COMPONENTS
  ${SNES_COMPONENTS}
  )

set(
  COMPONENTS
  "main esptool_py esp_lcd esp_psram task format display display_drivers monitor timer ${EMULATOR_COMPONENTS} core_overlay box-emu shared_memory gui menu settings emulink emu-sdk"
  CACHE STRING
  "List of components to include"
  FORCE
  )

# the USB link (components/emulink) serves the OTA service itself: the
# partition table has two emulator slots (partitions.csv), so an update writes
# the other one while the emulator runs
idf_build_set_property(EMULINK_OTA ON)

project(esp-box-emu)

set(CMAKE_CXX_STANDARD 20)

# The emulator-SDK cores this firmware ships (the *_SDK_CORE above), built with
# it (components/emu-sdk/cmake/emu_host.cmake). Their files go to the card
# with the code overlay's core files (core_overlay.py --sdk-core); the link
# learns their sizes (main/carts.hpp) and CRCs (so the ELF, which names the
# core folder, changes whenever a core does: the hosts skip files already
# there at their size)
set(sdk_core_args)
set(sdk_cores)
if(NES_SDK_CORE)
  list(APPEND sdk_cores nes ${CMAKE_CURRENT_LIST_DIR}/components/nes/nofrendo/sdk)
endif()
if(GENESIS_SDK_CORE)
  list(APPEND sdk_cores genesis ${CMAKE_CURRENT_LIST_DIR}/components/genesis/gwenesis/sdk)
endif()
if(GBC_SDK_CORE)
  list(APPEND sdk_cores gb,gbc ${CMAKE_CURRENT_LIST_DIR}/components/gbc/gnuboy/sdk)
endif()
if(SMS_SDK_CORE)
  list(APPEND sdk_cores sms,gg ${CMAKE_CURRENT_LIST_DIR}/components/sms/smsplus/sdk)
endif()
if(MSX_SDK_CORE)
  list(APPEND sdk_cores msx ${CMAKE_CURRENT_LIST_DIR}/components/msx/fmsx/sdk)
endif()
if(DOOM_SDK_CORE)
  list(APPEND sdk_cores doom ${CMAKE_CURRENT_LIST_DIR}/components/doom/prboom/sdk)
endif()
if(PICO8_SDK_CORE)
  list(APPEND sdk_cores pico8 ${CMAKE_CURRENT_LIST_DIR}/components/pico8/femto8/sdk)
endif()
if(DARKFORCES_SDK_CORE)
  list(APPEND sdk_cores darkforces ${CMAKE_CURRENT_LIST_DIR}/components/darkforces/TheForceEngine/sdk)
endif()
if(MGS_SDK_CORE)
  list(APPEND sdk_cores mgs ${CMAKE_CURRENT_LIST_DIR}/components/mgs/mgs_reversing/sdk)
endif()
if(TPM_SDK_CORE)
  # (Metal Gear Solid's psyz, and what its core has for the picture and the board)
  set(EMU_SDK_CORE_ARGS_tpm "-DTPM_PSYZ=${CMAKE_CURRENT_LIST_DIR}/components/mgs/psyz"
      "-DMGS_SDK=${CMAKE_CURRENT_LIST_DIR}/components/mgs/mgs_reversing/sdk")
  list(APPEND sdk_cores tpm ${CMAKE_CURRENT_LIST_DIR}/components/tpm/tpm-decomp/sdk)
endif()
if(sdk_cores)
  include(${CMAKE_CURRENT_LIST_DIR}/components/emu-sdk/cmake/emu_host.cmake)
  emu_sdk_ship_cores(OUTPUT sdk_core_files CORES ${sdk_cores})
  list(TRANSFORM sdk_core_files PREPEND "--sdk-core=" OUTPUT_VARIABLE sdk_core_args)
endif()

# The game cores' code overlay (components/core_overlay): after linking, the
# cores' relocated code goes out of the image into core files (build/cores, for
# /sdcard/cores/<ELF SHA-256 prefix>/; emulink ota and the web console copy
# them there), and nothing resident may reach into the overlay. It must be the
# last step that changes the ELF: the files carry the app's ELF SHA-256, which
# elf2image computes from the ELF after it.
idf_build_get_property(python PYTHON)
add_custom_command(TARGET ${CMAKE_PROJECT_NAME}.elf POST_BUILD
  COMMAND ${python} ${CMAKE_CURRENT_LIST_DIR}/components/core_overlay/tools/core_overlay.py image ${CMAKE_OBJCOPY}
          $<TARGET_FILE:${CMAKE_PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${CMAKE_PROJECT_NAME}.map
          --cores=${CMAKE_BINARY_DIR}/cores ${sdk_core_args}
  COMMENT "Writing the game cores' code overlay to its core files"
  VERBATIM)

# No updater app to flash: an update goes to the emulator's other slot (see
# partitions.csv). updater/ is the app that boxes on the older layout (a 2 MB
# updater in ota_1) still have and update through.

# idf.py app-flash writes the app to ota_0, but after an update over USB the
# box may boot ota_1: app-flash also writes the blank OTA data (as flash
# does), so the app just written is the one that boots.
partition_table_get_partition_info(otadata_offset "--partition-type data --partition-subtype ota" "offset")
if(otadata_offset AND TARGET app-flash AND TARGET blank_ota_data)
  esptool_py_flash_target_image(app-flash otadata "${otadata_offset}" "${CMAKE_BINARY_DIR}/ota_data_initial.bin")
  add_dependencies(app-flash blank_ota_data)
endif()
