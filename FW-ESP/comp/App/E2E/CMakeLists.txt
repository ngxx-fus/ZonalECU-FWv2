# ==============================================================================
# Component: E2E
# AUTOSAR E2E Communication Protection (PRS E2E Protocol, FO R20-11): CRC32P4,
# Profile 4 (Protect / Check) and the E2E state machine. Pure protocol logic,
# no hardware access, no dependency on SOME-IP (SOME-IP calls E2E, not the
# other way round).
# Files under test/ are host-only (FW-Common/scripts/e2e_host_test.sh) and are
# kept out of the firmware build.
# ==============================================================================

# 1. Collect all C source files in this component, except the host test
file(GLOB_RECURSE component_srcs
    "${CMAKE_CURRENT_LIST_DIR}/*.c"
)
list(FILTER component_srcs EXCLUDE REGEX ".*/test/.*")

# 2. Collect all directories containing header (.h) files
file(GLOB_RECURSE component_headers
    "${CMAKE_CURRENT_LIST_DIR}/*.h"
)
list(FILTER component_headers EXCLUDE REGEX ".*/test/.*")

set(component_include_dirs "")
foreach(header ${component_headers})
    get_filename_component(header_dir ${header} DIRECTORY)
    list(APPEND component_include_dirs ${header_dir})
endforeach()

# Append parent directories so consumers can use: #include "E2E/P04/E2E_P04.h"
list(APPEND component_include_dirs "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_LIST_DIR}/../..")

if(component_include_dirs)
    list(REMOVE_DUPLICATES component_include_dirs)
    list(SORT component_include_dirs)
else()
    set(component_include_dirs ".")
endif()

# 3. Register the 'E2E' component
idf_component_register(
    SRCS ${component_srcs}
    INCLUDE_DIRS ${component_include_dirs}
    REQUIRES Common
)
