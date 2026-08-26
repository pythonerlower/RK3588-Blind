#!/usr/bin/env python3
"""在 PC 端接收 Phase8 RTP/H.264，并输出无需解码器的协议级证据。"""

import argparse
import socket
import struct
import time
from typing import Set


def main() -> int:
    parser = argparse.ArgumentParser(description="Phase8 RTP/H.264 PC 接收探针")
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=5004)
    parser.add_argument("--duration", type=float, default=8.0)
    parser.add_argument("--min-frames", type=int, default=30)
    args = parser.parse_args()
    if not 1 <= args.port <= 65535 or args.duration <= 0 or args.min_frames <= 0:
        print("[ERROR] port/duration/min-frames 参数非法")
        return 2

    packet_count = 0
    byte_count = 0
    marker_count = 0
    malformed = 0
    sequence_gaps = 0
    last_sequence = None
    timestamps: Set[int] = set()
    nal_types: Set[int] = set()
    started = time.monotonic()

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as stream:
        stream.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        stream.bind((args.bind, args.port))
        stream.settimeout(0.25)
        while time.monotonic() - started < args.duration:
            try:
                packet, _ = stream.recvfrom(65535)
            except socket.timeout:
                continue
            if len(packet) < 13:
                malformed += 1
                continue
            first, second, sequence, timestamp = struct.unpack("!BBHI", packet[:8])
            version = first >> 6
            csrc_count = first & 0x0F
            extension = (first >> 4) & 0x01
            payload_type = second & 0x7F
            offset = 12 + csrc_count * 4
            if version != 2 or payload_type != 96 or len(packet) <= offset:
                malformed += 1
                continue
            if extension:
                if len(packet) < offset + 4:
                    malformed += 1
                    continue
                extension_words = struct.unpack("!H", packet[offset + 2:offset + 4])[0]
                offset += 4 + extension_words * 4
            if len(packet) <= offset:
                malformed += 1
                continue
            payload = packet[offset:]
            nal_type = payload[0] & 0x1F
            if nal_type == 28 and len(payload) >= 2:  # FU-A：第二字节低 5 bit 是原始 NAL type。
                nal_types.add(payload[1] & 0x1F)
            elif 1 <= nal_type <= 23:
                nal_types.add(nal_type)
            if last_sequence is not None and sequence != ((last_sequence + 1) & 0xFFFF):
                sequence_gaps += (sequence - last_sequence - 1) & 0xFFFF
            last_sequence = sequence
            packet_count += 1
            byte_count += len(packet)
            marker_count += 1 if (second & 0x80) else 0
            timestamps.add(timestamp)

    has_headers = 7 in nal_types and 8 in nal_types
    has_idr = 5 in nal_types
    passed = (len(timestamps) >= args.min_frames and marker_count >= args.min_frames and
              malformed == 0 and has_headers and has_idr)
    print(
        "RTP_PROBE_SUMMARY "
        f"packets={packet_count} bytes={byte_count} frames={len(timestamps)} "
        f"markers={marker_count} sequence_gaps={sequence_gaps} malformed={malformed} "
        f"sps={int(7 in nal_types)} pps={int(8 in nal_types)} idr={int(has_idr)} "
        f"pass={int(passed)}"
    )
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
