# Game Boy / Color: gnuboy, from the esp-cpp/gnuboy submodule (the core in
# gnuboy/gnuboy, its glue in gnuboy/port)
idf_component_register(
  INCLUDE_DIRS "gnuboy/port/include"
  SRC_DIRS "gnuboy/port" "gnuboy/gnuboy/src"
  PRIV_INCLUDE_DIRS "gnuboy/gnuboy/include"
  # LDFRAGMENTS "linker.lf"
  REQUIRES "box-emu" "statistics" "shared_memory"
  )

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation -Wno-implicit-fallthrough -Wno-unused-function -Wno-unused-variable $<$<COMPILE_LANGUAGE:C>:-Wno-discarded-qualifiers>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE GNUBOY_NO_MINIZIP GNUBOY_NO_SCREENSHOT IS_LITTLE_ENDIAN)

# Jump tables for the core's switch statements (the interpreter's opcode
# dispatch). ESP-IDF turns them off for everything, because a table in flash
# breaks code that must run while the cache is disabled; this core runs with
# the cache on (its code from the PSRAM overlay, its tables in flash .rodata,
# which tools/core_overlay.py allows for a core's own data). Measured on the
# box: 20% less CPU per frame (Link's Awakening DX, 12.9 -> 10.3 ms).
target_compile_options(${COMPONENT_LIB} PRIVATE -fjump-tables -ftree-switch-conversion)

# Its code goes into the code overlay (components/core_overlay): in PSRAM only
# while one of its games runs
core_overlay_archive(gbc)
