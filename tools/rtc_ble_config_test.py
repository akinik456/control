#!/usr/bin/env python3
"""RTC BLE management / solar bench. Requires rtc_ble_test.py in same folder."""
import argparse
import asyncio
import json
import math
import struct
import sys
import time
from pathlib import Path
from rtc_ble_test import Session, TX, rtc, group, parse, frame

FMT = "<BBBBQHBBIiiiiII"
STATUS = {1:"INVALID", 2:"BUSY/STOP REQUIRED", 3:"FAILED", 4:"RANGE", 5:"UNAVAILABLE"}


def decode(p):
    if not p:
        raise RuntimeError("Empty RTC response")
    if p[0]:
        raise RuntimeError("RTC request rejected: " + STATUS.get(p[0], str(p[0])))
    if len(p) != struct.calcsize(FMT):
        raise RuntimeError("Unexpected RTC response length")
    _, version, valid, solar, utc, year, month, day, sec, offset, lat, lon, loc, sunrise, sunset = struct.unpack(FMT,p)
    if version != 1 or valid not in (0,1) or solar not in (0,1) or loc not in (0,1):
        raise RuntimeError("RTC version/flags invalid")
    if valid and (not 1 <= month <= 12 or not 1 <= day <= 31 or sec >= 86400):
        raise RuntimeError("Invalid local date/time")
    if solar and (not valid or not loc or not 0 <= sunrise < sunset < 86400):
        raise RuntimeError("Invalid solar data")
    return dict(valid=valid, solar=solar, utc=utc, date=(year,month,day), sec=sec,
                config=(offset,lat,lon,loc), sunrise=sunrise,sunset=sunset)


def hhmmss(s):
    return f"{s//3600:02}:{s//60%60:02}:{s%60:02}"


def show(s):
    offset,lat,lon,loc=s["config"]
    print(f"RTC valid={s['valid']} UTC={s['utc']} offset={offset}min location={loc}")
    if s["valid"]:
        y,m,d=s["date"]
        print(f"LOCAL {y:04}-{m:02}-{d:02} {hhmmss(s['sec'])}")
    if loc:
        print(f"LAT={lat/1000000:.6f} LON={lon/1000000:.6f}")
    if s["solar"]:
        print(f"SUNRISE={hhmmss(s['sunrise'])} SUNSET={hhmmss(s['sunset'])}")
    else:
        print("SOLAR unavailable")


async def read_rtc(s):
    return decode(await s.request(0xA0,0xA1))


async def write_rtc(s, config):
    result=decode(await s.request(0xA2,0xA3,struct.pack("<iiii",*config)))
    if result["config"] != tuple(config):
        raise RuntimeError("SET CONFIG response differs")
    result=await read_rtc(s)
    if result["config"] != tuple(config):
        raise RuntimeError("GET CONFIG readback differs")
    print("RTC CONFIG WRITE + READBACK PASS")
    return result


def make_solar_program():
    def astro(start_ref,start,end_ref,end):
        return rtc(dict(type="astronomical",weekdays=127,
                        start=dict(reference=start_ref,seconds=start),
                        end=dict(reference=end_ref,seconds=end)))
    groups=[
        group("night", [astro("sunset",0,"sunrise",0)],1),
        group("day", [astro("sunrise",0,"sunset",0)],2),
        group("evening", [astro("sunset",-900,"fixed",86400)],3),
        group("day_offsets", [astro("sunrise",600,"sunset",-600)],4),
    ]
    return json.dumps(dict(formatVersion=3,name="RTC solar bench",
                           controlBlocks=[dict(id="b1",groups=groups)]),separators=(",",":")).encode()


def expected(s):
    if not s["solar"]:
        raise RuntimeError("Cannot test real sun events without solar times")
    sec,a,b=s["sec"],s["sunrise"],s["sunset"]
    if not 900 <= b < 86400 or a+600 >= b-600 or b-600<0:
        raise RuntimeError("Solar sample is unsuitable for this specific bench program")
    # These four simple intervals avoid extreme-latitude and cross-midnight
    # offsets; night uses yesterday's sunset and today's sunrise.
    night=sec<a or sec>=b
    day=a<=sec<b
    evening=b-900<=sec
    reduced=a+600<=sec<b-600
    return int(night)|(int(day)<<1)|(int(evening)<<2)|(int(reduced)<<3)


def near_boundary(s):
    a,b,sec=s["sunrise"],s["sunset"],s["sec"]
    return min(abs(sec-x) for x in (0,86400,a,b,b-900,a+600,b-600))<=3


async def solar_check(s):
    for _ in range(12):
        before=await read_rtc(s)
        i,o,manual=await s.io()
        after=await read_rtc(s)
        if manual:
            raise RuntimeError("Manual mode active")
        if not before["solar"] or not after["solar"]:
            raise RuntimeError("Solar times unavailable")
        if before["date"]!=after["date"] or near_boundary(before) or near_boundary(after):
            await asyncio.sleep(1)
            continue
        want=expected(after)
        if expected(before)!=want:
            await asyncio.sleep(1)
            continue
        show(after)
        print(f"IO input=0x{i:08X} output=0x{o:08X} expected=0x{want:08X}")
        if o==want:
            print("SOLAR BENCH PASS (sunrise/sunset + signed offsets + fixed endpoint)")
            return
        await asyncio.sleep(.5)
    raise RuntimeError("Solar IO mismatch or interval boundary")


