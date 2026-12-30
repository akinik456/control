#!/usr/bin/env python3
"""LynraControl RTC bench test. Default is read-only; --bench writes/restores programs."""
import argparse
import asyncio
import json
import struct
import sys
import time
import zlib
from pathlib import Path

RX = "8d21a101-64c2-4c3a-9d1e-123456789abc"
TX = "8d21a102-64c2-4c3a-9d1e-123456789abc"
MAX_PROGRAM = 32768


def crc(raw):
    return zlib.crc32(raw) & 0xFFFFFFFF


def frame(kind, seq, payload=b""):
    h = bytearray(23)
    h[:4] = b"LC\x01\x17"
    h[16] = kind
    struct.pack_into("<IH", h, 17, seq, len(payload))
    raw = bytes(h) + payload
    return raw + struct.pack("<I", crc(raw[2:]))


def parse(raw):
    if len(raw) < 27 or raw[:4] != b"LC\x01\x17":
        return None
    seq, n = struct.unpack_from("<IH", raw, 17)
    if len(raw) != 27 + n or struct.unpack_from("<I", raw, len(raw)-4)[0] != crc(raw[2:-4]):
        return None
    return raw[16], seq, raw[23:-4]


def rtc(config, active=True):
    return dict(inputIndex=34, trigger="highLevel" if active else "lowLevel", rtc=config)


def group(name, conditions, output):
    return dict(id=name, logicOperator="and", outputBehavior="followCondition",
                runPolicy="repeat", executionMode="continuous", retriggerBehavior="ignore",
                conditionLostBehavior="continueRunning", conditions=conditions,
                actions=[dict(type="setOutput", outputIndex=output, outputState=True)])


def demo(active):
    weekly = dict(type="weekly", weekdays=127, startSecond=0, endSecond=86400)
    calendar = (dict(type="calendar", mode="monthly", start=dict(day=1), end=dict(day=31))
                if active else dict(type="calendar", mode="once",
                                    start=dict(year=2000, month=1, day=1),
                                    end=dict(year=2000, month=1, day=1)))
    fixed = dict(type="astronomical", weekdays=127, start=dict(reference="fixed", seconds=0),
                 end=dict(reference="fixed", seconds=86400))
    solar = dict(type="astronomical", weekdays=127, start=dict(reference="sunset", seconds=0),
                 end=dict(reference="sunrise", seconds=0))
    groups = [group("weekly", [rtc(weekly, active)], 1),
              group("calendar", [rtc(calendar)], 2),
              group("astro_fixed", [rtc(fixed, active)], 3)]
    if active:
        groups.append(group("mixed", [rtc(weekly), dict(inputIndex=1, trigger="highLevel")], 4))
    else:
        # UNKNOWN must remain inhibited even with LOW. Requires unset location.
        groups.append(group("solar_unknown", [rtc(solar, False)], 4))
    p = dict(formatVersion=3, name="RTC bench " + ("TRUE" if active else "FALSE"),
             controlBlocks=[dict(id="b1", groups=groups)])
    return json.dumps(p, separators=(",", ":"), ensure_ascii=True).encode()


class Session:
    def __init__(self, client):
        self.client = client
        self.queue = asyncio.Queue()
        self.seq = 0
        mtu = client.mtu_size
        if mtu < 234:
            raise RuntimeError(f"ATT MTU={mtu}; need >=234 for 200-byte firmware readback chunks.")
        self.chunk = min(192, mtu - 3 - 27)
        print(f"MTU={mtu}, chunk={self.chunk}")

    def notify(self, _sender, data):
        self.queue.put_nowait(bytes(data))

    async def request(self, cmd, response, payload=b"", timeout=8, retry=False):
        self.seq += 1
        seq = self.seq
        raw = frame(cmd, seq, payload)
        for attempt in range(2 if retry else 1):
            await self.client.write_gatt_char(RX, raw, response=True)
            deadline = asyncio.get_running_loop().time() + timeout
            while True:
                left = deadline - asyncio.get_running_loop().time()
                if left <= 0:
                    break
                try:
                    v = parse(await asyncio.wait_for(self.queue.get(), left))
                except asyncio.TimeoutError:
                    break
                if v and v[0] == response and v[1] == seq:
                    return v[2]
        raise RuntimeError(f"Timeout cmd=0x{cmd:02X} response=0x{response:02X} seq={seq}")

    async def state(self):
        p = await self.request(0x31, 0x30)
        if len(p) != 1 or p[0] > 2:
            raise RuntimeError("Invalid PLC status")
        return p[0]

    async def stop(self):
        p = await self.request(0x21, 0x30)
        if p != b"\x00":
            raise RuntimeError("PLC did not enter STOP")

    async def io(self):
        p = await self.request(0x32, 0x33)
        if len(p) != 17:
            raise RuntimeError("Unexpected IO response")
        i, o, _ms, manual = struct.unpack("<IIQB", p)
        return i, o, bool(manual)

    async def read_program(self):
        p = await self.request(0x40, 0x41, timeout=30)
        if len(p) != 8:
            raise RuntimeError("Invalid program info")
        n, expected = struct.unpack("<II", p)
        if n == 0 or n > MAX_PROGRAM:
            raise RuntimeError("No valid existing program to back up; refusing to overwrite")
        raw = bytearray()
        while len(raw) < n:
            off = len(raw)
            p = await self.request(0x42, 0x43, struct.pack("<I", off), timeout=2.5)
            if len(p) < 5 or struct.unpack_from("<I", p)[0] != off:
                raise RuntimeError("Invalid readback chunk")
            if len(p)-4 > min(200, n-off):
                raise RuntimeError("Invalid readback size")
            raw.extend(p[4:])
        if crc(raw) != expected:
            raise RuntimeError("Program CRC mismatch")
        return bytes(raw)

    async def write_program(self, raw):
        if not 0 < len(raw) <= MAX_PROGRAM:
            raise RuntimeError("Invalid upload size")
        # Receiving ACK for DATA alone does not prove upload success. END state
        # plus full CRC/byte-for-byte flash readback are required.
        await self.request(0x10, 0x02, struct.pack("<II", len(raw), crc(raw)), timeout=30)
        for off in range(0, len(raw), self.chunk):
            await self.request(0x11, 0x02, raw[off:off+self.chunk], timeout=3, retry=True)
        p = await self.request(0x12, 0x30, timeout=30)
        if p != b"\x02":
            raise RuntimeError("Program rejected: firmware did not report RUN")
        actual = await self.read_program()
        if actual != raw:
            raise RuntimeError("New program readback differs")
        print(f"UPLOAD + READBACK PASS ({len(raw)} bytes)", flush=True)

    async def check_outputs(self, active):
        deadline = asyncio.get_running_loop().time() + 8
        last = None
        while asyncio.get_running_loop().time() < deadline:
            i, o, manual = await self.io()
            if manual:
                raise RuntimeError("Manual mode active; cannot test native outputs")
            expected = (7 | ((i & 1) << 3)) if active else 0
            last = (i, o, expected)
            if o == expected:
                print(f"IO PASS input=0x{i:08X} output=0x{o:08X} expected=0x{expected:08X}", flush=True)
                return
            await asyncio.sleep(.25)
        raise RuntimeError("IO mismatch (input, output, expected): " + repr(last))


