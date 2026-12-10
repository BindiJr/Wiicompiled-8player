#!/usr/bin/env python3
"""Decode the controller bridge v1 stream from a USB CDC serial port."""

from __future__ import annotations

import argparse
import struct
import sys
import time
from dataclasses import dataclass

SYNC = 0xB5
MAX_LENGTH = 65


def crc8(data: bytes) -> int:
    crc = 0
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


@dataclass(frozen=True)
class Frame:
    kind: int
    payload: bytes


class FrameDecoder:
    """Incremental parser that recovers after garbage, truncation, or bad CRC."""

    def __init__(self) -> None:
        self._buffer = bytearray()
        self.bad_crc = 0
        self.bad_length = 0

    def feed(self, chunk: bytes) -> list[Frame]:
        self._buffer.extend(chunk)
        frames: list[Frame] = []
        while True:
            try:
                start = self._buffer.index(SYNC)
            except ValueError:
                self._buffer.clear()
                break
            if start:
                del self._buffer[:start]
            if len(self._buffer) < 2:
                break
            length = self._buffer[1]
            if length < 1 or length > MAX_LENGTH:
                self.bad_length += 1
                del self._buffer[0]
                continue
            frame_size = length + 3
            if len(self._buffer) < frame_size:
                break
            candidate = self._buffer[:frame_size]
            if crc8(candidate[1:-1]) != candidate[-1]:
                self.bad_crc += 1
                del self._buffer[0]
                continue
            frames.append(Frame(candidate[2], bytes(candidate[3:-1])))
            del self._buffer[:frame_size]
        return frames


def _need(payload: bytes, size: int, kind: int) -> bool:
    if len(payload) != size:
        print(f"type=0x{kind:02x}: malformed payload ({len(payload)} bytes, expected {size})")
        return False
    return True


def describe(frame: Frame) -> str:
    p = frame.payload
    if frame.kind == 0x01:
        if not _need(p, 19, frame.kind):
            return ""
        protocol, major, minor, patch = p[:4]
        unique_id, max_pads = struct.unpack_from("<QB", p, 4)
        radio = ":".join(f"{b:02X}" for b in p[13:19])
        return (f"HELLO protocol={protocol} firmware={major}.{minor}.{patch} "
                f"module={unique_id:016X} max_pads={max_pads} radio={radio}")
    if frame.kind == 0x02:
        if len(p) < 12 or len(p) != 12 + p[11]:
            return f"PAD_UP malformed ({len(p)} bytes)"
        handle = p[0]
        address = ":".join(f"{b:02X}" for b in p[1:7])
        vendor, product = struct.unpack_from("<HH", p, 7)
        name = p[12:].decode("utf-8", errors="replace")
        return f"PAD_UP handle={handle} address={address} vid:pid={vendor:04X}:{product:04X} name={name!r}"
    if frame.kind == 0x03:
        if not _need(p, 24, frame.kind):
            return ""
        handle, sequence, timestamp, buttons = struct.unpack_from("<BHII", p)
        axes = struct.unpack_from("<4h2H", p, 11)
        battery = p[23]
        battery_text = "?" if battery == 0xFF else f"{battery}%"
        return (f"PAD_STATE handle={handle} seq={sequence} board_us={timestamp} "
                f"buttons=0x{buttons:08X} axes={axes} battery={battery_text}")
    if frame.kind == 0x04:
        if not _need(p, 2, frame.kind):
            return ""
        return f"PAD_DOWN handle={p[0]} reason={p[1]}"
    if frame.kind == 0x05:
        return "HEARTBEAT" if _need(p, 0, frame.kind) else ""
    if frame.kind == 0x06:
        if not _need(p, 6, frame.kind):
            return ""
        handle, reports, gap_ms, rssi = struct.unpack("<BHHb", p)
        rssi_text = "?" if rssi == 127 else f"{rssi}dBm"
        return f"LINK_STATS handle={handle} reports/s={reports} max_gap={gap_ms}ms rssi={rssi_text}"
    return f"unknown frame type=0x{frame.kind:02x} payload={p.hex()}"


def run(port: str, baud: int) -> int:
    try:
        import serial  # type: ignore[import-not-found]
    except ImportError:
        print("Install pyserial first: python -m pip install pyserial", file=sys.stderr)
        return 2

    decoder = FrameDecoder()
    sequences: dict[int, tuple[int, float]] = {}
    print(f"Listening on {port} (Ctrl+C to stop)")
    try:
        with serial.Serial(port, baudrate=baud, timeout=0.05) as stream:
            while True:
                chunk = stream.read(512)
                now = time.monotonic()
                for frame in decoder.feed(chunk):
                    line = describe(frame)
                    if line:
                        if frame.kind == 0x03 and len(frame.payload) == 24:
                            handle, sequence = struct.unpack_from("<BH", frame.payload)
                            previous = sequences.get(handle)
                            if previous is not None:
                                expected = (previous[0] + 1) & 0xFFFF
                                if sequence != expected:
                                    lost = (sequence - expected) & 0xFFFF
                                    line += f" SEQUENCE_GAP={lost}"
                                gap = (now - previous[1]) * 1000.0
                                if gap > 50:
                                    line += f" HOST_GAP={gap:.1f}ms"
                            sequences[handle] = (sequence, now)
                        print(line, flush=True)
                if decoder.bad_crc or decoder.bad_length:
                    print(f"decoder: bad_crc={decoder.bad_crc} bad_length={decoder.bad_length}", file=sys.stderr)
                    decoder.bad_crc = decoder.bad_length = 0
    except KeyboardInterrupt:
        return 0
    except OSError as error:
        print(f"serial error: {error}", file=sys.stderr)
        return 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="serial port, such as COM5 or /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=115200)
    args = parser.parse_args()
    return run(args.port, args.baud)


if __name__ == "__main__":
    raise SystemExit(main())