def config_for(args):
    lat,lon=args.lat,args.lon
    if not (math.isfinite(lat) and math.isfinite(lon) and -90<=lat<=90 and -180<=lon<=180 and -840<=args.offset<=840):
        raise RuntimeError("Invalid location/offset")
    return (args.offset,round(lat*1e6),round(lon*1e6),1)


async def bench(s,args,original_cfg):
    # This script uses unloaded bench hardware only. Save a verified program
    # and settings before changing anything. Do not overwrite backups.
    original=await s.read_program()
    parsed=json.loads(original)
    if parsed.get("formatVersion") not in (1,2,3):
        raise RuntimeError("Unsupported original program; refusing test")
    stamp=time.strftime("%Y%m%d_%H%M%S")
    prog=Path("rtc_solar_backup_"+stamp+".json")
    conf=Path("rtc_solar_backup_"+stamp+"_settings.json")
    with prog.open("xb") as f:
        f.write(original)
    with conf.open("x",encoding="utf-8") as f:
        json.dump(list(original_cfg),f)
    if prog.read_bytes()!=original or tuple(json.loads(conf.read_text()))!=tuple(original_cfg):
        raise RuntimeError("Backup verification failed")
    print("BACKUPS:",prog.resolve(),conf.resolve())
    target=config_for(args)
    if (await s.io())[2]:
        raise RuntimeError("Disable manual mode before testing")
    was_run=await s.state()==2
    if was_run:
        # Same-value write must be denied in RUN, so no settings change.
        response=await s.request(0xA2,0xA3,struct.pack("<iiii",*original_cfg))
        if response!=b"\x02":
            raise RuntimeError("RUN write guard failed")
        print("RUN WRITE BLOCK PASS")
    try:
        await s.stop()
        result=await write_rtc(s,target)
        show(result)
        if not result["solar"]:
            raise RuntimeError("Clock or solar times not valid; check location/NTP")
        await s.write_program(make_solar_program())
        await solar_check(s)
    finally:
        print("RESTORING ORIGINAL SETTINGS AND PROGRAM...")
        try:
            await s.stop()
            try:
                await write_rtc(s,original_cfg)
                print("ORIGINAL RTC SETTINGS RESTORE PASS")
            finally:
                await s.write_program(original)
                print("ORIGINAL PROGRAM RESTORE + READBACK PASS")
        except BaseException:
            print("RESTORE NOT FULLY VERIFIED. Backups:",prog.resolve(),conf.resolve(),file=sys.stderr)
            raise
        finally:
            await s.stop()
            print("PLC STOP")


async def main(args):
    from bleak import BleakClient, BleakScanner
    if args.address:
        target=args.address
    else:
        found=[d for d in await BleakScanner.discover(timeout=6) if d.name=="LynraControl"]
        if len(found)!=1:
            raise RuntimeError("Expected one LynraControl; disconnect phone or specify --address")
        target=found[0]
    async with BleakClient(target,timeout=20) as client:
        s=Session(client)
        await client.start_notify(TX,s.notify)
        state=await s.state()
        print("PLC STATE",state)
        original=await read_rtc(s)
        show(original)
        if args.solar_bench:
            await bench(s,args,original["config"])
        elif args.set_location or args.sync_clock or args.clear_location:
            if state!=0 or (await s.io())[2]:
                raise RuntimeError("STOP device and disable manual mode before modifying RTC")
            if args.set_location:
                show(await write_rtc(s,config_for(args)))
            elif args.clear_location:
                old=original["config"]
                show(await write_rtc(s,(old[0],0,0,0)))
            else:
                # Explicit opt-in only; system may be re-synchronized by SNTP.
                utc=int(time.time())
                reply=decode(await s.request(0xA4,0xA5,struct.pack("<Q",utc)))
                if not reply["valid"] or abs(reply["utc"]-utc)>5:
                    raise RuntimeError("UTC set/read reply mismatch")
                print("UTC SET PASS (ESP system clock)")
                show(reply)
        else:
            print("RTC READ PASS (no changes)")


def self_test():
    p=struct.pack(FMT,0,1,1,1,1767225600,2026,1,1,0,180,39930000,32860000,1,28800,63000)
    s=decode(p)
    assert struct.calcsize(FMT)==44 and expected(s)==1
    s["sec"]=12*3600; assert expected(s)==10
    s["sec"]=63000-300; assert expected(s)==6
    a=json.loads(make_solar_program());assert a["formatVersion"]==3 and len(a["controlBlocks"][0]["groups"])==4
    assert parse(frame(0xA0,7))==(0xA0,7,b"")
    print("RTC protocol/solar expectation self-test PASS")


if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--address")
    ap.add_argument("--lat",type=float,default=39.93,help="Sample Ankara latitude for bench testing")
    ap.add_argument("--lon",type=float,default=32.86,help="Sample Ankara longitude for bench testing")
    ap.add_argument("--offset",type=int,default=180)
    modes=ap.add_mutually_exclusive_group()
    modes.add_argument("--solar-bench",action="store_true",help="Unloaded bench only; backup, test, restore, STOP")
    modes.add_argument("--set-location",action="store_true",help="Persist location; requires STOP")
    modes.add_argument("--clear-location",action="store_true",help="Clear saved location; requires STOP")
    modes.add_argument("--sync-clock",action="store_true",help="Explicitly set clock using PC UTC; requires STOP")
    modes.add_argument("--self-test",action="store_true")
    args=ap.parse_args()
    try:
        if args.self_test:self_test()
        else:asyncio.run(main(args))
    except (Exception,KeyboardInterrupt) as exc:
        print("FAIL:",repr(exc),file=sys.stderr)
        sys.exit(1)
