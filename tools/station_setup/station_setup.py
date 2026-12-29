"""Flash, set up and test drone-log stations over USB, one board after another.

Run through setup.sh. WiFi passwords and station codes go straight to the
board and are not written to this computer.
"""
import getpass
import os
import re
import subprocess
import sys
import time

import serial
from serial.tools import list_ports

HERE = os.path.dirname(os.path.abspath(__file__))
PARTS = [('0x0', 'bootloader.bin'), ('0x8000', 'partitions.bin'),
         ('0xe000', 'boot_app0.bin'), ('0x10000', 'firmware.bin')]
# Espressif, WCH (CH34x), Silicon Labs (CP210x), FTDI
USB_VENDORS = {0x303A, 0x1A86, 0x10C4, 0x0403}
CODE = re.compile(r'\b[0-9a-f]{48}\b')


class SetupError(Exception):
    pass


def ports():
    return sorted(p.device for p in list_ports.comports() if p.vid in USB_VENDORS)


def wait_for_port(seconds=None):
    end = None if seconds is None else time.time() + seconds
    hinted, start = False, time.time()
    while end is None or time.time() < end:
        found = ports()
        if len(found) == 1:
            return found[0]
        if len(found) > 1:
            print('More than one board or cable is plugged in:')
            for i, p in enumerate(found, 1):
                print(f'  {i}. {p}')
            pick = input('Unplug the others and press Enter, or type a number: ').strip()
            if pick.isdigit() and 1 <= int(pick) <= len(found):
                return found[int(pick) - 1]
            continue
        if not hinted and time.time() - start > 15:
            hinted = True
            print("  Still don't see a board. Try the other USB-C socket, or another cable:")
            print('  many cables only carry power.')
        time.sleep(0.5)
    raise SetupError('The board did not come back after flashing. Unplug it, plug it in, and try again.')


def flash(port):
    args = [sys.executable, '-m', 'esptool', '--chip', 'esp32s3', '--port', port, '--baud', '460800', 'write_flash']
    for offset, name in PARTS:
        args += [offset, os.path.join(HERE, name)]
    print('Flashing (under a minute)...')
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode:
        print(r.stdout[-1200:])
        raise SetupError('Flashing failed. Hold BOOT, tap RST, let go of BOOT, then try again.')


class Board:
    def __init__(self, port):
        self.s = serial.Serial(port, 115200, timeout=0.3, write_timeout=5)

    def close(self):
        self.s.close()

    def ask(self, line, seconds=5):
        """Sends one command and returns its '@' reply, or None."""
        self.s.reset_input_buffer()
        self.s.write((line + '\n').encode())
        end, buf = time.time() + seconds, b''
        while time.time() < end:
            buf += self.s.read(256)
            *lines, buf = buf.split(b'\n')
            for raw in lines:
                text = raw.decode('utf-8', 'replace').strip()
                if text.startswith('@'):
                    return text
        return None

    def do(self, line):
        if self.ask(line) != '@OK':
            raise SetupError('The board did not accept that setting. Try again.')


def connect(seconds=20):
    """Opens the board once its new firmware answers."""
    end = time.time() + seconds
    while time.time() < end:
        board = None
        try:
            board = Board(wait_for_port(seconds))
            hello = board.ask('HELLO', 2)
            if hello and hello.startswith('@HELLO drone-log'):
                return board, dict(w.split('=', 1) for w in hello.split() if '=' in w)
        except (OSError, serial.SerialException):
            pass
        if board:
            board.close()
        time.sleep(0.5)
    return None, None


def connect_or_help():
    board, info = connect()
    if not board:
        input('The board is flashed but not answering. Tap its RST button, then press Enter: ')
        board, info = connect()
    if not board:
        raise SetupError('Still no answer. Move the cable to the other USB-C socket and try this board again.')
    return board, info


def ask_network():
    while True:
        ssid = input('WiFi name (must be 2.4 GHz): ').strip()
        if 0 < len(ssid.encode()) <= 32:
            break
    while True:
        password = getpass.getpass('WiFi password (hidden while you type; Enter if none): ')
        if not password or 8 <= len(password.encode()) <= 63:
            return ssid, password
        print('  WiFi passwords are 8 to 63 characters.')


