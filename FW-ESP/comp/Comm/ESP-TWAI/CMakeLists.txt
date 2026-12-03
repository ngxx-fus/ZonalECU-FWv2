# ==============================================================================
# Component: ESP-TWAI
# Bare-metal TWAI (CAN 2.0A / 2.0B) driver over ESP-IDF LL (twai_ll)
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

# Append parent directories so consumers can include via "Comm/ESP-TWAI/..." or "ESP-TWAI/..."
list(APPEND component_include_dirs "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_LIST_DIR}/../..")

if(component_include_dirs)
    list(REMOVE_DUPLICATES component_include_dirs)
    list(SORT component_include_dirs)
else()
    set(component_include_dirs ".")
endif()

# 3. Register the 'ESP-TWAI' component with ESP-IDF
idf_component_register(
    SRCS         ${component_srcs}
    INCLUDE_DIRS ${component_include_dirs}
    REQUIRES     Common esp_system log esp_rom soc hal esp_hw_support esp_driver_gpio esp_hal_twai
)
