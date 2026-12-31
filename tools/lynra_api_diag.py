#!/usr/bin/env python3
"""OpenAI API diagnostics; never prints or saves the API key."""
import getpass
import json
import os
import re
import urllib.request
import urllib.error
import sys

def safe(value,key):
    text=str(value)
    if key: text=text.replace(key,"[REDACTED]")
    return re.sub(r"sk-[A-Za-z0-9_*-]+","[REDACTED]",text)

def test(key,label,path,payload=None):
    headers={"Authorization":"Bearer "+key}
    data=None
    if payload is not None:
        headers["Content-Type"]="application/json"
        data=json.dumps(payload).encode("utf-8")
    req=urllib.request.Request("https://api.openai.com/v1/"+path,
        headers=headers,data=data,method="POST" if data is not None else "GET")
    print("\n"+label, "request bytes =",len(data or b""),flush=True)
    try:
        with urllib.request.urlopen(req,timeout=60) as response:
            result=json.load(response)
            print("HTTP",response.status,"REQUEST ID:",response.headers.get("x-request-id","-"))
            if path=="models/gpt-6-luna":
                print("MODEL ID:",result.get("id"))
            else:
                print("RESPONSE MODEL:",result.get("model"),"STATUS:",result.get("status"),"USAGE:",result.get("usage"))
            return True
    except urllib.error.HTTPError as exc:
        body=exc.read(4096).decode("utf-8",errors="replace")
        print("HTTP",exc.code,"REASON:",safe(exc.reason,key))
        for name in ("x-request-id","content-type","server","content-length","via"):
            print(name+":",safe(exc.headers.get(name,"-"),key))
        print("BODY:",safe(body,key) if body else "(empty)")
        return False
    except Exception as exc:
        print("FAIL:",type(exc).__name__,safe(exc,key))
        return False

def main():
    print("ENV OPENAI_API_KEY present:",bool(os.environ.get("OPENAI_API_KEY")))
    print("Proxy configuration present:",bool(urllib.request.getproxies()))
    print("This diagnostic always asks for the key; environment key is not used.")
    key=getpass.getpass("OpenAI API key (hidden): ").strip()
    if not key or not key.isascii() or any(c.isspace() for c in key) or not key.startswith("sk-"):
        print("FAIL: key format invalid; paste only the sk-... key, without Bearer or quotes.")
        return 1
    if not test(key,"A: AUTHENTICATED MODEL GET","models/gpt-6-luna"):
        return 1
    if not test(key,"B: MINIMAL RESPONSE POST","responses",{
        "model":"gpt-6-luna","input":"Reply exactly OK.","max_output_tokens":100,"store":False}):
        return 1
    print("DIAGNOSTIC PASS")
    return 0
if __name__=="__main__":
    sys.exit(main())
