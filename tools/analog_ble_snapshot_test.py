#!/usr/bin/env python3
"""LynraControl analog firmware bench. Disconnect all physical loads first."""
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

    async def analog(self, **expected):
        p=await self.request(0xBE,0xBF,b"",timeout=3)
        if len(p)<33 or p[0]!=1 or len(p)!=33+p[32]:
            raise RuntimeError("Invalid A1 snapshot: "+p.hex())
        _,flags,typ,decimals,raw,scaled,lo,hi,n=struct.unpack_from("<BBBBiqqqB",p)
        a=dict(configured=bool(flags&1),used=bool(flags&2),present=bool(flags&4),
            valid=bool(flags&8),test=bool(flags&16),bench=bool(flags&32),
            hardware=bool(flags&64),type=typ,decimals=decimals,raw=raw,scaled=scaled,
            minimum=lo,maximum=hi,unit=p[33:].decode("utf-8"))
        for k,v in expected.items():
            if a[k]!=v: raise RuntimeError(f"A1 {k}: expected {v}; actual={a}")
        return a

    async def expect(self, **expected):
        deadline=time.monotonic()+4
        while time.monotonic()<deadline:
            s=await self.test()
            if all(s[k]==v for k,v in expected.items()):
                return s
            await asyncio.sleep(.1)
        raise RuntimeError(f"Snapshot mismatch expected={expected}, actual={s}")


def analog(low=120000000, h=5000000, unit="bar", channel=1):
    return dict(inputIndex=35, expectedState=True, trigger="highLevel", negated=False,
                analog=dict(channel=channel, op="ge", low=low, high=0, hysteresis=h, unit=unit))

def digital():
    return dict(inputIndex=1, trigger="highLevel", expectedState=True, negated=False)

def group(name, conditions, output, logic="and"):
    return dict(id=name, logicOperator=logic, outputBehavior="followCondition",
                runPolicy="repeat", executionMode="continuous", retriggerBehavior="ignore",
                conditionLostBehavior="continueRunning", conditions=conditions,
                actions=[dict(type="setOutput", outputIndex=output, outputState=True)])

def profile(typ="current", lo=0, hi=200000000, unit="bar", channel=1):
    return dict(channel=channel, type=typ, engineeringMin=lo, engineeringMax=hi, unit=unit, decimals=1)

def fixture(voltage=False, missing_config=False):
    if voltage:
        groups=[group("v", [analog(-50000000, 0, "C")], 1)]
        settings=[profile("voltage", -50000000, 150000000, "C")]
    else:
        groups=[group("a", [analog()], 1), group("b", [analog(), digital()], 2, "or")]
        settings=[profile()]
    data=dict(formatVersion=5, name="Analog bench", controlBlocks=[dict(id="b1", groups=groups)])
    if not missing_config:
        data["analogInputs"]=settings
    return json.dumps(data,separators=(",",":"),ensure_ascii=True).encode()

async def set_raw(s, raw, valid=True, ok=True):
    return await s.test(0xBC,struct.pack("<Bi",int(valid),raw),ok=ok)

async def rejected_upload(s, raw, previous):
    await s.request(0xBA,0x02,struct.pack("<II",len(raw),crc(raw)),timeout=30)
    for off in range(0,len(raw),s.chunk):
        await s.request(0x11,0x02,raw[off:off+s.chunk],timeout=3,retry=True)
    await s.request(0x12,0x30,timeout=30)
    if await s.read_program()!=previous:
        raise RuntimeError("Invalid program replaced previous flash")
    print("MISSING SETTINGS REJECTED; FLASH UNCHANGED PASS")

