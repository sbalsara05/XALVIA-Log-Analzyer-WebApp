"""Run ble_logxfer_test.py end-to-end against a simulated device (mirrors main/BLE/ble_logxfer.c).

No Bluetooth hardware needed (bleak must be installed, it is imported but not used):
    python3 firmware/tools/tests/test_logxfer_sim.py
"""

import asyncio
import importlib.util
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / "ble_logxfer_test.py"
spec = importlib.util.spec_from_file_location("t", SCRIPT)
t = importlib.util.module_from_spec(spec)
spec.loader.exec_module(t)

WINDOW, PAYLOAD = 8192, 239  # MTU 247 - 8


class Sim:
    """Device state shared across connections, like the real firmware."""

    def __init__(s, files, bad_crc=(), missing=(), stall=()):
        s.files, s.bad_crc, s.missing, s.stall = (
            files,
            set(bad_crc),
            set(missing),
            set(stall),
        )
        s.saved = 0
        s.skipped = None
        s.acks = 0
        s.max_inflight = 0
        s.gets = []


class FakeClient:
    sim: Sim = None

    def __init__(s, _addr):
        s.cb = None
        s.is_connected = False
        s.mtu_size = 247
        s.task = None
        s.abort = False
        s.acked = 0

    async def __aenter__(s):
        await s.connect()
        return s

    async def __aexit__(s, *a):
        await s.disconnect()

    async def connect(s):
        s.is_connected = True

    async def disconnect(s):
        s.is_connected = False
        s.abort = True
        if s.task:
            s.task.cancel()

    async def start_notify(s, _u, cb):
        s.cb = cb

    def notify(s, b):
        if s.is_connected:
            s.cb(None, bytearray(b))

    async def write_gatt_char(s, _u, d, response=True):
        sim, op = s.sim, d[0]
        if op == t.OP_ACK:
            s.acked = max(s.acked, struct.unpack_from("<I", d, 1)[0])
            sim.acks += 1
        elif op == t.OP_SKIPPED:
            sim.skipped = struct.unpack_from("<H", d, 1)[0]
        elif op == t.OP_SAVED:
            sim.saved += 1
        elif op == t.OP_ABORT:
            s.abort = True
        elif op == t.OP_LIST:
            for n, b in sim.files.items():
                s.notify(struct.pack("<BI", 1, len(b)) + n.encode())
            s.notify(struct.pack("<BH", 2, len(sim.files)))
        elif op == t.OP_GET:
            off = struct.unpack_from("<I", d, 1)[0]
            name = d[5:].decode()
            sim.gets.append((name, off))
            if s.task:
                await asyncio.sleep(0)  # previous worker finishes
            s.abort = False
            s.task = asyncio.create_task(s.send_file(name, off))

    async def send_file(s, name, off):
        sim = s.sim
        if name in sim.missing or name not in sim.files:
            s.notify(bytes([0x7F, 2]))
            return
        data = sim.files[name]
        sent = off
        s.acked = off
        s.notify(struct.pack("<BII", 0x12, len(data), off))
        if name in sim.stall:
            return
        while sent < len(data):
            if s.abort or not s.is_connected:
                return
            if sent - min(s.acked, sent) >= WINDOW:
                await asyncio.sleep(0.001)
                continue
            chunk = data[sent : sent + PAYLOAD]
            s.notify(struct.pack("<BI", 0x10, sent) + chunk)
            sent += len(chunk)
            sim.max_inflight = max(sim.max_inflight, sent - s.acked)
            await asyncio.sleep(0)
        crc = zlib.crc32(data) ^ (1 if name in sim.bad_crc else 0)
        s.notify(struct.pack("<BII", 0x11, len(data), crc))


class FakeScanner:
    @staticmethod
    async def find_device_by_filter(f, timeout=20):
        class D:
            name = "RICOVR Xaliva"
            address = "AA:BB:CC:DD:EE:FF"

        class A:
            service_uuids = (t.SVC,)

        return D if f(D, A) else None


t.BleakClient, t.BleakScanner = FakeClient, FakeScanner
t.RECORD_TIMEOUT = 1.0


def run(sim, out, *extra):
    FakeClient.sim = sim
    sys.argv = ["x", "--out", str(out), *extra]
    try:
        asyncio.run(t.main())
        return 0
    except SystemExit as e:
        return e.code if isinstance(e.code, int) else 1


def files():
    rnd = os.urandom
    return {
        "12345678_20261208_101010_1.txt": rnd(300),
        "12345678_20261208_111111_2.txt": rnd(50_000),
        "12345678_7.txt": b"",
        "12345678_logtrack.txt": rnd(1500),
    }


fails = []


def check(name, cond):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond:
        fails.append(name)


with tempfile.TemporaryDirectory() as d:
    out = Path(d)
    f = files()
    sim = Sim(f)
    rc = run(sim, out)
    check(
        "1 all files downloaded, exit 0",
        rc == 0 and all((out / n).read_bytes() == b for n, b in f.items()),
    )
    check("1 SAVED sent per file", sim.saved == 4)
    check("1 SKIPPED=0", sim.skipped == 0)
    check(
        "1 flow control held (in-flight <= 8 KB + 1 chunk)",
        sim.max_inflight <= WINDOW + PAYLOAD,
    )

    sim = Sim(f)
    rc = run(sim, out)
    check("2 re-run skips everything", rc == 0 and sim.skipped == 4 and sim.gets == [])

    f["12345678_logtrack.txt"] += b"more"
    sim = Sim(f)
    rc = run(sim, out)
    check(
        "3 grown logtrack re-downloaded only",
        rc == 0 and [g[0] for g in sim.gets] == ["12345678_logtrack.txt"],
    )

with tempfile.TemporaryDirectory() as d:
    out = Path(d)
    f = files()
    sim = Sim(f)
    rc = run(sim, out, "--drop-at", "4000")
    big = "12345678_20261208_111111_2.txt"
    resumed = [o for n, o in sim.gets if n == big]
    check(
        "4 drop + resume: file intact", rc == 0 and (out / big).read_bytes() == f[big]
    )
    check(
        "4 resumed from non-zero offset",
        len(resumed) == 2 and resumed[0] == 0 and resumed[1] >= 4000,
    )

with tempfile.TemporaryDirectory() as d:
    out = Path(d)
    f = files()
    sim = Sim(
        f,
        bad_crc=["12345678_logtrack.txt"],
        missing=["12345678_7.txt"],
        stall=["12345678_20261208_101010_1.txt"],
    )
    rc = run(sim, out)
    check("5 failures give exit 1", rc == 1)
    check(
        "5 bad CRC / missing / stalled files not saved",
        not any(
            (out / n).exists()
            for n in [
                "12345678_logtrack.txt",
                "12345678_7.txt",
                "12345678_20261208_101010_1.txt",
            ]
        ),
    )
    check(
        "5 good file still saved after failures",
        (out / big).read_bytes() == f[big] and sim.saved == 1,
    )

print("\nALL PASSED" if not fails else f"\n{len(fails)} FAILED")
sys.exit(1 if fails else 0)
