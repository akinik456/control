#!/usr/bin/env python3
"""LynraControl IQM step2 bench. Default is read-only; --bench writes/restores programs."""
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

    async def expect_outputs(self, expected):
        deadline = asyncio.get_running_loop().time() + 10
        stable = 0
        while asyncio.get_running_loop().time() < deadline:
            i, o, manual = await self.io()
            if manual:
                raise RuntimeError("Manual mode active; disable before bench")
            if o == expected:
                stable += 1
                if stable >= 3:
                    print(f"IO PASS input=0x{i:08X} output=0x{o:08X} expected=0x{expected:08X}")
                    return
            else:
                stable = 0
            await asyncio.sleep(.2)
        raise RuntimeError(f"IO mismatch; last=0x{o:08X} expected=0x{expected:08X}")

    async def expect_rejected(self, raw, unchanged):
        await self.stop()
        await self.request(0x10, 0x02, struct.pack("<II", len(raw), crc(raw)), timeout=30)
        for off in range(0, len(raw), self.chunk):
            await self.request(0x11, 0x02, raw[off:off+self.chunk], timeout=3, retry=True)
        p = await self.request(0x12, 0x30, timeout=30)
        if p != b"\x00" or await self.state() != 0:
            raise RuntimeError(f"Invalid program not rejected in STOP: {p.hex()}")
        if await self.read_program() != unchanged:
            raise RuntimeError("Invalid program changed persisted bytes")
        print("INVALID PROGRAM REJECT + OLD FLASH UNCHANGED PASS")


def M(n): return 96 + n
def Q(n): return 64 + n
def cond(pin, trigger="highLevel"):
    return dict(inputIndex=pin, trigger=trigger)
def always():
    # Tautology for bench tests only. No physical input manipulation.
    return [cond(1), cond(1, "lowLevel")]
def act(pin):
    return dict(type="setOutput", outputIndex=pin, outputState=True)
def group(name, conditions, actions, logic="and"):
    return dict(id=name, logicOperator=logic, outputBehavior="followCondition",
                runPolicy="repeat", executionMode="continuous", retriggerBehavior="ignore",
                conditionLostBehavior="continueRunning", conditions=conditions, actions=actions)
def dump(groups, version=4):
    return json.dumps(dict(formatVersion=version, name="IQM bench",
                           controlBlocks=[dict(id="b1", groups=groups)]),
                      separators=(",", ":"), ensure_ascii=True).encode()
def chain(reset):
    groups = [group("m32", always(), [act(M(32))], "or"),
              group("q1", [cond(M(32))], [act(1)]),
              group("q2", [cond(Q(1))], [act(2)]),
              group("timer", [cond(M(32))],
                    [dict(type="onOffDelay", outputIndex=M(31), timerTHMs=200,
                          timerTLMs=0, resetInputIndex=0)]),
              group("q3", [cond(M(31))], [act(3)])]
    if reset:
        groups.append(group("reset_source", always(), [act(M(2))], "or"))
    groups.append(group("counter", [cond(M(32))],
                        [dict(type="upDownCounter", outputIndex=M(1), counterInputIndex=M(32),
                              directionInputIndex=0, resetInputIndex=M(2) if reset else 0,
                              counterStartValue=0, counterOn=1, counterOff=0)]))
    groups.append(group("q4", [cond(M(1))], [act(4)]))
    return dump(groups)

def capacity():
    groups=[]
    for batch in range(4):
        actions=[dict(type="onOffDelay", outputIndex=M(n), timerTHMs=100*n,
                      timerTLMs=0, resetInputIndex=0) for n in range(batch*8+1,batch*8+9)]
        groups.append(group(f"timers{batch+1}", always(), actions, "or"))
    groups += [group(f"observe{n}",[cond(M(n*8))],[act(n)]) for n in range(1,5)]
    return dump(groups)

