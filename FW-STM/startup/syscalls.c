/********************************************************************************************************************************
 * @file syscalls.c
 * @ingroup ZonalECU_FWv2_STM
 * @brief Minimal newlib-nano syscall stubs for bare-metal STM32F103C8T6.
 ********************************************************************************************************************************/

#include <stdint.h>

int _close(int file) {
    (void)file;
    return -1;
}

int _lseek(int file, int ptr, int dir) {
    (void)file;
    (void)ptr;
    (void)dir;
    return 0;
}

int _read(int file, char *p_ptr, int len) {
    (void)file;
    (void)p_ptr;
    (void)len;
    return 0;
}

int _write(int file, char *p_ptr, int len) {
    (void)file;
    (void)p_ptr;
    return len;
}