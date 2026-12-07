cmake_minimum_required(VERSION 3.22)

project(ZonalECU_FWv2_STM C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ==============================================================================
# Auto-discover all C sources & header directories under comp/, main/, startup/
# ==============================================================================
file(GLOB_RECURSE STM_COMP_SRCS "${CMAKE_CURRENT_LIST_DIR}/comp/*.c")
list(FILTER STM_COMP_SRCS EXCLUDE REGEX "/\\.template/")

file(GLOB_RECURSE STM_MAIN_SRCS "${CMAKE_CURRENT_LIST_DIR}/main/*.c")
file(GLOB_RECURSE STM_STARTUP_SRCS "${CMAKE_CURRENT_LIST_DIR}/startup/*.c" "${CMAKE_CURRENT_LIST_DIR}/startup/*.s")

file(GLOB_RECURSE STM_ALL_HEADERS "${CMAKE_CURRENT_LIST_DIR}/comp/*.h" "${CMAKE_CURRENT_LIST_DIR}/main/*.h")
set(STM_INCLUDE_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/comp"
    "${CMAKE_CURRENT_LIST_DIR}/main"
    "${CMAKE_CURRENT_LIST_DIR}/Drivers/CMSIS/Include"
    "${CMAKE_CURRENT_LIST_DIR}/Drivers/CMSIS/Device/ST/STM32F1xx/Include"
)
foreach(hdr ${STM_ALL_HEADERS})
    get_filename_component(hdr_dir "${hdr}" DIRECTORY)
    list(APPEND STM_INCLUDE_DIRS "${hdr_dir}")
endforeach()
list(REMOVE_DUPLICATES STM_INCLUDE_DIRS)
list(SORT STM_INCLUDE_DIRS)

# ==============================================================================
# Auto-generate ZE_FILE_ID and main/SourceLists.txt (aligned with FW-ESP)
# ==============================================================================
set(SOURCE_LIST_FILE "${CMAKE_CURRENT_LIST_DIR}/main/SourceLists.txt")
file(WRITE "${SOURCE_LIST_FILE}" "# ZE File ID Lookup Table (Auto-generated) #######################################################################################\n\n")

set(ALL_C_SRCS ${STM_MAIN_SRCS} ${STM_COMP_SRCS})
foreach(src_file ${ALL_C_SRCS})
    file(RELATIVE_PATH rel_path "${CMAKE_CURRENT_LIST_DIR}" "${src_file}")
    string(SHA256 file_hash "${rel_path}")
    string(SUBSTRING "${file_hash}" 0 4 file_id_hex)
    set_source_files_properties("${src_file}" PROPERTIES COMPILE_DEFINITIONS "ZE_FILE_ID=0x${file_id_hex}")
    file(APPEND "${SOURCE_LIST_FILE}" "0x${file_id_hex} : ${rel_path}\n")
endforeach()

set(ELF_TARGET "${PROJECT_NAME}.elf")
add_executable(${ELF_TARGET}
    ${STM_MAIN_SRCS}
    ${STM_COMP_SRCS}
    ${STM_STARTUP_SRCS}
)

target_include_directories(${ELF_TARGET} PRIVATE ${STM_INCLUDE_DIRS})
target_compile_definitions(${ELF_TARGET} PRIVATE STM32F103xB)
target_compile_options(${ELF_TARGET} PRIVATE -Os -g3 -Werror=unused-function -Werror=unused-variable)
set(STM_LINKER_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/STM32F103C8Tx_FLASH.ld")
set_property(TARGET ${ELF_TARGET} APPEND PROPERTY LINK_DEPENDS "${STM_LINKER_SCRIPT}")
target_link_options(${ELF_TARGET} PRIVATE
    -T "${STM_LINKER_SCRIPT}"
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.map
)
set_target_properties(${ELF_TARGET} PROPERTIES
    LINK_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/STM32F103C8Tx_FLASH.ld"
)

add_custom_command(TARGET ${ELF_TARGET} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${ELF_TARGET}> ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.bin
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${ELF_TARGET}> ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.hex
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${ELF_TARGET}>
    COMMENT "Generating .bin / .hex and reporting STM32F103C8T6 memory usage"
)
