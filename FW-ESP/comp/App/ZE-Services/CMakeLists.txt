# ==============================================================================
# Component: Common
# Contains shared definitions: Error codes, Macros, Atomic types, Shared APIs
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

# Append parent directory (comp/) so consumers can use: #include "Common/xxx.h"
list(APPEND component_include_dirs "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_LIST_DIR}/../..")

if(component_include_dirs)
    list(REMOVE_DUPLICATES component_include_dirs)
    list(SORT component_include_dirs)
else()
    set(component_include_dirs ".")
endif()

# 3. Register the 'ZE-Services' component with ESP-IDF
set(ze_srv_reqs esp_system log freertos Common ESP-Logger SOME-IP ESP-TWAI esp_driver_gpio esp_timer ESP-FreeRTOS ESP-Mem ETH-W5500_b)
if(NOT (IDF_TARGET STREQUAL "esp32s3" AND ZE_BUILD_W5500_B))
    list(FILTER component_srcs EXCLUDE REGEX "/W5500_b/")
endif()
if(NOT ZE_BUILD_CAN)
    list(FILTER component_srcs EXCLUDE REGEX "/CAN-Classic/")
endif()

idf_component_register(
    SRCS ${component_srcs}
    INCLUDE_DIRS ${component_include_dirs}
    REQUIRES ${ze_srv_reqs}
)
