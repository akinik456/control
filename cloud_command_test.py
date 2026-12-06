import json
import time
import uuid
import subprocess

while True:
    choice = input('\n1: Valid Q1 ON | 2: Expired | 3: Invalid index | 4: Invalid type | q: Exit\nSelect: ').strip()
    if choice.lower() == 'q':
        break
    if choice not in ('1', '2', '3', '4'):
        continue
    now = time.time_ns() // 1_000_000
    created = now - (130000 if choice == '2' else 1000)
    cmd = dict(id=uuid.uuid4().hex, type='RUN' if choice == '4' else 'SET_OUTPUT', index=99 if choice == '3' else 0, value=True, createdAt=created, expiresAt=created+120000)
    payload = json.dumps(cmd, separators=(',', ':'))
    print(payload)
    try:
        subprocess.run(['clip.exe'], input=payload.encode('ascii'), check=True)
        print('Copied. Replace the entire commands node immediately.')
    except (OSError, subprocess.CalledProcessError):
        print('Clipboard unavailable; copy the JSON above.')
