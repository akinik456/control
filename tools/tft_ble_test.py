#!/usr/bin/env python3
"""LynraControl TFT config test. Requires Bleak only for Bluetooth operation."""
import argparse
import asyncio
import struct
import zlib

RX = "8d21a101-64c2-4c3a-9d1e-123456789abc"
TX = "8d21a102-64c2-4c3a-9d1e-123456789abc"
SIZE, HEADER, FIELD, MAX_CHUNK = 344, 12, 83, 192
STATUS = {0:"OK",1:"INVALID",2:"BUSY",3:"NO_SESSION",4:"CONFLICT",5:"OFFSET",6:"CRC",7:"STORAGE"}
MODES = {"standard":0,"custom":1,"mix":2}


def frame(kind, seq, payload=b""):
    h = bytearray(23)
    h[:4] = bytes((0x4c,0x43,1,23))
    h[16] = kind
    struct.pack_into("<IH", h, 17, seq, len(payload))
    raw = bytes(h) + payload
    return raw + struct.pack("<I", zlib.crc32(raw[2:]) & 0xffffffff)


def parse(raw):
    if len(raw) < 27 or raw[:4] != b"LC\x01\x17":
        return None
    seq, n = struct.unpack_from("<IH", raw, 17)
    if len(raw) != 27+n or struct.unpack_from("<I",raw,len(raw)-4)[0] != zlib.crc32(raw[2:-4]) & 0xffffffff:
        return None
    return raw[16], seq, raw[23:-4]


def status_ok(status):
    if status:
        raise RuntimeError("Device rejected request: " + STATUS.get(status,str(status)))


def show(raw, rev):
    if len(raw) != SIZE or raw[:5] != b"LDCF\x01":
        raise RuntimeError("Unsupported display configuration")
    mode, rotation, layout, std, cust = struct.unpack_from("<BBBHH",raw,5)
    print(f"Revision={rev}  mode={list(MODES)[mode]}  rotation={rotation}  layout={layout}  STANDARD={std}s  CUSTOM={cust}s")
    for i in range(layout):
        p=HEADER+i*FIELD
        r,a,typ,fid,fmt,dec,font,color=struct.unpack_from("<7BH",raw,p)
        title=raw[p+9:p+58].split(b"\0",1)[0].decode("utf-8")
        unit=raw[p+58:p+83].split(b"\0",1)[0].decode("utf-8")
        print(f"  Field {i+1}: {title} [{unit}] R{r}/A{a} type={typ} id={fid} format={fmt} dec={dec} font={font} color=0x{color:04X}")


class Session:
    def __init__(self, client):
        self.client=client
        self.queue=asyncio.Queue()
        self.seq=0
        # Existing protocol requires MTU >= 247 for its largest frames.
        # Adapt this test's requested chunk size to reported MTU.
        mtu=client.mtu_size
        self.chunk=min(MAX_CHUNK, mtu-3-27-7)
        if mtu<46:
            raise RuntimeError(f"ATT MTU {mtu} is too small; negotiate MTU 247 (e.g. Android nRF Connect).")
        print(f"ATT MTU={mtu}, chunk={self.chunk}")

    def notify(self, _sender, data):
        self.queue.put_nowait(bytes(data))

    async def exchange(self, kind, want, payload=b""):
        self.seq+=1
        seq=self.seq
        packet=frame(kind,seq,payload)
        for attempt in range(3):
            await self.client.write_gatt_char(RX,packet,response=True)
            deadline=asyncio.get_running_loop().time()+5
            while True:
                remaining=deadline-asyncio.get_running_loop().time()
                if remaining<=0:
                    break
                try:
                    candidate=await asyncio.wait_for(self.queue.get(),remaining)
                except asyncio.TimeoutError:
                    break
                v=parse(candidate)
                if v and v[0]==want and v[1]==seq:
                    return seq,v[2]
            print(f"Retry 0x{kind:02X} seq={seq} ({attempt+1}/3)")
        raise RuntimeError(f"No response for command 0x{kind:02X}")

    async def read(self):
        _,p=await self.exchange(0x90,0x91)
        if len(p)!=16:
            raise RuntimeError("Invalid INFO reply")
        status,ver,n,crc,rev,token=struct.unpack("<BBHIII",p)
        status_ok(status)
        if ver!=1 or n!=SIZE:
            raise RuntimeError("Unexpected config size/version")
        raw=bytearray()
        while len(raw)<n:
            off=len(raw)
            _,p=await self.exchange(0x92,0x93,struct.pack("<IHB",token,off,self.chunk))
            if len(p)<7:
                raise RuntimeError("Invalid DATA reply")
            status,t,o=struct.unpack_from("<BIH",p)
            status_ok(status)
            if t!=token or o!=off or not 0<len(p)-7<=min(self.chunk,n-off):
                raise RuntimeError("Unexpected read chunk")
            raw.extend(p[7:])
        if zlib.crc32(raw)&0xffffffff!=crc:
            raise RuntimeError("Record CRC mismatch")
        return bytes(raw),rev

    @staticmethod
    def write_reply(p,cmd,txid):
        if len(p)!=12:
            raise RuntimeError("Invalid WRITE reply")
        request,st,tx,nextoff,rev=struct.unpack("<BBIHI",p)
        status_ok(st)
        if request!=cmd or tx!=txid:
            raise RuntimeError("Unexpected transaction ID")
        return nextoff,rev

    async def write(self, raw, rev):
        seq,p=await self.exchange(0x94,0x9a,struct.pack("<IHI",rev,len(raw),zlib.crc32(raw)&0xffffffff))
        off,_=self.write_reply(p,0x94,seq)
        try:
            if off!=0:
                raise RuntimeError("Unexpected BEGIN offset")
            while off<len(raw):
                piece=raw[off:off+self.chunk]
                _,p=await self.exchange(0x96,0x9a,struct.pack("<IH",seq,off)+piece)
                nextoff,_=self.write_reply(p,0x96,seq)
                if nextoff!=off+len(piece):
                    raise RuntimeError("Unexpected next offset")
                off=nextoff
            _,p=await self.exchange(0x98,0x9a,struct.pack("<I",seq))
            nextoff,newrev=self.write_reply(p,0x98,seq)
            if nextoff!=len(raw):
                raise RuntimeError("Unexpected END offset")
            return newrev
        except Exception:
            # Safe if commit already happened: device returns NO_SESSION.
            try:
                await self.exchange(0x9c,0x9a,struct.pack("<I",seq))
            except Exception:
                pass
            raise


