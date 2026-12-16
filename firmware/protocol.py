import sys
import select
import time

stdin = sys.stdin.buffer
stdout = sys.stdout.buffer

poller = select.poll()
poller.register(sys.stdin, select.POLLIN)

KEY_ENTER = 0x21
KEY_BACKSPACE = 0x22
KEY_TAB = 0x23
KEY_SHIFT_TAB = 0x24
KEY_LEFT = 0x25
KEY_RIGHT = 0x26
KEY_UP = 0x27
KEY_DOWN = 0x28
KEY_HOME = 0x29
KEY_END = 0x2A
KEY_ESC = 0x2B
KEY_PGUP = 0x2C
KEY_PGDN = 0x2D
KEY_DELETE = 0x2E
KEY_WHEEL_UP = 0x2F
KEY_WHEEL_DOWN = 0x30

KEY_CONSTS = {
    "ENTER": KEY_ENTER,
    "BACKSPACE": KEY_BACKSPACE,
    "TAB": KEY_TAB,
    "SHIFT_TAB": KEY_SHIFT_TAB,
    "LEFT": KEY_LEFT,
    "RIGHT": KEY_RIGHT,
    "UP": KEY_UP,
    "DOWN": KEY_DOWN,
    "HOME": KEY_HOME,
    "END": KEY_END,
    "ESC": KEY_ESC,
    "PGUP": KEY_PGUP,
    "PGDN": KEY_PGDN,
    "DELETE": KEY_DELETE,
    "WHEEL_UP": KEY_WHEEL_UP,
    "WHEEL_DOWN": KEY_WHEEL_DOWN,
}


def drain_stdin():
    while poller.poll(0):
        stdin.read(1)


def read_byte_timeout(timeout_ms):
    start = time.ticks_ms()
    while time.ticks_diff(time.ticks_ms(), start) < timeout_ms:
        if poller.poll(10):
            b = stdin.read(1)
            if b:
                return b[0]
    return -1


def read_line_raw(timeout_ms):
    start = time.ticks_ms()
    buf = bytearray()
    while time.ticks_diff(time.ticks_ms(), start) < timeout_ms:
        if poller.poll(15):
            b = stdin.read(1)
            if not b:
                return None
            c = b[0]
            if c == 0x0A:
                if buf and buf[-1] == 0x0D:
                    buf = buf[:-1]
                return buf.decode("ascii", "ignore")
            buf.append(c)
    return None


def read_event(timeout_ms=40):
    if not poller.poll(timeout_ms):
        return None
    b = stdin.read(1)
    if not b:
        return None
    v = b[0]
    if v == 0xF1:
        ptype = read_byte_timeout(100)
        if ptype == 0x11:
            ch = read_byte_timeout(100)
            if ch >= 0:
                return ("CHAR", chr(ch))
        elif ptype == 0x12:
            k = read_byte_timeout(100)
            if k >= 0:
                return ("KEY", k)
        elif ptype == 0x13:
            raw = read_line_raw(500)
            if raw:
                return ("DROP", raw)
        elif ptype == 0x16:
            raw = read_line_raw(500)
            if raw:
                parts = raw.split(" ", 1)
                if len(parts) == 2 and parts[1]:
                    try:
                        return ("FILEINFO", (int(parts[0]), parts[1]))
                    except Exception:
                        pass
        elif ptype == 0x17:
            code = read_byte_timeout(100)
            if code >= 0:
                return ("PATHERR", code)
        elif ptype == 0x14:
            return ("SYNC", None)
        elif ptype == 0x15:
            return ("ABORT", None)
    elif v == ord("I"):
        rest = read_line_raw(60)
        if rest == "DENTIFY":
            stdout.write(b"PICO_OK\n")
            return ("IDENTIFY", None)
    return None