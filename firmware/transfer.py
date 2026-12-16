import os
import time
from protocol import *

PATH_ERRORS = {
    1: "FILE_NOT_FOUND",
    2: "SELECT_A_FILE",
    3: "UPLOAD FAILED",
    4: "BAD_NAME",
}


def query_path(term, path):
    drain_stdin()
    stdout.write(b"\xAA\x55\x05" + path.encode("ascii", "ignore") + b"\n")
    start = time.ticks_ms()
    while time.ticks_diff(time.ticks_ms(), start) < 3000:
        ev = read_event(50)
        if ev is None:
            continue
        kind, val = ev
        if kind == "FILEINFO":
            return val
        if kind == "PATHERR":
            term.push_line(PATH_ERRORS.get(val, "UPLOAD FAILED"))
            return None
        if kind == "SYNC":
            term.render(force=True)
    term.push_line("NO_RESPONSE")
    return None


def receive_file(term, fname, total):
    drain_stdin()
    sx, sy = term.render(uploading=True)
    stdout.write(bytes((0xAA, 0x55, 0x03, sx & 0xFF, (sx >> 8) & 0xFF, sy & 0xFF)))
    go = read_line_raw(3000)
    if go != "PUT_GO":
        term.push_line("UPLOAD FAILED")
        return
    f = None
    try:
        f = open(fname, "wb")
        stdout.write(b"__put_ready__\n")
        written = 0
        ok = True
        while written < total:
            hex_str = read_line_raw(3000)
            if hex_str is None:
                ok = False
                break
            hex_str = hex_str.strip()
            if not hex_str:
                continue
            raw_bytes = bytes.fromhex(hex_str)
            f.write(raw_bytes)
            written += len(raw_bytes)
            stdout.write(b"__ack__\n")
        f.close()
        f = None
        if ok and written == total:
            stdout.write(b"__put_ok__\n")
            term.push_line("UPLOAD WAS SUCCESSFUL")
        else:
            try:
                os.remove(fname)
            except Exception:
                pass
            stdout.write(b"__put_err__\n")
            term.push_line("UPLOAD FAILED")
    except Exception:
        if f is not None:
            try:
                f.close()
            except Exception:
                pass
        try:
            os.remove(fname)
        except Exception:
            pass
        stdout.write(b"__put_err__\n")
        term.push_line("UPLOAD FAILED")


def send_file(term, fname):
    try:
        st = os.stat(fname)
        if st[0] & 0x4000:
            term.push_line("NOT_A_FILE")
            return
        total = st[6]
    except Exception:
        term.push_line("FILE_NOT_FOUND")
        return

    drain_stdin()
    sx, sy = term.render(downloading=True)
    header = bytes((0xAA, 0x55, 0x04, sx & 0xFF, (sx >> 8) & 0xFF, sy & 0xFF))
    meta = f"{total} {fname}\n".encode("ascii", "ignore")
    stdout.write(header + meta)

    go = read_line_raw(3000)
    if go != "GET_GO":
        term.push_line("DOWNLOAD FAILED")
        return

    f = None
    try:
        f = open(fname, "rb")
        ok = True
        while True:
            chunk = f.read(64)
            if not chunk:
                break
            hex_line = "".join(f"{b:02x}" for b in chunk) + "\n"
            stdout.write(hex_line.encode("ascii"))
            ack = read_line_raw(3000)
            if ack != "__ack__":
                ok = False
                break
        f.close()
        f = None
        if ok:
            stdout.write(b"__get_ok__\n")
            term.push_line("DOWNLOAD WAS SUCCESSFUL")
        else:
            stdout.write(b"__get_err__\n")
            term.push_line("DOWNLOAD FAILED")
    except Exception:
        if f is not None:
            try:
                f.close()
            except Exception:
                pass
        stdout.write(b"__get_err__\n")
        term.push_line("DOWNLOAD FAILED")