def change(raw,args):
    b=bytearray(raw)
    if args.mode is not None: b[5]=MODES[args.mode]
    if args.rotation is not None: b[6]=args.rotation
    if args.standard is not None: struct.pack_into("<H",b,8,args.standard)
    if args.custom is not None: struct.pack_into("<H",b,10,args.custom)
    if any(v is not None for v in (args.title,args.unit,args.color,args.font,args.decimals)):
        if args.field<1 or args.field>b[7]:
            raise RuntimeError("Field not in current layout")
        p=HEADER+(args.field-1)*FIELD
        for text,off,cap,maxchars in ((args.title,p+9,49,24),(args.unit,p+58,25,12)):
            if text is not None:
                v=text.encode("utf-8")
                if len(v)>=cap or len(text)>maxchars or b"\0" in v:
                    raise RuntimeError("Title or unit too long")
                b[off:off+cap]=v+b"\0"*(cap-len(v))
        if args.color is not None: struct.pack_into("<H",b,p+7,args.color)
        if args.font is not None: b[p+6]=args.font
        if args.decimals is not None: b[p+5]=args.decimals
    return bytes(b)


async def main(args):
    from bleak import BleakClient, BleakScanner
    if args.address:
        target=args.address
    else:
        found=[d for d in await BleakScanner.discover(timeout=6) if d.name=="LynraControl"]
        if len(found)!=1:
            for d in found: print("Found:",d.address,d.name)
            raise RuntimeError("Expected exactly one available LynraControl; disconnect phone or use --address.")
        target=found[0]
    async with BleakClient(target,timeout=20) as client:
        session=Session(client)
        await client.start_notify(TX,session.notify)
        raw,rev=await session.read()
        show(raw,rev)
        modified=change(raw,args)
        if modified!=raw:
            print("Writing requested configuration...")
            newrev=await session.write(modified,rev)
            actual,readrev=await session.read()
            if actual!=modified or newrev!=readrev:
                raise RuntimeError("Readback mismatch")
            print("WRITE + READBACK PASS")
            show(actual,readrev)
        else:
            print("READ PASS (no changes)")
        await client.stop_notify(TX)


def bounded(low,high):
    def convert(v):
        try:
            n=int(v,0)
        except ValueError:
            raise argparse.ArgumentTypeError("Expected an integer")
        if not low<=n<=high:
            raise argparse.ArgumentTypeError(f"Expected {low}..{high}")
        return n
    return convert


def self_test():
    p=b"123456789";assert zlib.crc32(p)&0xffffffff==0xcbf43926
    f=frame(0x90,1)
    assert len(f)==27 and parse(f)==(0x90,1,b"")
    assert parse(f[:-1]+bytes([f[-1]^1])) is None
    assert parse(frame(0x92,2,struct.pack("<IHB",1,0,192)))[0]==0x92
    print("Frame/CRC self-test PASS")
    print("nRF Connect INFO frame:",f.hex(" "))
    print("nRF Connect chunk 0:",frame(0x92,2,struct.pack("<IHB",1,0,192)).hex(" "))
    print("nRF Connect chunk 192:",frame(0x92,3,struct.pack("<IHB",1,192,192)).hex(" "))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--address")
    p.add_argument("--mode",choices=MODES)
    p.add_argument("--rotation",type=int,choices=range(4))
    p.add_argument("--standard",type=bounded(1,3600),metavar="1..3600")
    p.add_argument("--custom",type=bounded(1,3600),metavar="1..3600")
    p.add_argument("--field",type=int,default=1,choices=range(1,5))
    p.add_argument("--title");p.add_argument("--unit")
    p.add_argument("--color",type=bounded(0,65535),metavar="0x0000..0xffff")
    p.add_argument("--font",type=int,choices=range(1,4))
    p.add_argument("--decimals",type=int,choices=range(7))
    p.add_argument("--self-test",action="store_true")
    args=p.parse_args()
    try:
        if args.self_test: self_test()
        else: asyncio.run(main(args))
    except Exception as e:
        raise SystemExit(f"FAIL: {e}")
