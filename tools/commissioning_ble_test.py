#!/usr/bin/env python3
"""LynraControl commissioning bench. Use only on an unloaded bench ESP."""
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
        if len(p) != 1 or p[0] > 3:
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
        await self.request(0xBA, 0x02, struct.pack("<II", len(raw), crc(raw)), timeout=30)
        for off in range(0, len(raw), self.chunk):
            await self.request(0x11, 0x02, raw[off:off+self.chunk], timeout=3, retry=True)
        p = await self.request(0x12, 0x30, timeout=30)
        if p != b"\x00":
            raise RuntimeError("Program rejected: firmware did not report STOP")
        actual = await self.read_program()
        if actual != raw:
            raise RuntimeError("New program readback differs")
        print(f"UPLOAD + READBACK PASS ({len(raw)} bytes)", flush=True)


    async def test(self, cmd=0xB0, payload=b"", ok=True):
        p=await self.request(cmd,0xB1,payload)
        if len(p)!=31 or bool(p[0])!=ok:
            raise RuntimeError(f"Test cmd {cmd:02x}: unexpected response {p.hex()}")
        return dict(zip(("ok","mode","hold","physical_i","effective_i","logical_q",
                         "physical_q","markers","mask","values"),struct.unpack("<BBB7I",p)))

    async def expect(self, **expected):
        deadline=time.monotonic()+4
        while time.monotonic()<deadline:
            s=await self.test()
            if all(s[k]==v for k,v in expected.items()):
                return s
            await asyncio.sleep(.1)
        raise RuntimeError(f"Snapshot mismatch expected={expected}, actual={s}")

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

def fixture():
    return dump([group("m1",[cond(1)],[act(M(1))]),
                 group("q1",[cond(M(1))],[act(1)]),
                 group("q2",[cond(2)],[dict(type="onOffDelay",outputIndex=2,
                       timerTHMs=300,timerTLMs=0,resetInputIndex=0)])])

async def run(args):
    from bleak import BleakClient,BleakScanner
    target=args.address
    if not target:
        found=[d for d in await BleakScanner.discover(timeout=6) if d.name=="LynraControl"]
        if len(found)!=1: raise RuntimeError("Expected exactly one LynraControl; disconnect app or use --address")
        target=found[0]
    async with BleakClient(target,timeout=20) as client:
        s=Session(client)
        await client.start_notify(TX,s.notify)
        print("PLC STATE",await s.state())
        print("TEST STATUS",await s.test())
        if not args.bench and not args.restore:
            print("READ ONLY PASS")
            return
        if (await s.io())[2]: raise RuntimeError("Disable legacy manual mode first")
        if await s.state()==3: raise RuntimeError("Existing TEST active")
        original=await s.read_program()
        path=Path("commissioning_backup_"+time.strftime("%Y%m%d_%H%M%S")+".json")
        with path.open("xb") as f: f.write(original)
        if path.read_bytes()!=original: raise RuntimeError("Backup verification failed")
        print("BACKUP PASS:",path.resolve(),flush=True)
        if args.restore:
            await s.stop()
            await s.write_program(Path(args.restore).read_bytes())
            await s.expect(mode=0,hold=1,physical_q=0)
            print("RESTORE PASS; STOP HOLD")
            return
        await s.stop()
        modified=False
        try:
            # BA never intentionally starts the loaded program.
            modified=True
            await s.write_program(fixture())
            await s.expect(mode=0,hold=1,physical_q=0)
            print("UPLOAD TO STOP PASS")
            await s.test(0xB2,b"\x01")
            v=await s.expect(mode=1,logical_q=0,physical_q=0)
            if v["physical_i"]!=v["effective_i"]: raise RuntimeError("Input source mismatch")
            await s.test(0xB4,b"\x00\x02",ok=False)
            await s.test(0xB6,b"\x00\x01",ok=False)
            await s.test(0xB8)
            print("INPUT TEST PASS")
            await s.test(0xB2,b"\x03")
            await s.test(0xB4,b"\x00\x01")
            await s.test(0xB4,b"\x01\x01")
            await s.expect(mode=3,mask=3,values=0,logical_q=0,physical_q=0,markers=0)
            await s.test(0xB4,b"\x00\x02")
            await s.expect(mode=3,mask=3,values=1,logical_q=1,physical_q=0,markers=1)
            await s.test(0xB4,b"\x01\x02")
            await s.expect(mode=3,mask=3,values=3,logical_q=3,physical_q=0,markers=1)
            await s.test(0xB6,b"\x00\x01",ok=False)
            await s.test(0xB4,b"\x00\x00")
            v=await s.expect(mask=2,values=2,physical_q=0)
            if (v["physical_i"]^v["effective_i"])&1: raise RuntimeError("Physical source not restored")
            await s.test(0xB8)
            await s.expect(mode=0,mask=0,physical_q=0,hold=1)
            print("PROGRAM TEST PASS (I/M/Q/timer; physical outputs inhibited)")
            await s.test(0xB2,b"\x02")
            await s.expect(mode=2,physical_q=0)
            await s.test(0xB4,b"\x00\x02",ok=False)
            if args.outputs:
                await s.test(0xB6,b"\x00\x01")
                await s.expect(mode=2,physical_q=1,logical_q=0)
                await s.test(0xB6,b"\x00\x00")
                await s.expect(mode=2,physical_q=0)
                print("OUTPUT TEST PASS (Q1 GPIO state, not contact feedback)")
            else:
                print("OUTPUT MODE PASS (no energization; --outputs enables Q1)")
            print("Waiting for 10s lease expiry...")
            await asyncio.sleep(11)
            await s.expect(mode=0,hold=1,physical_q=0)
            if await s.state()!=0: raise RuntimeError("Not STOP after expiry")
            print("LEASE TIMEOUT + STOP PASS")
        finally:
            await s.stop()
            if modified:
                print("RESTORING ORIGINAL PROGRAM IN STOP...")
                await s.write_program(original)
                await s.expect(mode=0,hold=1,physical_q=0)
                print("ORIGINAL RESTORE PASS; STOP HOLD")
        print("COMMISSIONING ESP BENCH PASS; explicit RUN required")
if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--address")
    ap.add_argument("--bench",action="store_true")
    ap.add_argument("--outputs",action="store_true",help="Q1 energization: use only on unloaded bench")
    ap.add_argument("--restore")
    args=ap.parse_args()
    if args.outputs and not args.bench: ap.error("--outputs requires --bench")
    try: asyncio.run(run(args))
    except Exception as e:
        print("FAIL:",repr(e)); sys.exit(1)
