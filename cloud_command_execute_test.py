import json, time, uuid, subprocess
last = None
while True:
    c = input("\n1 MANUAL ON | 2 Q1 ON | 3 Q1 OFF | 4 I1 ON | 5 HEARTBEAT | 6 MANUAL OFF | 7 Repeat | q Exit: ").strip()
    if c == "q": break
    if c == "7":
        if last is None: continue
        cmd = last
    elif c in "123456" and len(c)==1:
        created = time.time_ns() // 1000000 - 1000
        cmd = dict(id=uuid.uuid4().hex, type={"1":"MANUAL","2":"SET_OUTPUT","3":"SET_OUTPUT","4":"SET_INPUT","5":"HEARTBEAT","6":"MANUAL"}[c], createdAt=created, expiresAt=created+120000)
        if c != "5": cmd["value"] = c not in ("3","6")
        if c in ("2","3","4"): cmd["index"] = 0
        last = cmd
    else: continue
    payload = json.dumps(cmd, separators=(",",":"))
    print(payload)
    try:
        subprocess.run(["clip.exe"], input=payload.encode("ascii"), check=True)
        print("Copied. Replace entire commands node.")
    except (OSError, subprocess.CalledProcessError):
        print("Copy JSON above.")