async def run(args):
    from bleak import BleakClient,BleakScanner
    target=args.address
    if not target:
        found=[d for d in await BleakScanner.discover(timeout=6) if d.name=="LynraControl"]
        if len(found)!=1: raise RuntimeError("Expected one LynraControl; disconnect other BLE clients or use --address")
        target=found[0]
    async with BleakClient(target,timeout=20) as client:
        s=Session(client)
        await client.start_notify(TX,s.notify)
        print("PLC STATE",await s.state())
        print("A1 READ PASS:",await s.analog())
        if not args.bench and not args.restore:
            print("READ ONLY:",await s.test())
            return
        if (await s.io())[2]: raise RuntimeError("Disable legacy manual mode first")
        if await s.state()==3: raise RuntimeError("Existing TEST active")
        original=await s.read_program()
        path=Path("analog_backup_"+time.strftime("%Y%m%d_%H%M%S")+".json")
        with path.open("xb") as f: f.write(original)
        if path.read_bytes()!=original: raise RuntimeError("Backup verification failed")
        print("BACKUP PASS:",path.resolve(),flush=True)
        await s.stop()
        if args.restore:
            await s.write_program(Path(args.restore).read_bytes())
            await s.expect(mode=0,hold=1,physical_q=0)
            print("RESTORE PASS; STOP HOLD")
            return
        try:
            current=fixture()
            await s.write_program(current)
            await s.expect(mode=0,hold=1,physical_q=0)
            await s.analog(configured=True,used=True,test=False,present=False,valid=False,hardware=False,type=1,unit="bar",decimals=1,minimum=0,maximum=200000000)
            await rejected_upload(s,fixture(missing_config=True),current)
            await s.expect(mode=0,hold=1,physical_q=0)
            await set_raw(s,13600,ok=False)
            # Explicit RUN also must remain STOP until a physical ADC driver exists.
            state=await s.request(0x20,0x30)
            if state!=b"\x00" or await s.state()!=0:
                raise RuntimeError("Analog RUN was not blocked")
            print("ANALOG RUN + OUTSIDE-TEST INJECTION BLOCK PASS")
            await s.test(0xB2,b"\x03")
            await s.test(0xB4,b"\x00\x01")
            await s.expect(mode=3,logical_q=0,physical_q=0)
            for raw, expected in [(13520,0),(13600,3),(13440,3),(13200,0),(13600,3),(0,0)]:
                await set_raw(s,raw)
                await s.expect(mode=3,logical_q=expected,physical_q=0)
                a=await s.analog(test=True,present=True,valid=raw!=0,raw=raw,bench=True)
                if raw==13600 and a["scaled"]!=120000000: raise RuntimeError("Wrong scale")
                print(f"RAW {raw/1000:g} mA Q=0x{expected:X} physical Q=0 PASS")
            await s.test(0xB4,b"\x00\x02")
            await set_raw(s,13600,False)
            await s.expect(mode=3,logical_q=0,physical_q=0)
            await s.analog(test=True,present=False,valid=False)
            print("INVALID ANALOG + DIGITAL OR INHIBIT PASS")
            await set_raw(s,13600)
            await s.expect(mode=3,logical_q=3,physical_q=0)
            print("Waiting for commissioning lease expiry...")
            await asyncio.sleep(11)
            await s.expect(mode=0,hold=1,physical_q=0)
            await s.analog(test=False,present=False,valid=False)
            await s.test(0xB2,b"\x03")
            await s.expect(mode=3,logical_q=0,physical_q=0)
            await s.analog(test=True,present=False,valid=False)
            await s.test(0xB8)
            print("TIMEOUT + NEW SESSION RAW RESET PASS")
            await s.write_program(fixture(voltage=True))
            await s.test(0xB2,b"\x03")
            for raw, expected in [(0,1),(5000000,1),(10000000,1),(-1,0)]:
                await set_raw(s,raw)
                await s.expect(mode=3,logical_q=expected,physical_q=0)
                a=await s.analog(test=True,present=True,valid=raw>=0,raw=raw,type=0,unit="C")
                if raw==0 and a["scaled"]!=-50000000: raise RuntimeError("Wrong negative scale")
            print("VOLTAGE 0 V VALID + NEGATIVE SCALE PASS")
            await s.test(0xB8)
        finally:
            await s.stop()
            print("RESTORING ORIGINAL PROGRAM IN STOP...")
            await s.write_program(original)
            await s.expect(mode=0,hold=1,physical_q=0)
            print("ORIGINAL RESTORE PASS; STOP HOLD")
        print("ANALOG BLE SNAPSHOT BENCH PASS; explicit RUN required for original digital program")

if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--address")
    ap.add_argument("--bench",action="store_true")
    ap.add_argument("--restore")
    args=ap.parse_args()
    try: asyncio.run(run(args))
    except Exception as e:
        print("FAIL:",repr(e)); sys.exit(1)
