# ==============================================================================
# Component: ETH-W5500
# Low-level W5500 Ethernet controller driver over bare-metal ESP-SPI (GDMA)
# ==============================================================================

# 1. Collect all C source files in this component
file(GLOB_RECURSE component_srcs
    "${CMAKE_CURRENT_LIST_DIR}/*.c"
)

# 2. Collect all directories containing header (.h) files
file(GLOB_RECURSE component_headers
    "${CMAKE_CURRENT_LIST_DIR}/*.h"
)

set(component_include_dirs "")
foreach(header ${component_headers})
    get_filename_component(header_dir ${header} DIRECTORY)
    list(APPEND component_include_dirs ${header_dir})
endforeach()

# Append parent directories so consumers can include via "Comm/ETH-W5500/..." or "ETH-W5500/..."
list(APPEND component_include_dirs "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_LIST_DIR}/../..")

if(component_include_dirs)
    list(REMOVE_DUPLICATES component_include_dirs)
    list(SORT component_include_dirs)
else()
    set(component_include_dirs ".")
endif()

# 3. Register the 'ETH-W5500_b' component with ESP-IDF (depends on ESP32-S3 GDMA SPI)
set(active_srcs "")
if(IDF_TARGET STREQUAL "esp32s3" AND ZE_BUILD_W5500_B)
    set(active_srcs ${component_srcs})
endif()

idf_component_register(
    SRCS         ${active_srcs}
    INCLUDE_DIRS ${component_include_dirs}
    REQUIRES     Common ESP-SPI_b ESP-GPIO ESP-Mem ESP-Logger esp_rom esp_system log
)
