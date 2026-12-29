#!/usr/bin/env python3
"""Create station codes on the server and restart the app to use them.

    python3 server/add_stations.py [how many]      (default 5)

Makes station-1, station-2, ... in server/.env. Codes that already exist are
kept and printed again, so it is safe to run more than once.
"""
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request

LINE = re.compile(r'^\s*NODE_TOKENS\s*=(.*)$', re.M)


def setting(env, name, default):
    m = re.search(rf'^\s*{name}\s*=\s*["\']?([^"\'\s#]*)', env, re.M)
    return m.group(1) if m and m.group(1) else default


def add(env, count):
    """Returns (new .env text, {name: code})."""
    m = LINE.search(env)
    raw = m.group(1).strip() if m else ''
    if len(raw) > 1 and raw[0] == raw[-1] and raw[0] in '\'"':
        raw = raw[1:-1]
    tokens = json.loads(raw or '{}')
    names = {n: t for t, n in tokens.items()}
    for i in range(1, count + 1):
        if f'station-{i}' not in names:
            names[f'station-{i}'] = secrets.token_hex(24)
    line = "NODE_TOKENS='" + json.dumps({t: n for n, t in names.items()}, separators=(',', ':')) + "'"
    if m:
        env = env[:m.start()] + line + env[m.end():]
    else:
        env = env.rstrip('\n') + '\n' + line + '\n'
    return env, names


def accepted(port, code):
    # An empty report: 400 means the code was recognised, 401 that it wasn't.
    req = urllib.request.Request(f'http://127.0.0.1:{port}/api/ingest', b'{}', {'Authorization': f'Bearer {code}'})
    try:
        urllib.request.urlopen(req, timeout=5)
    except urllib.error.HTTPError as e:
        return e.code == 400
    except OSError:
        return False
    return False


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    if not os.path.exists('compose.yaml') or not os.path.exists('.env'):
        sys.exit('Run this from the drone-log/server folder, where .env is.')
    with open('.env') as f:
        old = f.read()
    try:
        new, names = add(old, count)
    except ValueError:
        sys.exit("NODE_TOKENS in .env isn't readable. Nothing was changed.")
    if new != old:
        shutil.copy2('.env', '.env.bak')
        with open('.env', 'w') as f:
            f.write(new)
    subprocess.run(['docker', 'compose', 'up', '-d', 'app'], check=True, stdin=subprocess.DEVNULL)
    port = setting(new, 'APP_PORT', '8787')
    wanted = [f'station-{i}' for i in range(1, count + 1)]
    for _ in range(30):
        if all(accepted(port, names[n]) for n in wanted):
            break
        time.sleep(1)
    else:
        sys.exit("The app restarted but isn't accepting the codes. Look at: docker compose logs app")
    print('\nThe server accepts these codes. Use one line per board, and keep them private:\n')
    for n in wanted:
        print(f'{n}  {names[n]}')


if __name__ == '__main__':
    main()
