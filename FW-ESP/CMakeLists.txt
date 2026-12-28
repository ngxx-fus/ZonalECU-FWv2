cmake_minimum_required(VERSION 3.22)

# ==============================================================================
# Auto-discover all leaf component directories under comp/
# Supports both top-level (comp/Common) and nested (comp/Comm/W5500)
# Excludes .template directory from build discovery
# ==============================================================================
file(GLOB_RECURSE component_cmakes LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/comp/**/CMakeLists.txt")
list(FILTER component_cmakes EXCLUDE REGEX "/\\.template/")

set(EXTRA_COMPONENT_DIRS "")
foreach(comp_cmake ${component_cmakes})
    get_filename_component(comp_dir ${comp_cmake} DIRECTORY)
    list(APPEND EXTRA_COMPONENT_DIRS ${comp_dir})
endforeach()

# ==============================================================================
# Auto-install Git pre-commit hook on fresh clones (for any developer laptop)
# ==============================================================================
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/.git/hooks" AND
   EXISTS "${CMAKE_CURRENT_LIST_DIR}/tools/pre-commit-hook.sh" AND
   NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/.git/hooks/pre-commit")
    file(COPY "${CMAKE_CURRENT_LIST_DIR}/tools/pre-commit-hook.sh"
         DESTINATION "${CMAKE_CURRENT_LIST_DIR}/.git/hooks"
         FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    file(RENAME "${CMAKE_CURRENT_LIST_DIR}/.git/hooks/pre-commit-hook.sh"
                "${CMAKE_CURRENT_LIST_DIR}/.git/hooks/pre-commit")
    message(STATUS "[ZonalECU-FWv2] Installed Git pre-commit hook (.git/hooks/pre-commit)")
endif()

# ==============================================================================
# Parse component build toggles from FW-Common/conf/FW-Config.h + board Config-*.h
# ==============================================================================
set(FW_CONFIG_DIR "${CMAKE_CURRENT_LIST_DIR}/../FW-Common/conf")
set(FW_CONFIG_HEADER "${FW_CONFIG_DIR}/FW-Config.h")
set(FW_BOARD_CONFIG_HEADER "${FW_CONFIG_DIR}/Config-ESP32.h")
if(DEFINED ENV{IDF_TARGET} AND "$ENV{IDF_TARGET}" STREQUAL "esp32s3")
    set(FW_BOARD_CONFIG_HEADER "${FW_CONFIG_DIR}/Config-ESP32S3.h")
elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
    file(READ "${CMAKE_CURRENT_LIST_DIR}/sdkconfig" SDKCONFIG_CONTENT)
    if(SDKCONFIG_CONTENT MATCHES "CONFIG_IDF_TARGET=\"esp32s3\"")
        set(FW_BOARD_CONFIG_HEADER "${FW_CONFIG_DIR}/Config-ESP32S3.h")
    endif()
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FW_CONFIG_HEADER}" "${FW_BOARD_CONFIG_HEADER}")
file(READ "${FW_CONFIG_HEADER}" FW_CONFIG_CONTENT)
file(READ "${FW_BOARD_CONFIG_HEADER}" FW_BOARD_CONFIG_CONTENT)
string(APPEND FW_CONFIG_CONTENT "\n" "${FW_BOARD_CONFIG_CONTENT}")

set(ZE_BUILD_SPI_B OFF)
if(FW_CONFIG_CONTENT MATCHES "(^|\n)[ \t]*#define[ \t]+ZE_SUPPORT_SPI_B_EN[ \t]+ENABLED([ \t\r\n]|/\\*|//|$)")
    set(ZE_BUILD_SPI_B ON)
endif()

set(ZE_BUILD_W5500_B OFF)
if(ZE_BUILD_SPI_B AND FW_CONFIG_CONTENT MATCHES "(^|\n)[ \t]*#define[ \t]+ZE_SUPPORT_W5500_B_EN[ \t]+ENABLED([ \t\r\n]|/\\*|//|$)")
    set(ZE_BUILD_W5500_B ON)
endif()

set(ZE_BUILD_FRONT_ECU OFF)
if(FW_CONFIG_CONTENT MATCHES "(^|\n)[ \t]*#define[ \t]+ZE_BUILD_FRONT_ECU_ESP32(S3)?_EN[ \t]+ENABLED([ \t\r\n]|/\\*|//|$)")
    set(ZE_BUILD_FRONT_ECU ON)
endif()

set(ZE_BUILD_BACK_ECU_S3 OFF)
if(FW_CONFIG_CONTENT MATCHES "(^|\n)[ \t]*#define[ \t]+ZE_BUILD_BACK_ECU_ESP32S3_EN[ \t]+ENABLED([ \t\r\n]|/\\*|//|$)")
    set(ZE_BUILD_BACK_ECU_S3 ON)
endif()

set(ZE_BUILD_CAN OFF)
if(FW_CONFIG_CONTENT MATCHES "(^|\n)[ \t]*#define[ \t]+ZE_SUPPORT_TWAI_EN[ \t]+ENABLED([ \t\r\n]|/\\*|//|$)")
    set(ZE_BUILD_CAN ON)
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Enforce strict compiler warnings as errors (Layer 2: Build Gatekeeper)
idf_build_set_property(COMPILE_OPTIONS "-Werror=unused-function" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Werror=unused-variable" APPEND)

project(ZonalECU-FWv2)

# ==============================================================================
# Auto-generate ZE_FILE_ID and SourceLists.txt for all C sources (Column 130)
# ==============================================================================
set(SOURCE_LIST_FILE "${CMAKE_CURRENT_LIST_DIR}/main/SourceLists.txt")
file(WRITE "${SOURCE_LIST_FILE}" "# ZE File ID Lookup Table (Auto-generated) #######################################################################################\n\n")

set(ALL_PROJECT_DIRS "${CMAKE_CURRENT_LIST_DIR}/main" ${EXTRA_COMPONENT_DIRS})

foreach(proj_dir ${ALL_PROJECT_DIRS})
    file(GLOB_RECURSE dir_srcs LIST_DIRECTORIES false "${proj_dir}/*.c")
    list(FILTER dir_srcs EXCLUDE REGEX "/\\.template/")

    foreach(src_file ${dir_srcs})
        file(RELATIVE_PATH rel_path "${CMAKE_CURRENT_LIST_DIR}" "${src_file}")
        string(SHA256 file_hash "${rel_path}")
        string(SUBSTRING "${file_hash}" 0 4 file_id_hex)

        set_source_files_properties("${src_file}"
            DIRECTORY "${proj_dir}"
            PROPERTIES
            COMPILE_DEFINITIONS "ZE_FILE_ID=0x${file_id_hex}"
        )

        file(APPEND "${SOURCE_LIST_FILE}" "0x${file_id_hex} : ${rel_path}\n")
    endforeach()
endforeach()

