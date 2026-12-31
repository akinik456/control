#!/usr/bin/env python3
"""Live test of the deployed LynraControl AI backend; no OpenAI key needed."""
import getpass
import json
import re
import urllib.request
import urllib.error
import urllib.parse
from pathlib import Path
import sys

ENDPOINT="https://europe-west1-lynracontrol.cloudfunctions.net/generateAiProgram"

def call(url,body,token=None):
    h={"Content-Type":"application/json"}
    if token: h["Authorization"]="Bearer "+token
    req=urllib.request.Request(url,data=json.dumps(body,ensure_ascii=False).encode("utf-8"),headers=h,method="POST")
    try:
        with urllib.request.urlopen(req,timeout=100) as r:
            return r.status,json.load(r)
    except urllib.error.HTTPError as e:
        try: data=json.loads(e.read())
        except Exception: data={}
        return e.code,data

def require(ok,what):
    if not ok: raise RuntimeError(what)

def main():
    status,_=call(ENDPOINT,{"prompt":"Test"})
    require(status==401,f"No-auth expected 401; got {status}")
    print("NO AUTH PASS (401)")
    # Use the app's existing public Firebase configuration, not any OpenAI secret.
    config=Path(__file__).resolve().parent.parent/"lynra_control"/"lib"/"firebase_options.dart"
    match=re.search(r"windows\s*=\s*FirebaseOptions\(\s*apiKey:\s*['\"]([^'\"]+)['\"]",config.read_text(encoding="utf-8"))
    require(bool(match),"Windows Firebase API configuration not found")
    api_key=match.group(1)
    email=input("LynraControl hesap e-postasi: ").strip()
    pw=getpass.getpass("LynraControl hesap sifresi (hidden): ")
    require(bool(email and pw),"Email/password missing")
    status,auth=call("https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?"+urllib.parse.urlencode({"key":api_key}),
                     {"email":email,"password":pw,"returnSecureToken":True})
    del pw
    require(status==200 and isinstance(auth.get("idToken"),str),f"Firebase sign-in failed, HTTP {status}")
    token=auth["idToken"]
    del auth
    print("FIREBASE AUTH PASS")
    # Same token, same project, known existing read-only endpoint.
    baseline=ENDPOINT.rsplit("/",1)[0]+"/listReadLinks"
    status,baseline_body=call(baseline,{},token)
    print("EXISTING ENDPOINT:",status,baseline_body.get("error","OK"))
    status,probe=call(ENDPOINT,{"prompt":""},token)
    print("AI ENDPOINT:",status,"CODE:",probe.get("code"),"ERROR:",probe.get("error"))
    require(status==400 and probe.get("code")=="PROMPT","AI authenticated empty prompt failed; check AI_AUTH_VERIFY_FAILED logs")
    print("EMPTY PROMPT PASS (400; no AI call)")
    status,data=call(ENDPOINT,{"prompt":"I2 ON ve I4 OFF ise Q3 7 saniye sonra acilsin. Kosul bozuldugunda Q3 2 saniye sonra kapansin."},token)
    require(status==200,f"AI request HTTP {status}, code={data.get('code')}, error={data.get('error')}")
    require(data.get("status")=="program" and isinstance(data.get("program"),dict),"Expected program")
    p=data["program"]
    require(p.get("formatVersion")==2 and p.get("steps")==[],"Program format")
    rules=[r for b in p["controlBlocks"] for r in b["groups"]]
    require(len(rules)==1,"Expected one rule")
    r=rules[0]
    if r.get("conditionGroups"):
        gs=r["conditionGroups"]
        cs=[c for g in gs for c in g["conditions"]]
        ops=r["groupOperators"]+[o for g in gs for o in g["conditionOperators"]]
    else:
        cs=r["conditions"];ops=r["conditionOperators"]
    require(sorted((x["inputIndex"],x["trigger"]) for x in cs)==[(2,"highLevel"),(4,"lowLevel")] and ops==["and"],"Wrong condition")
    require(len(r["actions"])==1,"Expected one action")
    a=r["actions"][0]
    require(a["type"]=="onOffDelay" and a["outputIndex"]==3 and a["timerTHMs"]==7000 and a["timerTLMs"]==2000
            and a["resetInputIndex"]==0 and not a["virtualStart"] and not a["timerRepeat"],"Wrong action")
    print("PROGRAM + SEMANTIC PASS")
    print("QUOTA:",data.get("quota"),"USAGE:",data.get("usage"))
    for expected,prompt in [
        ("clarify","Bir sensor gelince bir sure sonra motoru calistir."),
        ("unsupported","Analog 0-10V giristen PID ile analog 0-10V cikis kontrolu yap.")
    ]:
        status,data=call(ENDPOINT,{"prompt":prompt},token)
        require(status==200,f"{expected}: HTTP {status}, code={data.get('code')}")
        require(data.get("status")==expected and data.get("program") is None,f"{expected}: invalid response")
        print(expected.upper()+" PASS:",data.get("message"))
        print("QUOTA:",data.get("quota"))
    print("AI BACKEND PASS (3 model calls; no device connected or program uploaded)")
if __name__=="__main__":
    try: main()
    except Exception as e:
        print("FAIL:",str(e));sys.exit(1)
