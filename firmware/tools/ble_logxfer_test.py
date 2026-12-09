#!/usr/bin/env python3
"""Download Xaliva test logs over BLE from a laptop, standing in for the Android app.

Put the device on "Transfer Test Results", then run:
    python3 firmware/tools/ble_logxfer_test.py --out ./xaliva_logs
    python3 firmware/tools/ble_logxfer_test.py --out ./xaliva_logs --drop-at 4000   # resume test

Protocol: see firmware/main/BLE/ble_logxfer.h.
Needs: pip install bleak
"""

import argparse
import asyncio
import struct
import sys
import zlib
from pathlib import Path

from bleak import BleakClient, BleakScanner

SVC = "0000ffc0-0000-1000-8000-00805f9b34fb"
CTRL = "0000ffc1-0000-1000-8000-00805f9b34fb"
DATA = "0000ffc2-0000-1000-8000-00805f9b34fb"

OP_LIST, OP_GET, OP_ACK, OP_ABORT, OP_SKIPPED, OP_SAVED = 0x01, 0x02, 0x03, 0x04, 0x05, 0x06
REC_ENTRY, REC_LIST_END, REC_DATA, REC_FILE_END, REC_FILE_START, REC_ERROR = (
    0x01, 0x02, 0x10, 0x11, 0x12, 0x7F)
ERRORS = {1: "BAD_REQUEST", 2: "NOT_FOUND", 3: "IO", 4: "BUSY", 5: "TIMEOUT"}

ACK_EVERY = 2048
RECORD_TIMEOUT = 15.0  # same stall limit as the Android app


class Dropped(Exception):
    """Raised on purpose by --drop-at."""


class Link:
    def __init__(self, client: BleakClient):
        self.client = client
        self.q: asyncio.Queue[bytes] = asyncio.Queue()

    async def start(self):
        await self.client.start_notify(DATA, lambda _c, d: self.q.put_nowait(bytes(d)))
        print(f"connected, MTU={self.client.mtu_size}")

    async def ctrl(self, data: bytes, response=True):
        await self.client.write_gatt_char(CTRL, data, response=response)

    async def rec(self) -> bytes:
        r = await asyncio.wait_for(self.q.get(), RECORD_TIMEOUT)
        if r[0] == REC_ERROR:
            code = r[1] if len(r) > 1 else 0
            raise RuntimeError(f"device error {code} ({ERRORS.get(code, '?')})")
        return r


async def find_device(address):
    if address:
        return address
    print("scanning for a device advertising 0xFFC0...")
    dev = await BleakScanner.find_device_by_filter(
        lambda _d, ad: SVC in [u.lower() for u in ad.service_uuids], timeout=20)
    if dev is None:
        sys.exit("no device found - is it on the Transfer Test Results screen?")
    print(f"found {dev.name} {dev.address}")
    return dev.address


async def list_files(link: Link):
    await link.ctrl(bytes([OP_LIST]))
    entries = []
    while True:
        r = await link.rec()
        if r[0] == REC_ENTRY:
            size = struct.unpack_from("<I", r, 1)[0]
            entries.append((r[5:].decode("ascii"), size))
        elif r[0] == REC_LIST_END:
            count = struct.unpack_from("<H", r, 1)[0]
            if count != len(entries):
                print(f"WARNING: LIST_END says {count}, got {len(entries)} entries")
            return entries


async def get_file(link: Link, name: str, buf: bytearray, drop_at=None):
    """Fill buf from len(buf) onwards. Returns the device CRC from FILE_END."""
    await link.ctrl(struct.pack("<BI", OP_GET, len(buf)) + name.encode("ascii"))
    r = await link.rec()
    if r[0] != REC_FILE_START:
        raise RuntimeError(f"expected FILE_START, got 0x{r[0]:02x}")
    total, start = struct.unpack_from("<II", r, 1)
    if start != len(buf):
        raise RuntimeError(f"device resumed at {start}, we have {len(buf)}")
    last_ack = len(buf)
    while True:
        r = await link.rec()
        if r[0] == REC_DATA:
            off = struct.unpack_from("<I", r, 1)[0]
            if off != len(buf):
                raise RuntimeError(f"gap: expected offset {len(buf)}, got {off}")
            buf += r[5:]
            if len(buf) - last_ack >= ACK_EVERY or len(buf) == total:
                last_ack = len(buf)
                await link.ctrl(struct.pack("<BI", OP_ACK, last_ack), response=False)
            if drop_at is not None and len(buf) >= drop_at:
                raise Dropped
        elif r[0] == REC_FILE_END:
            end_total, crc = struct.unpack_from("<II", r, 1)
            if end_total != total or len(buf) != total:
                raise RuntimeError(f"size mismatch: got {len(buf)}, device says {end_total}")
            return crc


async def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=Path("xaliva_logs"))
    ap.add_argument("--address", help="device address (skips scanning)")
    ap.add_argument("--drop-at", type=int,
                    help="disconnect after this many bytes of the first file big enough, "
                         "then reconnect and resume from that offset")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    address = await find_device(args.address)
    drop_at = args.drop_at
    ok = failed = 0

    async with BleakClient(address) as client:
        link = Link(client)
        await link.start()
        entries = await list_files(link)
        todo = [(n, s) for n, s in entries
                if not ((args.out / n).exists() and (args.out / n).stat().st_size == s)]
        skipped = len(entries) - len(todo)
        print(f"{len(entries)} files on device, {skipped} already saved, {len(todo)} to get")
        await link.ctrl(struct.pack("<BH", OP_SKIPPED, skipped))

        for i, (name, size) in enumerate(todo, 1):
            buf = bytearray()
            loop = asyncio.get_running_loop()
            t0 = loop.time()
            use_drop = drop_at if drop_at is not None and size > drop_at else None
            try:
                try:
                    crc = await get_file(link, name, buf, use_drop)
                except Dropped:
                    drop_at = None  # only once
                    print(f"  dropping link at {len(buf)}/{size} bytes, reconnecting...")
                    await client.disconnect()
                    await asyncio.sleep(1.0)
                    await client.connect()
                    link = Link(client)
                    await link.start()
                    crc = await get_file(link, name, buf)
                if zlib.crc32(buf) & 0xFFFFFFFF != crc:
                    raise RuntimeError("CRC mismatch")
            except (TimeoutError, RuntimeError) as e:
                failed += 1
                print(f"[{i}/{len(todo)}] FAIL {name}: {str(e) or 'timed out waiting for the device'}")
                if not client.is_connected:
                    break
                # Stop the device sending this file and drop anything still queued.
                await link.ctrl(bytes([OP_ABORT]))
                await asyncio.sleep(0.5)
                while not link.q.empty():
                    link.q.get_nowait()
                continue
            dt = loop.time() - t0
            (args.out / name).write_bytes(buf)
            await link.ctrl(bytes([OP_SAVED]))
            ok += 1
            print(f"[{i}/{len(todo)}] OK {name} {size} B in {dt:.1f}s ({size / 1024 / max(dt, 1e-3):.1f} KB/s)")

    print(f"done: {ok} saved, {skipped} skipped, {failed} failed -> {args.out}")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    asyncio.run(main())
