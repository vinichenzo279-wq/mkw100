"""Fake netplay humans for tests (runtime/src/hle/netplay.cpp, docs/mkw100/netplay.md).

Serves slots FIRST..LAST from one UDP address without running the game: answers the start
barrier for every fake slot and, whenever a real client has sent input up to race frame N, sends
every fake slot's input up to N too. A fake human holds accelerate and weaves gently; its input
depends only on (slot, frame), so every client gets the same.

    python -I scripts/mkw100/netplay_hub.py --port 7300 --slots 2-99 --peer 127.0.0.1:7100 --peer 127.0.0.1:7101
"""
from __future__ import annotations

import argparse
import math
import select
import socket
import struct
import time

MAGIC = 0x504E4B4D
VERSION = 2
HEADER = struct.Struct("<IBBHI")  # magic, version, slot, count, newest race frame
WINDOW = 16


PRESS_ITEM = False  # --press-item: also tap the item button (0x0004) at race frames 150-151 of every 300
MIRRORED: dict[int, bytes] = {}  # --mirror SLOT: that real client's Input::State per race frame
STATE_BYTES = 20


def state(slot: int, frame: int, mirror: bool) -> bytes:
    """Input::State without its vtable, guest (big-endian) byte order: buttonActions, buttonRaw,
    stick x/y floats, quantised stick x/y (0-14, 7 centre), motion flicks, 4 unknown bytes."""
    if mirror:
        # The mirrored client's own input for this frame (neutral before it has any): the fake drives
        # like that client's driver, from its own grid spot.
        raw = bytearray(MIRRORED.get(frame, bytes(STATE_BYTES)))
        if PRESS_ITEM and frame % 300 in (150, 151):
            raw[1] |= 0x04
        return bytes(raw)
    stick_x = 0.35 * math.sin(frame / 90.0 + slot)
    quantised = max(0, min(14, round((stick_x + 1.0) * 7.0)))
    buttons = 0x0001 | (0x0004 if PRESS_ITEM and frame % 300 in (150, 151) else 0)
    return struct.pack(">HHffBBBB4x", buttons, 0, stick_x, 0.0, quantised, 7, 0, 0)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--slots", required=True, help="FIRST-LAST")
    parser.add_argument("--peer", action="append", required=True, help="HOST:PORT of a real client")
    parser.add_argument("--idle-exit", type=float, default=90.0, help="exit after this many seconds without traffic")
    parser.add_argument("--press-item", action="store_true", help="tap the item button every 300 race frames")
    parser.add_argument("--mirror", type=int, default=-1,
                        help="slot of a real client whose input every fake copies (drives better than weaving)")
    args = parser.parse_args()
    global PRESS_ITEM
    PRESS_ITEM = args.press_item
    first, last = (int(x) for x in args.slots.split("-"))
    slots = range(first, last + 1)
    peers = [(host, int(port)) for host, port in (p.rsplit(":", 1) for p in args.peer)]

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4 << 20)
    sock.bind(("127.0.0.1", args.port))
    sock.setblocking(False)

    newest = -1          # highest race frame a real client has sent input for
    sent = -1            # highest race frame the fakes have sent
    last_traffic = time.monotonic()
    last_resend = 0.0
    print(f"netplay hub: slots {first}-{last} on 127.0.0.1:{args.port} for {len(peers)} client(s)", flush=True)

    def send_window(upto: int) -> None:
        count = min(WINDOW, upto + 1)
        for slot in slots:
            payload = b"".join(state(slot, f, args.mirror >= 0) for f in range(upto + 1 - count, upto + 1))
            datagram = HEADER.pack(MAGIC, VERSION, slot, count, upto) + payload
            for peer in peers:
                sock.sendto(datagram, peer)

    def send_ready() -> None:
        for slot in slots:
            datagram = HEADER.pack(MAGIC, VERSION, slot, 0, 0)
            for peer in peers:
                sock.sendto(datagram, peer)

    while True:
        readable, _, _ = select.select([sock], [], [], 0.002)
        if readable:
            while True:
                try:
                    data, _ = sock.recvfrom(2048)
                except (BlockingIOError, ConnectionResetError):
                    break
                if len(data) < HEADER.size:
                    continue
                magic, version, sender, count, frame = HEADER.unpack_from(data)
                if magic != MAGIC or version != VERSION:
                    continue
                last_traffic = time.monotonic()
                if count == 0:
                    send_ready()
                elif args.mirror < 0:
                    newest = max(newest, frame)
                elif sender == args.mirror and len(data) >= HEADER.size + count * STATE_BYTES:
                    for i in range(count):
                        at = HEADER.size + i * STATE_BYTES
                        MIRRORED[frame - count + 1 + i] = data[at:at + STATE_BYTES]
                    # Fakes go only as far as the mirrored client's input reaches.
                    newest = max(newest, frame)
        now = time.monotonic()
        if newest > sent:
            send_window(newest)
            sent = newest
            last_resend = now
        elif sent >= 0 and now - last_resend > 0.008:
            send_window(sent)  # cover a lost datagram while the clients wait
            last_resend = now
        if now - last_traffic > args.idle_exit:
            print(f"netplay hub: no traffic for {args.idle_exit:.0f} s, last frame {sent}; exiting", flush=True)
            return 0


if __name__ == "__main__":
    raise SystemExit(main())
