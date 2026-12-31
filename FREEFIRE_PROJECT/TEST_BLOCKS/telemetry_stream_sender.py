#!/usr/bin/env python3
"""Send schema-1 JSONL frames to the local FFTH overlay stream receiver.

This is a replay/transport test utility. It does not inspect another process.
"""
import argparse
import socket
import sys
import time
from pathlib import Path

HOST = "127.0.0.1"
PORT = 47621
MAX_FRAME = 2 * 1024 * 1024


def frames(path):
    with Path(path).open("rb") as stream:
        for number, raw in enumerate(stream, 1):
            line = raw.rstrip(b"\r\n")
            if not line:
                continue
            if len(line) > MAX_FRAME:
                raise ValueError(f"line {number} exceeds 2 MiB")
            yield number, line + b"\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jsonl", help="newline-delimited schema-1 JSON frames")
    parser.add_argument("--hz", type=float, default=10.0, help="maximum replay rate (default: 10)")
    parser.add_argument("--loop", action="store_true", help="restart from the first frame at EOF")
    args = parser.parse_args()
    if args.hz <= 0 or args.hz > 120:
        parser.error("--hz must be in the range (0, 120]")

    delay = 1.0 / args.hz
    try:
        with socket.create_connection((HOST, PORT), timeout=5.0) as sock:
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            print(f"connected to {HOST}:{PORT}", flush=True)
            sent = 0
            while True:
                count = 0
                for number, frame in frames(args.jsonl):
                    sock.sendall(frame)
                    sent += 1
                    count += 1
                    print(f"sent frame {sent} (source line {number}, {len(frame)} bytes)", flush=True)
                    time.sleep(delay)
                if not args.loop:
                    break
                if count == 0:
                    raise ValueError("input file contains no frames")
    except (OSError, ValueError) as exc:
        print(f"stream sender: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
