# The game cores' code overlay (overlay.ld, include/core_overlay.h): the
# cores' code is in files on the SD card (tools/core_overlay.py image writes
# them to build/cores/); the one a game needs is read into PSRAM when it
# launches.
idf_component_register(
  SRCS "src/core_overlay.c"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES esp_mm esp_hw_support hal spi_flash heap log esp_timer freertos esp_app_format esp_rom)

target_linker_script(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/overlay.ld")
