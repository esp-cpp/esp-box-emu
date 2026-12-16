idf_component_register(SRC_DIRS "."
                       INCLUDE_DIRS ".")

# The emulator SDK's export table (components/emu-sdk): what core files
# import, resolved when one is loaded; the services are sdk_host.cpp
include(${CMAKE_CURRENT_LIST_DIR}/../components/emu-sdk/cmake/emu_host.cmake)
emu_sdk_host_exports(${COMPONENT_LIB})