async def run(args):
    from bleak import BleakClient, BleakScanner
    if args.address:
        target=args.address
    else:
        found=[d for d in await BleakScanner.discover(timeout=6) if d.name=="LynraControl"]
        if len(found)!=1:
            raise RuntimeError("Disconnect phone; expected exactly one LynraControl or specify --address")
        target=found[0]
    async with BleakClient(target,timeout=20) as client:
        s=Session(client)
        await client.start_notify(TX,s.notify)
        print("PLC STATE",await s.state())
        original=await s.read_program()
        backup=Path(args.backup or ("iqm_backup_"+time.strftime("%Y%m%d_%H%M%S")+".json"))
        with backup.open("xb") as f:
            f.write(original)
        if backup.read_bytes()!=original:
            raise RuntimeError("Backup verification failed")
        print("BACKUP PASS:",backup.resolve(),flush=True)
        if not args.bench and not args.restore:
            print("READ ONLY PASS; no program changes")
            return
        if (await s.io())[2]:
            raise RuntimeError("Disable manual mode before test")
        if args.restore:
            raw=Path(args.restore).read_bytes()
            if not 0<len(raw)<=MAX_PROGRAM or json.loads(raw).get("formatVersion") not in (1,2,3,4):
                raise RuntimeError("Invalid restore file")
            try:
                await s.stop()
                await s.write_program(raw)
                print("REQUESTED RESTORE + READBACK PASS")
            finally:
                await s.stop()
            return
        if json.loads(original).get("formatVersion") not in (1,2,3,4):
            raise RuntimeError("Unknown backup format; refusing to modify")
        try:
            await s.stop()
            print("TEST A: I -> M32 -> Q1 -> Q2; timer M31; counter M1")
            await s.write_program(chain(False))
            await s.expect_outputs(15)
            await s.stop()
            print("TEST B: M2 resets M1 counter; Q4 OFF")
            stable=chain(True)
            await s.write_program(stable)
            await s.expect_outputs(7)
            print("TEST C: reject M references in old format, reject nonexistent Q5")
            old=json.loads(stable); old["formatVersion"]=3
            await s.expect_rejected(json.dumps(old,separators=(",",":")).encode(),stable)
            await s.expect_rejected(dump([group("bad",[cond(Q(5))],[act(1)])]),stable)
            print("TEST D: 32 independent timers across four rules")
            await s.stop()
            await s.write_program(capacity())
            await s.expect_outputs(15)
        finally:
            print("RESTORING ORIGINAL PROGRAM...",flush=True)
            try:
                await s.stop()
                await s.write_program(original)
                print("ORIGINAL PROGRAM RESTORE + READBACK PASS")
            except BaseException:
                print("RESTORE NOT VERIFIED. Backup:",backup.resolve(),file=sys.stderr)
                raise
            finally:
                await s.stop()
                print("PLC STOP",flush=True)
        print("IQM ESP BENCH PASS")

def self_test():
    assert crc(b"123456789")==0xCBF43926
    assert parse(frame(0x10,1,b"12345678"))==(0x10,1,b"12345678")
    for reset in (False,True):
        p=json.loads(chain(reset))
        assert p["formatVersion"]==4
        groups=p["controlBlocks"][0]["groups"]
        assert groups[0]["actions"][0]["outputIndex"]==128
        c=next(g["actions"][0] for g in groups if g["id"]=="counter")
        assert c["resetInputIndex"]==(98 if reset else 0)
    g=json.loads(capacity())["controlBlocks"][0]["groups"]
    assert sum(len(x["actions"]) for x in g[:4])==32
    print("IQM frame / program self-test PASS")

if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--address")
    ap.add_argument("--backup")
    mode=ap.add_mutually_exclusive_group()
    mode.add_argument("--bench",action="store_true",help="ONLY unloaded bench ESP. Writes and restores programs, leaves STOP.")
    mode.add_argument("--restore",help="Restore backup on unloaded bench ESP; leaves STOP.")
    mode.add_argument("--self-test",action="store_true")
    args=ap.parse_args()
    try:
        if args.self_test: self_test()
        else: asyncio.run(run(args))
    except (Exception,KeyboardInterrupt) as e:
        print("FAIL:",repr(e),file=sys.stderr); sys.exit(1)
