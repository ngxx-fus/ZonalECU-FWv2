#!/usr/bin/env python3
"""
Test script for STM32F103C8T6 exterior lights over Classical CAN (SocketCAN).

Encodes `ze_can_light_ctrl_t` frames (Lights.h) and transmits periodically (< 300 ms)
so the STM32 hold timeout (ZE_CAN_REACT_TIME_MS + ZE_CAN_REACT_TIME_DELTA_MS) stays active.
"""

from __future__ import annotations

import argparse
import socket
import struct
import sys
import time

from can_classic_analyzer import (
    CAN_FRAME_SIZE,
    CanPacket,
    Colors,
    bring_interface_up,
    discover_can_interfaces,
    format_rx_frame,
    open_can_socket,
    send_can_packet,
)

ZE_LIGHT_ON = 0xA
ZE_LIGHT_OFF = 0x5

PRESETS: dict[str, dict[str, bool]] = {
    "left": {"left_turn": True},
    "right": {"right_turn": True},
    "hazard": {"left_turn": True, "right_turn": True},
    "fog": {"fog": True},
    "brake": {"brake": True},
    "low": {"low_beam": True},
    "high": {"high_beam": True},
    "all": {
        "left_turn": True,
        "right_turn": True,
        "brake": True,
        "fog": True,
        "high_beam": True,
        "low_beam": True,
    },
    "off": {},
}


def pack_light_ctrl(
    *,
    left_turn: bool = False,
    right_turn: bool = False,
    brake: bool = False,
    fog: bool = False,
    high_beam: bool = False,
    low_beam: bool = False,
    crc8: int = 0,
) -> bytes:
    """Pack ze_can_light_ctrl_t into 4 little-endian bytes."""
    nibbles = (
        ZE_LIGHT_ON if left_turn else ZE_LIGHT_OFF,
        ZE_LIGHT_ON if right_turn else ZE_LIGHT_OFF,
        ZE_LIGHT_ON if brake else ZE_LIGHT_OFF,
        ZE_LIGHT_ON if fog else ZE_LIGHT_OFF,
        ZE_LIGHT_ON if high_beam else ZE_LIGHT_OFF,
        ZE_LIGHT_ON if low_beam else ZE_LIGHT_OFF,
    )
    word = 0
    for idx, val in enumerate(nibbles):
        word |= (val & 0xF) << (idx * 4)
    word |= (crc8 & 0xFF) << 24
    return struct.pack("<I", word)


def run_self_test() -> None:
    """Verify bitfield packing against ze_can_light_ctrl_t layout."""
    assert pack_light_ctrl() == b"\x55\x55\x55\x00"
    assert pack_light_ctrl(left_turn=True) == b"\x5A\x55\x55\x00"
    assert pack_light_ctrl(right_turn=True) == b"\xA5\x55\x55\x00"
    assert pack_light_ctrl(left_turn=True, right_turn=True) == b"\xAA\x55\x55\x00"
    assert pack_light_ctrl(left_turn=True, low_beam=True) == b"\x5A\x55\xA5\x00"
    print("[OK] pack_light_ctrl self-test passed.")


def drain_rx(sock: socket.socket, iface: str, colors: Colors) -> None:
    """Print all pending RX frames without blocking."""
    sock.setblocking(False)
    try:
        while True:
            try:
                frame = sock.recv(CAN_FRAME_SIZE)
            except BlockingIOError:
                break
            line, _ = format_rx_frame(iface, frame, colors)
            if line:
                print(line)
    finally:
        sock.settimeout(0.5)


def main() -> int:
    parser = argparse.ArgumentParser(description="Send STM32 CAN light control test frames.")
    parser.add_argument(
        "--mode",
        choices=[*PRESETS.keys(), "sweep"],
        default="left",
        help="Light preset to send, or 'sweep' to cycle through all presets (default: left).",
    )
    parser.add_argument("--can-id", default="123", help="Hex CAN ID (default: 123).")
    parser.add_argument("-i", "--iface", default="auto", help="SocketCAN interface (default: auto).")
    parser.add_argument("-b", "--bitrate", type=int, default=500000, help="CAN bitrate (default: 500000).")
    parser.add_argument("--interval", type=float, default=0.1, help="TX period in seconds (default: 0.1).")
    parser.add_argument("--step-sec", type=float, default=2.0, help="Seconds per step in sweep mode (default: 2.0).")
    parser.add_argument("--self-test", action="store_true", help="Run offline encoding self-test and exit.")
    args = parser.parse_args()

    if args.self_test:
        run_self_test()
        return 0

    can_id = int(args.can_id, 16)
    is_ext = can_id > 0x7FF
    colors = Colors(sys.stdout.isatty())

    if args.iface == "auto":
        ifaces = discover_can_interfaces("can0")
        if not ifaces:
            print(colors.err("[ERR] No SocketCAN interface found."), file=sys.stderr)
            return 1
        iface = ifaces[0]
    else:
        iface = args.iface

    if not bring_interface_up(iface, args.bitrate, listen_only=False, colors=colors):
        return 1

    sequence = ["left", "right", "hazard", "low", "high", "fog", "brake", "all", "off"]
    steps = sequence if args.mode == "sweep" else [args.mode]

    sock = open_can_socket(iface, filters=[])
    try:
        print(colors.info(f"Sending '{args.mode}' on {iface} (ID=0x{can_id:X}, interval={args.interval}s). Ctrl+C to stop."))
        while True:
            for name in steps:
                pkt = CanPacket(can_id=can_id, dlc=4, data=pack_light_ctrl(**PRESETS[name]), is_extended=is_ext)
                print(colors.ok(f"[{name}] -> {pkt.data.hex(' ').upper()}"))
                step_end = time.monotonic() + args.step_sec
                while True:
                    send_can_packet(sock, iface, pkt, colors)
                    time.sleep(args.interval)
                    drain_rx(sock, iface, colors)
                    if args.mode == "sweep" and time.monotonic() >= step_end:
                        break
    except KeyboardInterrupt:
        print(colors.dim("\nStopped (STM32 lights will return to default OFF after 300 ms)."))
        return 0
    finally:
        sock.close()


if __name__ == "__main__":
    raise SystemExit(main())