async def run(args):
    from bleak import BleakClient, BleakScanner
    if args.address:
        target = args.address
    else:
        found = [d for d in await BleakScanner.discover(timeout=6) if d.name == "LynraControl"]
        if len(found) != 1:
            for d in found:
                print("Found", d.address, d.name)
            raise RuntimeError("Disconnect phone; expected exactly one LynraControl or specify --address")
        target = found[0]
    async with BleakClient(target, timeout=20) as client:
        s = Session(client)
        await client.start_notify(TX, s.notify)
        print("PLC STATE", await s.state())
        original = await s.read_program()
        backup = Path(args.backup or ("rtc_backup_" + time.strftime("%Y%m%d_%H%M%S") + ".json"))
        # Never overwrite an existing backup.
        with backup.open("xb") as f:
            f.write(original)
        if backup.read_bytes() != original:
            raise RuntimeError("Local backup verify failed")
        print("BACKUP PASS:", backup.resolve(), flush=True)
        if args.restore:
            target_raw = Path(args.restore).read_bytes()
            doc = json.loads(target_raw)
            if not 0 < len(target_raw) <= MAX_PROGRAM or doc.get("formatVersion") not in (1, 2, 3):
                raise RuntimeError("Invalid restore file")
            if (await s.io())[2]:
                raise RuntimeError("Disable manual mode before restore")
            try:
                await s.stop()
                await s.write_program(target_raw)
                print("REQUESTED RESTORE + READBACK PASS")
            finally:
                await s.stop()
                print("PLC STOP")
            return
        if not args.bench:
            print("READ ONLY PASS; no program changes")
            return
        parsed = json.loads(original)
        if parsed.get("formatVersion") not in (1, 2, 3):
            raise RuntimeError("Unknown backup format; refusing to write")
        if (await s.io())[2]:
            raise RuntimeError("Disable manual mode before bench test")
        # Restoring a program triggers RUN briefly on this firmware. Only use
        # on unloaded test hardware. Leave STOP afterwards, even on failures.
        try:
            await s.stop()
            print("TEST A: weekly/calendar/astro fixed TRUE; Q4 follows I1")
            await s.write_program(demo(True))
            await s.check_outputs(True)
            print("TEST B: FALSE conditions and solar UNKNOWN (location unset)")
            await s.write_program(demo(False))
            await s.check_outputs(False)
        finally:
            print("RESTORING ORIGINAL PROGRAM...", flush=True)
            try:
                await s.stop()
                await s.write_program(original)
                print("ORIGINAL PROGRAM RESTORE + READBACK PASS")
            except BaseException:
                print("RESTORE NOT VERIFIED. Backup:", backup.resolve(), file=sys.stderr)
                raise
            finally:
                await s.stop()
                print("PLC STOP", flush=True)
        print("RTC BENCH PASS (fixed astronomical ends; solar location not set)")


def self_test():
    assert crc(b"123456789") == 0xCBF43926
    f = frame(0x10, 1, b"12345678")
    assert parse(f) == (0x10, 1, b"12345678")
    assert parse(f[:-1] + bytes([f[-1] ^ 1])) is None
    for active in (True, False):
        p = json.loads(demo(active))
        g = p["controlBlocks"][0]["groups"]
        assert p["formatVersion"] == 3 and len(g) == 4
        assert [v["actions"][0]["outputIndex"] for v in g] == [1, 2, 3, 4]
    print("Frame/CRC/demo self-test PASS")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--address")
    ap.add_argument("--backup", help="New backup filename; never overwritten")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--bench", action="store_true",
                    help="ONLY on test ESP without connected machinery. Uploads test programs then restores backup and STOPs.")
    mode.add_argument("--restore", help="Restore a saved program on unloaded bench ESP; leaves STOP.")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    try:
        if args.self_test:
            self_test()
        else:
            asyncio.run(run(args))
    except (Exception, KeyboardInterrupt) as e:
        print("FAIL:", repr(e), file=sys.stderr)
        sys.exit(1)