def ask_networks(previous):
    if previous:
        names = ', '.join(n for n, _ in previous)
        if input(f'Use the same WiFi as the last board ({names})? [Y/n] ').strip().lower() not in ('n', 'no'):
            return previous
    nets = [ask_network()]
    while len(nets) < 4 and input('Add another WiFi, for where it will live? [y/N] ').strip().lower() in ('y', 'yes'):
        nets.append(ask_network())
    return nets


def ask_code(used):
    while True:
        m = CODE.search(input("Paste this board's station line or code from the server: ").lower())
        if not m:
            print("  That doesn't have a 48-character code in it.")
        elif m.group() in used:
            print('  You already used that one on another board. Each board needs its own.')
        else:
            return m.group()


def configure(board, nets, code):
    board.do('CLEAR')
    for ssid, password in nets:
        board.do(f'WIFI {ssid.encode().hex()} {password.encode().hex() or "-"}')
    board.do(f'TOKEN {code}')
    board.do('SAVE')


def explain(reply):
    """Returns (worked, what to say, which setting to ask for again)."""
    if not reply:
        return False, 'The board stopped answering during the test.', None
    got = dict(w.split('=', 1) for w in reply.split() if '=' in w)
    wifi, http = got.get('wifi'), int(got.get('http', 0))
    if wifi == 'notfound':
        return False, "It can't find that WiFi. Check the name, and that it's a 2.4 GHz network.", 'wifi'
    if wifi == 'password':
        return False, 'The WiFi turned it away. Check the password.', 'wifi'
    if wifi != 'ok':
        return False, "It couldn't join the WiFi.", 'wifi'
    if 200 <= http < 300:
        return True, 'It joined the WiFi and copcity.net accepted it.', None
    if http == 401:
        return False, "WiFi works, but copcity.net doesn't know that station code.", 'code'
    if http < 0:
        return False, "WiFi works, but it couldn't reach copcity.net.", None
    return False, f'WiFi works, but copcity.net answered with error {http}.', None


def one_board(nets, used):
    print('\nPlug in one board.')
    flash(wait_for_port())
    time.sleep(2)
    board, info = connect_or_help()
    try:
        if info.get('radio') != 'ok':
            raise SetupError("The board's radio didn't start. Unplug it, plug it in, and try it again.")
        code = None
        if info.get('networks') != '0' and info.get('code') == 'yes':
            if input('This board is already set up. Keep its settings? [Y/n] ').strip().lower() in ('n', 'no'):
                info = {}
        else:
            info = {}
        if not info:
            nets = ask_networks(nets)
            code = ask_code(used)
            configure(board, nets, code)
        while True:
            print('Testing (up to a minute)...')
            worked, message, fix = explain(board.ask('TEST', 90))
            print(('WORKING: ' if worked else 'NOT YET: ') + message)
            if worked:
                if code:
                    used.add(code)
                return nets
            if code is None:  # kept settings; get fresh ones if they're the problem
                if not fix:
                    raise SetupError('Its settings are unchanged.')
                nets, code = ask_networks(None), ask_code(used)
            elif fix == 'wifi':
                nets = ask_networks(None)
            elif fix == 'code':
                code = ask_code(used)
            elif input('Press Enter to test again, or type s to skip this board: ').strip().lower() == 's':
                raise SetupError('Skipped. Its settings are saved.')
            configure(board, nets, code)
    finally:
        board.close()


def watch():
    """Prints what a board says, across restarts, without changing anything."""
    print('Watching the board. Press Ctrl-C to stop.')
    while True:
        try:
            with serial.Serial(wait_for_port(), 115200, timeout=1) as s:
                while True:
                    text = s.readline().decode('utf-8', 'replace').strip()
                    if text:
                        print(time.strftime('%H:%M:%S'), text, flush=True)
        except (OSError, serial.SerialException):
            print(time.strftime('%H:%M:%S'), '-- board disconnected or restarted --', flush=True)
            time.sleep(0.5)


def main():
    nets, used, done = None, set(), 0
    while True:
        try:
            nets = one_board(nets, used)
            done += 1
            print(f'\nDone: {done} working. Unplug this board.')
        except (SetupError, OSError, serial.SerialException) as e:
            print(f'\n{e}')
        if input('Press Enter for the next board, or type q to finish: ').strip().lower() == 'q':
            break
    print(f'{done} working. Plug them in anywhere their WiFi reaches.')


if __name__ == '__main__':
    try:
        watch() if sys.argv[1:] == ['watch'] else main()
    except (KeyboardInterrupt, EOFError):
        print('\nStopped.')
