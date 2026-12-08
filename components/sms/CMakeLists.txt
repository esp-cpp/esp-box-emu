# Master System / Game Gear: SMS Plus, from the esp-cpp/smsplus submodule
# (the core in smsplus/smsplus, its glue in smsplus/port)
set(SP "smsplus/smsplus")
idf_component_register(
  INCLUDE_DIRS "smsplus/port/include"
  SRC_DIRS "smsplus/port" "${SP}" "${SP}/cpu" "${SP}/sound"
  PRIV_INCLUDE_DIRS "smsplus" "${SP}" "${SP}/cpu" "${SP}/sound"
  REQUIRES box-emu statistics shared_memory
  )
# target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-char-subscripts -Wno-attributes -Wno-implicit-fallthrough -Wno-unused-function -Wno-unused-variable -Wno-discarded-qualifiers)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-const-variable $<$<COMPILE_LANGUAGE:C>:-std=gnu17> $<$<COMPILE_LANGUAGE:C>:-Wno-discarded-qualifiers> $<$<COMPILE_LANGUAGE:C>:-Wno-error=address-of-packed-member>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LSB_FIRST=1)

# Jump tables for the core's switch statements (the interpreter's opcode
# dispatch). ESP-IDF turns them off for everything, because a table in flash
# breaks code that must run while the cache is disabled; this core runs with
# the cache on (its code from the PSRAM overlay, its tables in flash .rodata,
# which tools/core_overlay.py allows for a core's own data). Measured on the
# box: 10% less CPU per frame (Sonic, 10.2 -> 9.2 ms).
target_compile_options(${COMPONENT_LIB} PRIVATE -fjump-tables -ftree-switch-conversion)

# Its code goes into the code overlay (components/core_overlay): in PSRAM only
# while one of its games runs
core_overlay_archive(sms)
