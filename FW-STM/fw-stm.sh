#!/usr/bin/env bash
# ==============================================================================
# FW-STM Helper Script (Linux / macOS)
# Usage:
#   ./fw-stm.sh build         Configure and build STM32F103 firmware
#   ./fw-stm.sh flash         Flash firmware to STM32F103 via ST-Link
#   ./fw-stm.sh build flash   Build then flash in one step
#   ./fw-stm.sh clean         Remove build directory
# ==============================================================================

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
BIN_FILE="${BUILD_DIR}/ZonalECU_FWv2_STM.bin"
FLASH_BASE_ADDR="0x08000000"
SWD_FREQ_KHZ="400"

RED='\033[0;31m'
YELLOW='\033[1;33m'
GREEN='\033[0;32m'
CYAN='\033[0;36m'
NC='\033[0m'

print_install_hint() {
    local tool="$1"
    echo -e "${RED}[ERROR] Missing required tool/component: '${tool}'!${NC}" >&2
    case "${tool}" in
        arm-none-eabi-gcc)
            echo -e "${YELLOW}  Install ARM GCC toolchain:${NC}" >&2
            echo "    Void Linux    : sudo xbps-install -S cross-arm-none-eabi-gcc" >&2
            echo "    Ubuntu/Debian : sudo apt update && sudo apt install -y gcc-arm-none-eabi libnewlib-arm-none-eabi" >&2
            echo "    Arch Linux    : sudo pacman -S arm-none-eabi-gcc arm-none-eabi-newlib" >&2
            echo "    macOS         : brew install --cask gcc-arm-embedded" >&2
            ;;
        cmake)
            echo -e "${YELLOW}  Install CMake:${NC}" >&2
            echo "    Void Linux    : sudo xbps-install -S cmake" >&2
            echo "    Ubuntu/Debian : sudo apt install -y cmake" >&2
            echo "    Arch Linux    : sudo pacman -S cmake" >&2
            echo "    macOS         : brew install cmake" >&2
            ;;
        make)
            echo -e "${YELLOW}  Install GNU Make:${NC}" >&2
            echo "    Void Linux    : sudo xbps-install -S make" >&2
            echo "    Ubuntu/Debian : sudo apt install -y make" >&2
            echo "    Arch Linux    : sudo pacman -S make" >&2
            ;;
        st-flash)
            echo -e "${YELLOW}  Install ST-Link CLI (stlink):${NC}" >&2
            echo "    Void Linux    : sudo xbps-install -S stlink" >&2
            echo "    Ubuntu/Debian : sudo apt install -y stlink-tools" >&2
            echo "    Arch Linux    : sudo pacman -S stlink" >&2
            echo "    macOS         : brew install stlink" >&2
            ;;
    esac
}

require_tools() {
    local missing=0
    for tool in "$@"; do
        if ! command -v "${tool}" > /dev/null 2>&1; then
            print_install_hint "${tool}"
            missing=1
        fi
    done
    if [ "${missing}" -ne 0 ]; then
        echo -e "${RED}[ABORT] Please install the missing component(s) above and retry.${NC}" >&2
        exit 1
    fi
}

do_build() {
    require_tools arm-none-eabi-gcc cmake make
    echo -e "${CYAN}[BUILD] Configuring and building FW-STM...${NC}"
    cmake -S "${SCRIPT_DIR}" -B "${BUILD_DIR}" -DCMAKE_TOOLCHAIN_FILE="${SCRIPT_DIR}/arm-toolchain.cmake"
    cmake --build "${BUILD_DIR}" -j"$(nproc 2>/dev/null || echo 4)"
    if [ ! -f "${BIN_FILE}" ]; then
        echo -e "${RED}[ERROR] Build failed: missing ${BIN_FILE}${NC}" >&2
        exit 1
    fi
    echo -e "${GREEN}[OK] Build succeeded: ${BIN_FILE}${NC}"
}

do_flash() {
    require_tools st-flash
    if [ ! -f "${BIN_FILE}" ]; then
        echo -e "${YELLOW}[INFO] Firmware binary not found. Building first...${NC}"
        do_build
    fi

    echo -e "${CYAN}[FLASH] Writing ${BIN_FILE} @ ${FLASH_BASE_ADDR} (SWD ${SWD_FREQ_KHZ} kHz)...${NC}"
    if ! st-flash --freq="${SWD_FREQ_KHZ}" --reset write "${BIN_FILE}" "${FLASH_BASE_ADDR}"; then
        echo -e "${YELLOW}[RETRY] Retrying with sudo (if USB permissions require root)...${NC}"
        sudo st-flash --freq="${SWD_FREQ_KHZ}" --reset write "${BIN_FILE}" "${FLASH_BASE_ADDR}"
    fi
    echo -e "${GREEN}[OK] Flash verified!${NC}"
}

do_clean() {
    if [ -d "${BUILD_DIR}" ]; then
        rm -rf "${BUILD_DIR}"
        echo -e "${GREEN}[OK] Cleaned ${BUILD_DIR}${NC}"
    else
        echo -e "${YELLOW}[INFO] Nothing to clean (${BUILD_DIR} does not exist).${NC}"
    fi
}

usage() {
    cat <<EOF
Usage: $0 <command> [command...]
Commands:
  build   Configure and build STM32F103 firmware
  flash   Flash firmware via ST-Link (builds first if missing)
  clean   Remove FW-STM/build directory
  help    Show this help message
EOF
}

if [ "$#" -eq 0 ]; then
    usage
    exit 1
fi

for cmd in "$@"; do
    case "${cmd}" in
        build) do_build ;;
        flash) do_flash ;;
        clean) do_clean ;;
        -h|--help|help) usage ;;
        *)
            echo -e "${RED}[ERROR] Unknown command: '${cmd}'${NC}" >&2
            usage
            exit 1
            ;;
    esac
done
