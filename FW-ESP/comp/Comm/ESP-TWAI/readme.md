# ESP-TWAI

Bare-metal TWAI (CAN 2.0A / 2.0B) driver implemented directly over ESP-IDF LL (`hal/twai_ll.h`) with zero FreeRTOS dependency (protected by C11 atomic spinlock `ze_atomic_bool_t`). Supports both `esp32` and `esp32s3`.

## Features
- **CAN 2.0A (11-bit) & 2.0B (29-bit)**: Data and Remote (RTR) frames via `ze_twai_frame_t`.
- **Operating Modes**: Normal, No-ACK, Listen-Only, and Loopback.
- **Bitrates**: `25K`, `50K`, `100K`, `125K`, `250K`, `500K`, `800K`, `1000K` bps (80 MHz APB).
- **Hardware Control**: Acceptance filter (`ZE_TWAI_FilterSet`), Bus-Off recovery (`ZE_TWAI_BusRecover`), RX FIFO drain (`ZE_TWAI_RxClear`), TX abort (`ZE_TWAI_TxAbort`), and live diagnostics (`ZE_TWAI_InfoRead`).

---

## Examples

### 1. Initialize & Open TWAI (500 kbps)
```c
#include "Comm/ESP-TWAI/TWAI.h"

static ze_twai_instance_t s_twai_ctrl = {0};

static const ze_twai_conf_t s_twai_conf = {
    .pin = {
        .ctx = 27, /* CAN TX GPIO */
        .crx = 26, /* CAN RX GPIO */
    },
    .bit_rate        = ZE_TWAI_BITRATE_500K,
    .mode            = ZE_TWAI_MODE_NORMAL,
    .filter          = {.acc_code = 0U, .acc_mask = ZE_TWAI_FILTER_ACCEPT_ALL, .single_filter = true},
    .triple_sampling = false,
    .tx_timeout_ms   = 50U,
    .lock_timeout_us = 100000U,
};

ze_err_t err = ZE_TWAI_Open(&s_twai_ctrl, &s_twai_conf);
```

### 2. Transmit CAN 2.0A (11-bit) & CAN 2.0B (29-bit) Frames
```c
/* CAN 2.0A Standard Frame */
ze_twai_frame_t tx_std = {
    .identifier = 0x123U,
    .id_format  = ZE_TWAI_ID_STD,
    .frame_type = ZE_TWAI_FRAME_DATA,
    .tx_mode    = ZE_TWAI_TX_NORMAL,
    .dlc        = 4U,
    .data.u8    = {0xDE, 0xAD, 0xBE, 0xEF},
};
err = ZE_TWAI_FrameSend(&s_twai_ctrl, &tx_std);

/* CAN 2.0B Extended Frame */
ze_twai_frame_t tx_ext = {
    .identifier = 0x18FEF100UL,
    .id_format  = ZE_TWAI_ID_EXT,
    .frame_type = ZE_TWAI_FRAME_DATA,
    .tx_mode    = ZE_TWAI_TX_NORMAL,
    .dlc        = 8U,
    .data.u8    = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U},
};
err = ZE_TWAI_FrameSend(&s_twai_ctrl, &tx_ext);
```

### 3. Receive Frames (Non-Blocking)
```c
ze_twai_frame_t rx_frame = {0};

while (ZE_SUCCESS == ZE_TWAI_FrameReceive(&s_twai_ctrl, &rx_frame)) {
    /* rx_frame.identifier, rx_frame.id_format, rx_frame.dlc, rx_frame.data.u8 */
}
```

### 4. Diagnostics & Bus-Off Recovery
```c
ze_twai_info_t info = {0};

if (ZE_SUCCESS == ZE_TWAI_InfoRead(&s_twai_ctrl, &info)) {
    if (info.is_bus_off) {
        (void)ZE_TWAI_BusRecover(&s_twai_ctrl);
    }
    if (info.is_rx_overrun) {
        (void)ZE_TWAI_RxClear(&s_twai_ctrl);
    }
}
```

### 5. Close TWAI
```c
(void)ZE_TWAI_Close(&s_twai_ctrl);
```
