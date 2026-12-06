# ETH-W5500

Low-level hardware driver for the WIZnet W5500 Ethernet controller over bare-metal `ESP-SPI` (hybrid CPU FIFO + GDMA Channel 0).

## Architecture
- **Zero Dynamic Heap**: Uses statically allocated control blocks (`ze_w5500_instance_t`) with 4-byte aligned DRAM frame buffers (`ze_w5500_frame_buf_t`) for uninterrupted GDMA bursts.
- **Hybrid SPI Transfer**:
  - 1/2/4-byte fixed register accesses (`ZE_W5500_RegRead8/16/32`, `RegWrite8/16/32`) use small stack buffers on the `ESP-SPI` CPU FIFO fast path.
  - Variable-length burst accesses (`ZE_W5500_RegReadBuf`, `RegWriteBuf`, up to 1500 bytes) automatically engage GDMA when total SPI frame size exceeds 64 bytes.
- **Bare-Metal & RTOS Safe**: Per-instance locking via `ESP-Mutex`, hardware reset/interrupt control via `ESP-GPIO`, and optional callback registration (`ZE_W5500_CallbackSet`).

## Files
- `W5500_Regs.h`: Common registers, Socket `0..7` registers, BSB selectors, command/status/PHY bitmasks, and BSB helpers.
- `Eth_W5500.h` / `Eth_W5500.c`: Driver configuration, static instance control block, and public `ZE_W5500_*` APIs.
- `All.h`: Umbrella include header.
