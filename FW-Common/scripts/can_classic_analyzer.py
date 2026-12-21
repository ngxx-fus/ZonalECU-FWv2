#!/usr/bin/env python3
"""
CAN Classic Analyzer (Linux SocketCAN).

Features:
    - Auto-detects available SocketCAN interfaces (e.g., can0, slcan0, vcan0).
    - Survives USB-CAN unplug/replug, interface down, and bus errors:
      reports signal/device loss and automatically re-detects and resumes.
    - Decodes Classical CAN data, RTR, Extended (29-bit), and Error frames.
    - Supports --listen-only [on|off] and --send-packet [ID][DLC][DATA].

Supported args:
    --listen-only   '[Oo][NnFf][\\0Ff]' (on/off, default: on unless --send-packet is set)
    --send-packet   [ID][DLC][DATA] (e.g., 123#11223344, 123:4:11223344, 123#4#11223344)
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from datetime import datetime
import errno
import fcntl
import json
import os
from pathlib import Path
import re
import signal
import socket
import struct
import subprocess
import sys
import time
from typing import NoReturn


# Linux <linux/can.h>, <linux/if_arp.h>, & <linux/usbdevice_fs.h> constants
ARPHRD_CAN = 280
IFF_UP = 0x1
USBDEVFS_RESET = (ord("U") << 8) | 20

CAN_EFF_FLAG = getattr(socket, "CAN_EFF_FLAG", 0x80000000)
CAN_RTR_FLAG = getattr(socket, "CAN_RTR_FLAG", 0x40000000)
CAN_ERR_FLAG = getattr(socket, "CAN_ERR_FLAG", 0x20000000)
CAN_SFF_MASK = getattr(socket, "CAN_SFF_MASK", 0x000007FF)
CAN_EFF_MASK = getattr(socket, "CAN_EFF_MASK", 0x1FFFFFFF)
CAN_ERR_MASK = getattr(socket, "CAN_ERR_MASK", 0x1FFFFFFF)

CAN_FRAME_FMT = "=IB3x8s"
CAN_FRAME_SIZE = struct.calcsize(CAN_FRAME_FMT)
CAN_FILTER_FMT = "=II"

SYS_CLASS_NET = Path("/sys/class/net")
UsbAdapterIdentity = tuple[Path, str, str, str, str]
LISTEN_ONLY_RE = re.compile(r"^[Oo](?:[Nn]|[Ff]{2})$")
STANDARD_CAN_BITRATES = (500000, 250000, 1000000, 125000, 100000, 50000, 20000, 10000)


@dataclass(frozen=True)
class CanPacket:
    """Parsed Classical CAN frame specification."""

    can_id: int
    dlc: int
    data: bytes
    is_extended: bool = False
    is_rtr: bool = False

    def to_raw_frame(self) -> bytes:
        """Pack into a 16-byte Linux struct can_frame."""
        raw_id = self.can_id & (CAN_EFF_MASK if self.is_extended else CAN_SFF_MASK)
        if self.is_extended:
            raw_id |= CAN_EFF_FLAG
        if self.is_rtr:
            raw_id |= CAN_RTR_FLAG
        padded = self.data.ljust(8, b"\x00")[:8]
        return struct.pack(CAN_FRAME_FMT, raw_id, self.dlc, padded)


class Colors:
    """ANSI terminal colors."""

    def __init__(self, enabled: bool) -> None:
        self.enabled = enabled

    def _wrap(self, code: str, text: str) -> str:
        return f"\033[{code}m{text}\033[0m" if self.enabled else text

    def info(self, text: str) -> str:
        return self._wrap("36", text)

    def ok(self, text: str) -> str:
        return self._wrap("32", text)

    def warn(self, text: str) -> str:
        return self._wrap("33", text)

    def err(self, text: str) -> str:
        return self._wrap("31", text)

    def dim(self, text: str) -> str:
        return self._wrap("90", text)

    def tx(self, text: str) -> str:
        return self._wrap("35", text)


def now_str() -> str:
    """Return formatted local timestamp with millisecond precision."""
    return datetime.now().strftime("%H:%M:%S.%f")[:-3]


def parse_listen_only(value: str) -> bool:
    """Parse --listen-only argument matching on/off (case-insensitive)."""
    if not LISTEN_ONLY_RE.match(value.strip()):
        raise argparse.ArgumentTypeError(
            f"Invalid --listen-only value '{value}'. Expected 'on' or 'off'."
        )
    return value.strip().lower() == "on"


def parse_bitrate(value: str) -> int | str:
    """Parse --bitrate as positive integer bps or 'auto'."""
    text = value.strip().lower()
    if text == "auto":
        return "auto"
    try:
        bps = int(text, 10)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(
            f"Invalid --bitrate '{value}'. Use a positive integer (e.g., 500000) or 'auto'."
        ) from exc
    if bps <= 0:
        raise argparse.ArgumentTypeError(f"Bitrate must be > 0, got {bps}.")
    return bps


def parse_positive_float(value: str) -> float:
    """Parse a strictly positive floating-point duration in seconds."""
    try:
        num = float(value)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"Invalid numeric value '{value}'.") from exc
    if num <= 0.0:
        raise argparse.ArgumentTypeError(f"Value must be > 0, got {num}.")
    return num


def parse_can_id(raw_id: str) -> tuple[int, bool]:
    """Parse hex CAN ID string and return (can_id, is_extended)."""
    id_str = raw_id.strip()
    id_hex = id_str[2:] if id_str.lower().startswith("0x") else id_str
    if not id_hex or not re.fullmatch(r"[0-9a-fA-F]+", id_hex):
        raise argparse.ArgumentTypeError(f"Invalid CAN ID '{raw_id}'.")
    can_id = int(id_hex, 16)
    is_extended = len(id_hex) > 3 or can_id > CAN_SFF_MASK
    if can_id > CAN_EFF_MASK:
        raise argparse.ArgumentTypeError(f"CAN ID 0x{can_id:X} exceeds 29-bit range.")
    return can_id, is_extended


def parse_send_packet(raw: str) -> CanPacket:
    """
    Parse --send-packet in [ID][DLC][DATA] or cansend-style formats.

    Supported formats:
        - ID#DATA             (e.g., 123#11223344)
        - ID#DLC#DATA         (e.g., 123#4#11223344)
        - ID:DLC:DATA         (e.g., 123:4:11223344)
        - ID:DATA             (e.g., 123:11223344)
        - ID#R[len]           (RTR frame, e.g., 123#R or 123#R4)
    """
    text = raw.strip()
    if "#" in text:
        parts = text.split("#")
    elif ":" in text:
        parts = text.split(":")
    else:
        parts = text.split()

    if len(parts) not in (2, 3):
        raise argparse.ArgumentTypeError(
            f"Invalid --send-packet '{raw}'. Use ID#DATA, ID#DLC#DATA, or ID:DLC:DATA."
        )

    can_id, is_extended = parse_can_id(parts[0])

    explicit_dlc: int | None = None
    data_str = parts[-1].strip()
    if len(parts) == 3:
        try:
            explicit_dlc = int(parts[1].strip(), 0)
        except ValueError as exc:
            raise argparse.ArgumentTypeError(f"Invalid DLC '{parts[1]}'.") from exc
        if not 0 <= explicit_dlc <= 8:
            raise argparse.ArgumentTypeError(f"DLC {explicit_dlc} must be between 0 and 8.")

    if data_str.upper().startswith("R"):
        rtr_len_str = data_str[1:]
        dlc = explicit_dlc if explicit_dlc is not None else (int(rtr_len_str) if rtr_len_str else 0)
        if not 0 <= dlc <= 8:
            raise argparse.ArgumentTypeError(f"RTR DLC {dlc} must be between 0 and 8.")
        return CanPacket(can_id=can_id, dlc=dlc, data=b"", is_extended=is_extended, is_rtr=True)

    clean_hex = re.sub(r"[\s:._-]", "", data_str)
    if len(clean_hex) % 2 != 0 or (clean_hex and not re.fullmatch(r"[0-9a-fA-F]+", clean_hex)):
        raise argparse.ArgumentTypeError(f"Invalid hex payload '{data_str}'.")

    payload = bytes.fromhex(clean_hex) if clean_hex else b""
    if len(payload) > 8:
        raise argparse.ArgumentTypeError(f"Payload length {len(payload)} exceeds 8 bytes.")

    dlc = explicit_dlc if explicit_dlc is not None else len(payload)
    if explicit_dlc is not None and len(payload) > explicit_dlc:
        raise argparse.ArgumentTypeError(
            f"Payload has {len(payload)} bytes, exceeding specified DLC {explicit_dlc}."
        )

    return CanPacket(can_id=can_id, dlc=dlc, data=payload, is_extended=is_extended)


def parse_can_filter(raw: str) -> tuple[int, int]:
    """Parse <can_id>:<can_mask> hex filter."""
    if ":" not in raw:
        raise argparse.ArgumentTypeError(f"Filter '{raw}' must be in <id>:<mask> hex format.")
    id_s, mask_s = raw.split(":", 1)
    try:
        can_id = int(id_s, 16)
        can_mask = int(mask_s, 16)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"Invalid hex filter '{raw}'.") from exc
    if len(id_s.removeprefix("0x").removeprefix("0X")) == 8:
        can_id |= CAN_EFF_FLAG
    return can_id, can_mask


def is_can_netdev(iface_path: Path) -> bool:
    """Return True if sysfs netdev entry is a SocketCAN interface (ARPHRD_CAN=280)."""
    type_file = iface_path / "type"
    try:
        return int(type_file.read_text(encoding="utf-8").strip()) == ARPHRD_CAN
    except (OSError, ValueError):
        return False


def is_iface_up(iface: str) -> bool:
    """Return True if the network interface exists and IFF_UP is set."""
    flags_file = SYS_CLASS_NET / iface / "flags"
    try:
        flags = int(flags_file.read_text(encoding="utf-8").strip(), 16)
        return bool(flags & IFF_UP)
    except (OSError, ValueError):
        return False


def discover_can_interfaces(preferred: str) -> list[str]:
    """Discover available CAN interfaces from /sys/class/net."""
    if preferred != "auto":
        iface_path = SYS_CLASS_NET / preferred
        if iface_path.exists() and is_can_netdev(iface_path):
            return [preferred]
        return []

    if not SYS_CLASS_NET.exists():
        return []

    found = [p.name for p in sorted(SYS_CLASS_NET.iterdir()) if is_can_netdev(p)]
    # Prefer physical can* / slcan* over virtual vcan* when auto-selecting.
    found.sort(key=lambda name: (name.startswith("vcan"), name))
    return found


def run_ip_cmd(args: list[str]) -> subprocess.CompletedProcess[str]:
    """Run an `ip` command, falling back to non-interactive `sudo -n` if needed."""
    res = subprocess.run(["ip", *args], capture_output=True, text=True, check=False)
    if res.returncode != 0:
        res_sudo = subprocess.run(["sudo", "-n", "ip", *args], capture_output=True, text=True, check=False)
        if res_sudo.returncode == 0:
            return res_sudo
        # Prefer sudo error only if sudo didn't fail merely due to missing binary
        if "not found" not in res_sudo.stderr.lower():
            return res_sudo if res_sudo.stderr.strip() else res
    return res


def get_configured_bitrate(iface: str) -> int | None:
    """Read already-configured CAN bitrate from `ip -details -json link show`, if any."""
    try:
        res = subprocess.run(
            ["ip", "-details", "-json", "link", "show", iface],
            capture_output=True,
            text=True,
            check=False,
        )
    except OSError:
        return None
    if res.returncode != 0 or not res.stdout.strip():
        return None
    try:
        data = json.loads(res.stdout)
        if not isinstance(data, list) or not data:
            return None
        bittiming = data[0].get("linkinfo", {}).get("info_data", {}).get("bittiming", {})
        bitrate = bittiming.get("bitrate")
        return int(bitrate) if bitrate and int(bitrate) > 0 else None
    except (ValueError, KeyError, TypeError):
        return None


def find_usb_dev_node(iface: str) -> tuple[Path, Path] | None:
    """Resolve (/dev/bus/usb/BBB/DDD, sysfs_usb_dir) for a USB-backed CAN interface."""
    dev_link = SYS_CLASS_NET / iface / "device"
    try:
        resolved = dev_link.resolve(strict=True)
    except OSError:
        return None

    for parent in (resolved, *resolved.parents):
        bus_file = parent / "busnum"
        dev_file = parent / "devnum"
        if bus_file.exists() and dev_file.exists():
            try:
                bus = int(bus_file.read_text(encoding="utf-8").strip())
                dev = int(dev_file.read_text(encoding="utf-8").strip())
                return Path(f"/dev/bus/usb/{bus:03d}/{dev:03d}"), parent
            except (OSError, ValueError):
                return None
    return None


def _read_channel_token(iface_dir: Path) -> str:
    """Return combined dev_port:dev_id token so multi-channel gs_usb adapters are distinct."""
    port = (iface_dir / "dev_port").read_text(encoding="utf-8").strip()
    dev_id_file = iface_dir / "dev_id"
    dev_id = dev_id_file.read_text(encoding="utf-8").strip() if dev_id_file.exists() else ""
    return f"{port}:{dev_id}"


def get_usb_adapter_identity(iface: str) -> UsbAdapterIdentity | None:
    """Identify a USB CAN channel without relying on its network interface name."""
    info = find_usb_dev_node(iface)
    if info is None:
        return None
    usb_node, usb_dir = info
    iface_path = SYS_CLASS_NET / iface
    try:
        device = (iface_path / "device").resolve(strict=True)
        port = _read_channel_token(iface_path)
        vendor = (usb_dir / "idVendor").read_text(encoding="utf-8").strip()
        product = (usb_dir / "idProduct").read_text(encoding="utf-8").strip()
        serial_file = usb_dir / "serial"
        serial = serial_file.read_text(encoding="utf-8").strip() if serial_file.exists() else ""
        # Ensure channel token is unique among sibling netdevs on the same USB interface.
        for peer in (device / "net").iterdir():
            if peer.name != iface and _read_channel_token(peer) == port:
                return None
    except OSError:
        return None
    # Without a serial, only reuse the rate if USB kept the same device address.
    return device, port, vendor, product, f"serial:{serial}" if serial else str(usb_node)


def has_active_sibling_channel(iface: str, sys_usb_dir: Path) -> str | None:
    """Return sibling CAN interface name if another channel on the same USB adapter is UP."""
    if not SYS_CLASS_NET.exists():
        return None
    for entry in SYS_CLASS_NET.iterdir():
        other = entry.name
        if other == iface or not is_can_netdev(entry):
            continue
        other_info = find_usb_dev_node(other)
        if other_info is not None and other_info[1] == sys_usb_dir and is_iface_up(other):
            return other
    return None


def reset_usb_device(iface: str, colors: Colors) -> bool:
    """Issue USBDEVFS_RESET ioctl on the underlying USB device (software unplug/replug)."""
    info = find_usb_dev_node(iface)
    if info is None:
        return False
    usb_node, sys_usb_dir = info

    active_sibling = has_active_sibling_channel(iface, sys_usb_dir)
    if active_sibling is not None:
        print(
            colors.warn(
                f"[{now_str()}] [USB RESET] Skipped for '{iface}': sibling channel '{active_sibling}' is active."
            )
        )
        return False

    # Disable USB autosuspend if writable to prevent future RX URB stalls.
    power_ctrl = sys_usb_dir / "power" / "control"
    try:
        if power_ctrl.exists():
            power_ctrl.write_text("on\n", encoding="utf-8")
    except OSError:
        pass

    try:
        fd = os.open(usb_node, os.O_WRONLY)
    except OSError as exc:
        print(colors.warn(f"[{now_str()}] [USB RESET] Cannot open {usb_node}: {exc.strerror or exc}"))
        return False

    try:
        fcntl.ioctl(fd, USBDEVFS_RESET, 0)
        print(colors.info(f"[{now_str()}] [USB RESET] Reset USB device {usb_node} for '{iface}'"))
        return True
    except OSError as exc:
        print(colors.warn(f"[{now_str()}] [USB RESET] ioctl failed on {usb_node}: {exc.strerror or exc}"))
        return False
    finally:
        os.close(fd)


def set_interface_down(iface: str) -> None:
    """Bring a CAN interface down (best-effort)."""
    run_ip_cmd(["link", "set", iface, "down"])


def set_interface_up(iface: str, bitrate: int, listen_only: bool = False) -> tuple[bool, str]:
    """Bring a CAN interface up with the given bitrate. Returns (ok, error_msg)."""
    cmd = ["link", "set", iface, "up", "type", "can", "bitrate", str(bitrate)]
    if listen_only:
        res = run_ip_cmd([*cmd, "listen-only", "on"])
        if res.returncode == 0:
            return True, ""
        # Some virtual/older drivers do not support `listen-only on`
        if "not supported" not in res.stderr.lower() and "invalid" not in res.stderr.lower():
            return False, (res.stderr or res.stdout).strip() or "permission denied"

    res = run_ip_cmd(cmd)
    if res.returncode == 0:
        return True, ""
    return False, (res.stderr or res.stdout).strip() or "permission denied"


def auto_detect_bitrate(
    iface: str,
    final_listen_only: bool,
    colors: Colors,
    probe_window: float = 0.6,
) -> int | None:
    """
    Probe standard CAN bitrates in listen-only mode until a valid non-error frame arrives.

    Returns the detected bitrate in bps, or None if no traffic was observed.
    """
    candidates = list(STANDARD_CAN_BITRATES)
    configured = get_configured_bitrate(iface)
    if configured and configured in candidates:
        candidates.remove(configured)
        candidates.insert(0, configured)
    elif configured:
        candidates.insert(0, configured)

    print(
        colors.info(
            f"[{now_str()}] [AUTO-BAUD] Probing '{iface}' across {candidates} bps (listen-only)..."
        )
    )

    for br in candidates:
        set_interface_down(iface)
        ok, err_msg = set_interface_up(iface, br, listen_only=True)
        if not ok:
            print(colors.warn(f"[{now_str()}] [AUTO-BAUD] Cannot set {iface} to {br} bps: {err_msg}"))
            return None

        sock: socket.socket | None = None
        matched = False
        try:
            sock = open_can_socket(iface, [], timeout_sec=0.15)
            deadline = time.monotonic() + probe_window
            while time.monotonic() < deadline:
                try:
                    frame = sock.recv(CAN_FRAME_SIZE)
                except socket.timeout:
                    if not is_iface_up(iface):
                        return None
                    continue
                if len(frame) != CAN_FRAME_SIZE:
                    continue
                raw_id, _dlc, _data = struct.unpack(CAN_FRAME_FMT, frame)
                if not (raw_id & CAN_ERR_FLAG):
                    matched = True
                    break
        except OSError:
            return None
        finally:
            if sock is not None:
                sock.close()

        if matched:
            print(colors.ok(f"[{now_str()}] [AUTO-BAUD] Detected {br} bps on '{iface}'!"))
            if not final_listen_only:
                set_interface_down(iface)
                ok, err_msg = set_interface_up(iface, br, listen_only=False)
                if not ok:
                    print(colors.warn(f"[{now_str()}] [WARN] Could not switch {iface} to TX mode: {err_msg}"))
            return br

    set_interface_down(iface)
    return None


def print_down_hints(iface: str, colors: Colors) -> None:
    """Print actionable command hints when a CAN interface is DOWN."""
    script_ref = sys.argv[0] or "FW-Common/scripts/can_classic_analyzer.py"
    configured = get_configured_bitrate(iface)
    suggested_bps = configured or 500000
    print(
        colors.warn(
            f"[{now_str()}] [DOWN] Interface '{iface}' is DOWN"
            + (f" (last bitrate={configured} bps)." if configured else ".")
        )
    )
    print(colors.info("  Hint - Let the analyzer bring it up automatically:"))
    print(f"    python3 {script_ref} -i {iface} -b {suggested_bps}")
    print(f"    python3 {script_ref} -i {iface} -b auto   (auto-detect baudrate if bus has traffic)")
    print(colors.info("  Or bring it up manually:"))
    print(f"    sudo ip link set {iface} up type can bitrate {suggested_bps}")


def bring_interface_up(
    iface: str,
    bitrate: int | str | None,
    listen_only: bool,
    colors: Colors,
) -> bool:
    """Ensure interface is UP, configuring fixed or auto-detected bitrate if requested."""
    if is_iface_up(iface):
        return True
    if bitrate is None:
        return False

    if bitrate == "auto":
        return auto_detect_bitrate(iface, final_listen_only=listen_only, colors=colors) is not None

    ok, err_msg = set_interface_up(iface, int(bitrate), listen_only=listen_only)
    if not ok:
        print(colors.warn(f"[{now_str()}] [WARN] Could not bring up {iface}: {err_msg}"))
        if "broken pipe" in err_msg.lower() and reset_usb_device(iface, colors):
            time.sleep(0.5)
        return False

    print(colors.ok(f"[{now_str()}] [UP] Brought up {iface} @ {bitrate} bps"))
    return is_iface_up(iface)


def open_can_socket(
    iface: str,
    filters: list[tuple[int, int]],
    timeout_sec: float = 0.5,
) -> socket.socket:
    """Open and bind a SocketCAN RAW socket with error frame monitoring."""
    sock = socket.socket(socket.AF_CAN, socket.SOCK_RAW, socket.CAN_RAW)
    try:
        sock.settimeout(timeout_sec)
        # Enable CAN error frames so bus-off / passive / restart are reported.
        sock.setsockopt(
            socket.SOL_CAN_RAW,
            socket.CAN_RAW_ERR_FILTER,
            struct.pack("=I", CAN_ERR_MASK),
        )
        if filters:
            packed_filters = b"".join(struct.pack(CAN_FILTER_FMT, cid, cmask) for cid, cmask in filters)
            sock.setsockopt(socket.SOL_CAN_RAW, socket.CAN_RAW_FILTER, packed_filters)
        sock.bind((iface,))
        return sock
    except Exception:
        sock.close()
        raise


def decode_error_frame(can_id: int, data: bytes) -> str:
    """Return human-readable summary for a Linux SocketCAN error frame."""
    err_class = can_id & CAN_ERR_MASK
    reasons: list[str] = []
    if err_class & 0x00000001:
        reasons.append("TX_TIMEOUT")
    if err_class & 0x00000002:
        reasons.append("LOST_ARBITRATION")
    if err_class & 0x00000004:
        reasons.append(f"CONTROLLER_ERR(0x{data[1]:02X})")
    if err_class & 0x00000008:
        reasons.append(f"PROTOCOL_ERR(0x{data[2]:02X},0x{data[3]:02X})")
    if err_class & 0x00000010:
        reasons.append("TRANSCEIVER_ERR")
    if err_class & 0x00000020:
        reasons.append("NO_ACK")
    if err_class & 0x00000040:
        reasons.append("BUS_OFF")
    if err_class & 0x00000080:
        reasons.append("BUS_ERROR")
    if err_class & 0x00000100:
        reasons.append("RESTARTED")
    if not reasons:
        reasons.append(f"ERR_CLASS=0x{err_class:08X}")
    return ", ".join(reasons)


def format_rx_frame(iface: str, frame: bytes, colors: Colors) -> tuple[str | None, bool]:
    """Format a received 16-byte CAN frame. Returns (formatted_line_or_None, is_error_frame)."""
    raw_id, dlc, data = struct.unpack(CAN_FRAME_FMT, frame)
    dlc = min(dlc, 8)
    payload = data[:dlc]
    hex_bytes = " ".join(f"{b:02X}" for b in payload)

    if raw_id & CAN_ERR_FLAG:
        # Ignore harmless gs_usb Error-Active status notifications (CAN_ERR_CRTL with all-zero data).
        if (raw_id & CAN_ERR_MASK) == 0x00000004 and data == b"\x00" * 8:
            return None, False
        err_desc = decode_error_frame(raw_id, data)
        line = f"[{now_str()}] [{iface}] [ERR] {err_desc} data=[{hex_bytes}]"
        return colors.err(line), True

    is_eff = bool(raw_id & CAN_EFF_FLAG)
    is_rtr = bool(raw_id & CAN_RTR_FLAG)
    can_id = raw_id & (CAN_EFF_MASK if is_eff else CAN_SFF_MASK)
    id_str = f"{can_id:08X}" if is_eff else f"{can_id:03X}"
    flags = ("EFF " if is_eff else "SFF ") + ("RTR" if is_rtr else "   ")
    ascii_str = "".join(chr(b) if 32 <= b < 127 else "." for b in payload)
    line = f"[{now_str()}] [{iface}] {id_str} [{dlc}] {flags}  {hex_bytes:<23} |{ascii_str}|"
    return line, False


def send_can_packet(
    sock: socket.socket,
    iface: str,
    packet: CanPacket,
    colors: Colors,
) -> None:
    """Transmit a single CAN frame and log it."""
    sock.send(packet.to_raw_frame())
    id_str = f"{packet.can_id:08X}" if packet.is_extended else f"{packet.can_id:03X}"
    hex_bytes = " ".join(f"{b:02X}" for b in packet.data[:packet.dlc])
    rtr_tag = " RTR" if packet.is_rtr else ""
    line = f"[{now_str()}] [{iface}] [TX] {id_str} [{packet.dlc}]{rtr_tag}  {hex_bytes}"
    print(colors.tx(line))


class AnalyzerArgParser(argparse.ArgumentParser):
    """ArgumentParser that prints actionable command examples on invalid/missing/extra args."""

    def error(self, message: str) -> NoReturn:
        script_ref = sys.argv[0] or "FW-Common/scripts/can_classic_analyzer.py"
        self.print_usage(sys.stderr)
        print(f"\nError: {message}", file=sys.stderr)
        print(
            "\nSuggested commands:\n"
            f"  python3 {script_ref}                                  # Auto-detect & listen\n"
            f"  python3 {script_ref} -i can0 -b 500000                # Bring up can0 @ 500kbps & listen\n"
            f"  python3 {script_ref} -i can0 -b auto                  # Auto-detect baudrate & listen\n"
            f"  python3 {script_ref} --listen-only off --send-packet 123#11223344\n"
            f"  python3 {script_ref} --send-packet --id=123 --payload=\"Hello from fus!\"\n"
            f"  python3 {script_ref} -h                               # Show full help",
            file=sys.stderr,
        )
        self.exit(2)


def build_arg_parser() -> argparse.ArgumentParser:
    """Construct CLI argument parser."""
    parser = AnalyzerArgParser(
        description="CAN Classic Analyzer with auto-detection, auto-baudrate, and hotplug reconnect."
    )
    parser.add_argument(
        "-i",
        "--interface",
        default="auto",
        help="CAN interface name (e.g., can0, slcan0, vcan0) or 'auto' (default: auto).",
    )
    parser.add_argument(
        "-b",
        "--bitrate",
        type=parse_bitrate,
        default=None,
        metavar="BPS|auto",
        help="Bitrate (bps) or 'auto' to probe standard bitrates when interface is DOWN.",
    )
    parser.add_argument(
        "--listen-only",
        type=parse_listen_only,
        default=None,
        metavar="on|off",
        help="Listen-only mode ('on' or 'off'). Defaults to 'on' unless --send-packet is set.",
    )
    parser.add_argument(
        "--send-packet",
        nargs="?",
        const=True,
        default=None,
        metavar="PACKET",
        help="Send frame(s): PACKET (ID#DATA, ID:DLC:DATA) or flag paired with --id and --payload.",
    )
    parser.add_argument(
        "--id",
        dest="tx_id",
        default=None,
        metavar="HEX_ID",
        help="Hex CAN ID used with --send-packet and --payload (e.g., 123 or 12345678).",
    )
    parser.add_argument(
        "--payload",
        dest="tx_payload",
        default=None,
        metavar="TEXT",
        help="Text payload for --send-packet (auto-split into 8-byte Classical CAN frames).",
    )
    parser.add_argument(
        "--interval",
        type=parse_positive_float,
        default=None,
        help="Repeat interval in seconds for --send-packet (default: send once on connect).",
    )
    parser.add_argument(
        "-f",
        "--filter",
        dest="filters",
        action="append",
        type=parse_can_filter,
        default=[],
        metavar="ID:MASK",
        help="Optional hex CAN filter (repeatable), e.g. -f 123:7FF.",
    )
    parser.add_argument(
        "--poll-interval",
        type=parse_positive_float,
        default=1.0,
        help="Auto-detect retry interval in seconds when disconnected (default: 1.0).",
    )
    parser.add_argument(
        "--signal-timeout",
        type=parse_positive_float,
        default=None,
        help=(
            "Warn if no frames are received for N seconds. Without filters, this may reset "
            "a USB adapter and reconnect, even on a quiet bus. With filters, only warn."
        ),
    )
    parser.add_argument(
        "--no-color",
        action="store_true",
        help="Disable ANSI color output.",
    )
    return parser


def resolve_tx_packets(
    args: argparse.Namespace,
    parser: argparse.ArgumentParser,
) -> list[CanPacket]:
    """Build list of CAN frames to transmit from --send-packet or --id/--payload."""
    if args.send_packet is None and args.tx_id is None and args.tx_payload is None:
        return []

    if isinstance(args.send_packet, str):
        if args.tx_id is not None or args.tx_payload is not None:
            parser.error("Use either --send-packet PACKET or --send-packet --id=... --payload=..., not both.")
        try:
            return [parse_send_packet(args.send_packet)]
        except argparse.ArgumentTypeError as exc:
            parser.error(str(exc))

    if args.tx_id is None or args.tx_payload is None:
        parser.error("--send-packet without PACKET requires both --id and --payload.")

    try:
        can_id, is_extended = parse_can_id(args.tx_id)
    except argparse.ArgumentTypeError as exc:
        parser.error(str(exc))

    raw_bytes = args.tx_payload.encode("utf-8")
    chunks = [raw_bytes[i : i + 8] for i in range(0, len(raw_bytes), 8)] or [b""]
    return [
        CanPacket(can_id=can_id, dlc=len(chunk), data=chunk, is_extended=is_extended)
        for chunk in chunks
    ]


def main() -> int:
    """Run the CAN Classic Analyzer main loop with hotplug recovery."""
    if not hasattr(socket, "AF_CAN"):
        print("Error: SocketCAN (AF_CAN) is only supported on Linux.", file=sys.stderr)
        return 1

    parser = build_arg_parser()
    args = parser.parse_args()
    colors = Colors(enabled=(not args.no_color and sys.stdout.isatty()))

    tx_packets = resolve_tx_packets(args, parser)
    listen_only = args.listen_only if args.listen_only is not None else (not tx_packets)
    if listen_only and tx_packets:
        parser.error("Cannot use --send-packet while --listen-only is 'on'.")

    running = True

    def _handle_stop(_signum: int, _frame: object) -> None:
        nonlocal running
        running = False

    signal.signal(signal.SIGINT, _handle_stop)
    signal.signal(signal.SIGTERM, _handle_stop)

    rx_count = 0
    tx_count = 0
    err_count = 0
    reconnect_count = 0
    waiting_logged = False
    has_connected_once = False
    fallback_bitrates: dict[str | UsbAdapterIdentity, int] = {}

    print(
        colors.info(
            f"[{now_str()}] CAN Classic Analyzer started "
            f"(target={args.interface}, listen_only={'on' if listen_only else 'off'})"
        )
    )

    while running:
        candidates = discover_can_interfaces(args.interface)
        if not candidates:
            if not waiting_logged:
                print(
                    colors.warn(
                        f"[{now_str()}] [NO SIGNAL] No CAN device detected "
                        f"(target={args.interface}). Waiting for device..."
                    )
                )
                waiting_logged = True
            time.sleep(args.poll_interval)
            continue

        iface = candidates[0]
        recovery_key = None
        if args.bitrate is None:
            if args.interface == "auto":
                recovery_key = get_usb_adapter_identity(iface)
                if fallback_bitrates and recovery_key not in fallback_bitrates:
                    for candidate in candidates[1:]:
                        candidate_key = get_usb_adapter_identity(candidate)
                        if candidate_key in fallback_bitrates:
                            iface, recovery_key = candidate, candidate_key
                            break
            else:
                recovery_key = iface
        active_bitrate = args.bitrate
        if recovery_key is not None:
            active_bitrate = fallback_bitrates.get(recovery_key)
        if not is_iface_up(iface):
            if not bring_interface_up(iface, active_bitrate, listen_only, colors):
                if not waiting_logged:
                    if active_bitrate is None:
                        print_down_hints(iface, colors)
                    elif active_bitrate == "auto":
                        print(
                            colors.warn(
                                f"[{now_str()}] [AUTO-BAUD] No active CAN traffic detected on '{iface}'. Retrying..."
                            )
                        )
                    waiting_logged = True
                time.sleep(args.poll_interval)
                continue

        effective_bitrate = (
            args.bitrate if isinstance(args.bitrate, int) else get_configured_bitrate(iface)
        )
        sock: socket.socket | None = None
        try:
            sock = open_can_socket(iface, args.filters, timeout_sec=0.5)
        except OSError as exc:
            if not waiting_logged:
                print(
                    colors.warn(
                        f"[{now_str()}] [CONNECT FAIL] {iface}: {exc.strerror or exc}. Retrying..."
                    )
                )
                waiting_logged = True
            time.sleep(args.poll_interval)
            continue

        if recovery_key is not None:
            fallback_bitrates.pop(recovery_key, None)

        if has_connected_once:
            reconnect_count += 1
            print(colors.ok(f"[{now_str()}] [RECONNECTED] Signal restored on '{iface}' (#{reconnect_count})"))
        else:
            print(colors.ok(f"[{now_str()}] [CONNECTED] Listening on '{iface}'"))
        has_connected_once = True
        waiting_logged = False

        last_rx_time = time.monotonic()
        last_reset_attempt = 0.0
        last_tx_time = 0.0
        sent_initial = False
        signal_warned = False

        try:
            while running:
                # Transmit if requested and not in listen-only mode
                if not listen_only and tx_packets:
                    now_mono = time.monotonic()
                    should_send = (not sent_initial) or (
                        args.interval is not None and (now_mono - last_tx_time) >= args.interval
                    )
                    if should_send:
                        for pkt in tx_packets:
                            send_can_packet(sock, iface, pkt, colors)
                            tx_count += 1
                        sent_initial = True
                        last_tx_time = now_mono

                try:
                    frame = sock.recv(CAN_FRAME_SIZE)
                except socket.timeout:
                    if not is_iface_up(iface):
                        raise OSError(errno.ENETDOWN, f"Interface '{iface}' went down or unplugged")
                    now_mono = time.monotonic()
                    if (
                        args.signal_timeout is not None
                        and (now_mono - last_rx_time) >= args.signal_timeout
                    ):
                        if not signal_warned:
                            print(
                                colors.warn(
                                    f"[{now_str()}] [NO TRAFFIC] No "
                                    f"{'matching ' if args.filters else ''}frames on '{iface}' "
                                    f"for {args.signal_timeout:.1f}s"
                                )
                            )
                            signal_warned = True
                        can_restore = (args.bitrate is not None) or (
                            recovery_key is not None and effective_bitrate is not None
                        )
                        if (
                            not args.filters
                            and can_restore
                            and (now_mono - last_reset_attempt) >= args.signal_timeout
                        ):
                            last_reset_attempt = now_mono
                            if reset_usb_device(iface, colors):
                                if args.bitrate is None and recovery_key is not None and effective_bitrate is not None:
                                    fallback_bitrates[recovery_key] = effective_bitrate
                                raise OSError(errno.ECONNRESET, "USB reset after signal timeout")
                    continue

                if not frame:
                    raise OSError(errno.ENODEV, f"EOF on '{iface}'")

                if len(frame) != CAN_FRAME_SIZE:
                    continue

                last_rx_time = time.monotonic()
                last_reset_attempt = last_rx_time
                signal_warned = False
                line, is_err = format_rx_frame(iface, frame, colors)
                if line is None:
                    continue
                print(line)
                if is_err:
                    err_count += 1
                else:
                    rx_count += 1

        except OSError as exc:
            if running:
                reason = exc.strerror or str(exc)
                print(
                    colors.err(
                        f"[{now_str()}] [SIGNAL LOST] '{iface}' disconnected/error ({reason}). "
                        "Auto-detecting..."
                    )
                )
                waiting_logged = True
        finally:
            if sock is not None:
                sock.close()

        if running:
            time.sleep(args.poll_interval)

    print(
        colors.info(
            f"\n[{now_str()}] Stopped. Summary: "
            f"RX={rx_count}, TX={tx_count}, ERR={err_count}, Reconnects={reconnect_count}"
        )
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
