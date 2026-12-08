import machine
import sys
import select
import gc
import os
import time
import framebuf
import font8x8

boot = time.ticks_ms()

led = machine.Pin("LED", machine.Pin.OUT)
sensor_temp = machine.ADC(4)
conversion_factor = 3.3 / 65535

stdin = sys.stdin.buffer
stdout = sys.stdout.buffer

poller = select.poll()
poller.register(sys.stdin, select.POLLIN)

PROTECTED = ("main.py", "font8x8.py")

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

COMMANDS = (
    "led 0",
    "led 1",
    "cpu -t",
    "cpu -f",
    "ram -f",
    "ram -a",
    "ram -t",
    "disk -f",
    "disk -a",
    "disk -t",
    "uptime",
    "cd ",
    "ls",
    "mk -f ",
    "mk -d ",
    "rm -f ",
    "rm -d ",
    "write ",
    "mv ",
    "cp ",
    "view ",
    "run ",
    "upload",
    "download ",
    "clear",
    "sys -u",
    "help",
)

HELP = (
    "led 0           LED Off",
    "led 1           LED On",
    "cpu -t          Temperature",
    "cpu -f          Get Frequency",
    "cpu -f <MHz>    Set Freq (48-250)",
    "ram -f          Free RAM",
    "ram -a          Used RAM",
    "ram -t          Total RAM",
    "disk -f         Free Disk",
    "disk -a         Used Disk",
    "disk -t         Total Disk",
    "uptime          Time Since Boot",
    "cd <path>       Change Dir",
    "ls              List All",
    "ls -d           List Dirs",
    "ls -f           List Files",
    "ls -f <ext>     List By Ext",
    "mk -f <n..>     Make File",
    "mk -d <n..>     Make Dir",
    "rm -f <n..>     Remove File",
    "rm -d <n..>     Remove Dir",
    "write <n> <txt> Write Text To File",
    "mv <s> <d>      Move/Rename",
    "cp <s> <d>      Copy File",
    "view <name>     View File",
    "run <name>      Run Script",
    "upload          Drop File On Window",
    "download <name> Download File To PC",
    "clear           Clear Screen",
    "sys -u          Update Firmware",
    "help            This List",
)


class Display:
    W = 320
    H = 240
    ROW_BYTES = 40
    BUF_SIZE = 9600

    def __init__(self):
        self.buf = bytearray(self.BUF_SIZE)
        self.prev = bytearray(self.BUF_SIZE)
        self.mv = memoryview(self.buf)
        self.prev_mv = memoryview(self.prev)
        self.fb = framebuf.FrameBuffer(self.buf, self.W, self.H, framebuf.MONO_HLSB)
        self._row_pkt = bytearray(41)
        self._row_mv = memoryview(self._row_pkt)
        self._hdr_dirty = bytearray(4)
        self._hdr_dirty[0] = 0xAA
        self._hdr_dirty[1] = 0x55
        self._hdr_dirty[2] = 0x01
        self._hdr_full = b"\xAA\x55\x02"

    def clear(self, col=0):
        self.fb.fill(1 if col else 0)

    def pixel(self, x, y, col=1):
        self.fb.pixel(x, y, col)

    def hline(self, x, y, w, col=1):
        self.fb.hline(x, y, w, col)

    def vline(self, x, y, h, col=1):
        self.fb.vline(x, y, h, col)

    def line(self, x1, y1, x2, y2, col=1):
        self.fb.line(x1, y1, x2, y2, col)

    def rect(self, x, y, w, h, col=1, fill=False):
        if fill:
            self.fb.fill_rect(x, y, w, h, col)
        else:
            self.fb.rect(x, y, w, h, col)

    def ellipse(self, x, y, xr, yr, col=1, fill=False):
        self.fb.ellipse(x, y, xr, yr, col, fill)

    def scroll(self, dx, dy):
        self.fb.scroll(dx, dy)

    def text(self, s, x, y, col=1, bg=-1):
        font8x8.draw_text(self.fb, x, y, s, col, bg)

    def spinner(self, x, y, frame_idx, col=1, bg=0):
        font8x8.draw_spinner(self.fb, x, y, frame_idx, col, bg)

    def flush(self, force=False):
        if force:
            stdout.write(self._hdr_full)
            stdout.write(self.buf)
            self.prev[:] = self.buf
            return

        dirty = []
        mv = self.mv
        pmv = self.prev_mv
        for y in range(240):
            off = y * 40
            if mv[off:off + 40] != pmv[off:off + 40]:
                dirty.append(y)

        count = len(dirty)
        if count == 0:
            return

        if count >= 180:
            stdout.write(self._hdr_full)
            stdout.write(self.buf)
            self.prev[:] = self.buf
            return

        self._hdr_dirty[3] = count
        stdout.write(self._hdr_dirty)
        rp = self._row_pkt
        rmv = self._row_mv
        for y in dirty:
            off = y * 40
            rp[0] = y
            rmv[1:41] = mv[off:off + 40]
            pmv[off:off + 40] = mv[off:off + 40]
            stdout.write(rp)


class CmdHistory:
    CAPACITY = 32

    def __init__(self):
        self.items = [""] * self.CAPACITY
        self.edited = [""] * self.CAPACITY
        self.has_edit = [False] * self.CAPACITY
        self.head = 0
        self.count = 0
        self.pos = 0
        self.browsing = False
        self.draft = ""

    def _at(self, i):
        return self.items[(self.head + i) % self.CAPACITY]

    def _view(self, i):
        return self.edited[i] if self.has_edit[i] else self._at(i)

    def _save_current(self, current):
        if self.pos == self.count:
            self.draft = current
        elif current != self._at(self.pos):
            self.edited[self.pos] = current
            self.has_edit[self.pos] = True
        else:
            self.has_edit[self.pos] = False
            self.edited[self.pos] = ""

    def push(self, line):
        self.reset_browse()
        if not line:
            return
        if self.count > 0 and self._at(self.count - 1) == line:
            return
        if self.count < self.CAPACITY:
            self.items[(self.head + self.count) % self.CAPACITY] = line
            self.count += 1
        else:
            self.items[self.head] = line
            self.head = (self.head + 1) % self.CAPACITY

    def prev(self, current):
        if self.count == 0:
            return None
        if not self.browsing:
            self.browsing = True
            self.pos = self.count
        self._save_current(current)
        if self.pos == 0:
            return None
        self.pos -= 1
        return self._view(self.pos)

    def next(self, current):
        if not self.browsing or self.pos >= self.count:
            return None
        self._save_current(current)
        self.pos += 1
        if self.pos == self.count:
            return self.draft
        return self._view(self.pos)

    def reset_browse(self):
        self.browsing = False
        self.pos = 0
        self.draft = ""
        for i in range(self.CAPACITY):
            self.has_edit[i] = False
            self.edited[i] = ""


class Terminal:
    COLS = 36
    MAXROWS = 19
    MAXHISTORY = 64
    OX = 8
    OY = 8
    ROW_H = 12

    def __init__(self, disp):
        self.disp = disp
        self.history = []
        self.current_line = ""
        self.cursor_pos = 0
        self.incoming_buf = ""
        self.scroll_offset = 0
        self.last_blink = -1

    def push_line(self, text):
        self.history.append(text)
        if len(self.history) > self.MAXHISTORY:
            del self.history[0:len(self.history) - self.MAXHISTORY]
        self.scroll_offset = 0

    def clear_history(self):
        self.history.clear()
        self.scroll_offset = 0

    def scroll_up(self, steps=1):
        self.scroll_offset += steps

    def scroll_down(self, steps=1):
        if self.scroll_offset > steps:
            self.scroll_offset -= steps
        else:
            self.scroll_offset = 0

    def render(self, show_cursor=True, script_mode=False, uploading=False, downloading=False, force=False):
        rows = []
        cols = self.COLS
        for entry in self.history:
            if not entry:
                rows.append(("", True, 0))
                continue
            for pos in range(0, len(entry), cols):
                rows.append((entry[pos:pos + cols], pos == 0, 0))

        input_start = len(rows)
        visual_cursor = self.cursor_pos
        spinner_pos = (self.OX + 80, self.OY)

        if uploading:
            rows.append(("UPLOADING ", False, 1))
            show_cursor = False
        elif downloading:
            rows.append(("DOWNLOADING ", False, 2))
            show_cursor = False
        elif not show_cursor:
            if self.incoming_buf:
                for pos in range(0, len(self.incoming_buf), cols):
                    rows.append((self.incoming_buf[pos:pos + cols], pos == 0, 0))
        else:
            active_line = (self.incoming_buf + self.current_line) if script_mode else self.current_line
            visual_cursor = (len(self.incoming_buf) + self.cursor_pos) if script_mode else self.cursor_pos
            if not active_line:
                rows.append(("", True, 0))
            else:
                for pos in range(0, len(active_line), cols):
                    rows.append((active_line[pos:pos + cols], pos == 0, 0))
                if len(active_line) % cols == 0:
                    rows.append(("", False, 0))

        hist_count = input_start
        active_count = len(rows) - input_start
        visible_hist = (self.MAXROWS - active_count) if self.MAXROWS > active_count else 0
        max_scroll = (hist_count - visible_hist) if hist_count > visible_hist else 0
        if self.scroll_offset > max_scroll:
            self.scroll_offset = max_scroll

        hist_end = hist_count - self.scroll_offset
        hist_begin = (hist_end - visible_hist) if hist_end > visible_hist else 0
        active_begin = (len(rows) - self.MAXROWS) if active_count > self.MAXROWS else input_start

        visible = list(range(hist_begin, hist_end))
        visible.extend(range(active_begin, len(rows)))

        cursor_row = input_start + (visual_cursor // cols)
        cursor_col = visual_cursor % cols
        blink = (time.ticks_ms() // 500) & 1
        self.last_blink = blink

        disp = self.disp
        disp.clear(0)
        y = self.OY
        for idx in visible:
            txt, has_prompt, mode = rows[idx]
            if mode == 1:
                disp.text("UPLOADING ", self.OX, y, 1, 0)
                spinner_pos = (self.OX + 80, y)
            elif mode == 2:
                disp.text("DOWNLOADING ", self.OX, y, 1, 0)
                spinner_pos = (self.OX + 96, y)
            else:
                if has_prompt:
                    disp.text(">", self.OX, y, 1, 0)
                if txt:
                    disp.text(txt, self.OX + 16, y, 1, 0)
                if show_cursor and idx == cursor_row and blink == 0:
                    disp.text("_", self.OX + 16 + cursor_col * 8, y, 1, -1)
            y += self.ROW_H

        disp.flush(force)
        return spinner_pos

    def render_page(self, header, chunk, footer, force=False):
        disp = self.disp
        disp.clear(0)
        y = self.OY
        disp.text(">", self.OX, y, 1, 0)
        disp.text(header[:self.COLS], self.OX + 16, y, 1, 0)
        y += self.ROW_H
        for i in range(17):
            disp.text(">", self.OX, y, 1, 0)
            if i < len(chunk) and chunk[i]:
                disp.text(chunk[i][:self.COLS], self.OX + 16, y, 1, 0)
            y += self.ROW_H
        disp.text(">", self.OX, y, 1, 0)
        disp.text(footer[:self.COLS], self.OX + 16, y, 1, 0)
        disp.flush(force)


disp = Display()
term = Terminal(disp)
cmd_history = CmdHistory()


def is_all_upper(s):
    has_upper = False
    has_lower = False
    for c in s:
        if "A" <= c <= "Z":
            has_upper = True
        if "a" <= c <= "z":
            has_lower = True
    return has_upper and not has_lower


def get_command_matches(prefix):
    if not prefix:
        return []
    lp = prefix.lower()
    upper_mode = is_all_upper(prefix)
    matches = []
    for cmd in COMMANDS:
        if cmd.startswith(lp):
            matches.append(cmd.upper() if upper_mode else cmd)
    return matches


def longest_common_prefix(items):
    if not items:
        return ""
    lcp = items[0]
    for item in items[1:]:
        j = 0
        limit = min(len(lcp), len(item))
        while j < limit and lcp[j] == item[j]:
            j += 1
        lcp = lcp[:j]
    return lcp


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
                parts = raw.split(" ", 1)
                if len(parts) == 2:
                    try:
                        return ("DROP", (int(parts[0]), parts[1]))
                    except Exception:
                        pass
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


def get_short_path():
    cwd = os.getcwd()
    if cwd == "/":
        return "ROOT:/"
    parts = [p for p in cwd.split("/") if p]
    if len(parts) <= 2:
        return "ROOT:/" + "/".join(parts)
    return "ROOT:/.../" + parts[-2] + "/" + parts[-1]


def is_protected(name):
    return name.rstrip("/").split("/")[-1] in PROTECTED


def file_exists(name):
    try:
        os.stat(name)
        return True
    except OSError:
        return False


def get_next_filename(name):
    if "." in name and not name.startswith("."):
        base, ext = name.rsplit(".", 1)
        ext = "." + ext
    else:
        base = name
        ext = ""
    n = 2
    while True:
        candidate = f"{base}({n}){ext}"
        if not file_exists(candidate):
            return candidate
        n += 1


def format_entry(entry):
    full_name = entry[0]
    if entry[1] == 0x4000:
        tag = "[DIR]"
        name = full_name
    else:
        if "." in full_name and not full_name.startswith("."):
            name, ext = full_name.rsplit(".", 1)
            tag = f"[{ext[:4].upper()}]"
        else:
            name = full_name
            tag = "[FILE]"

    if len(name) > 20:
        name = name[:17] + "..."

    tag_padded = tag + " " * (7 - len(tag))

    if entry[1] == 0x4000:
        return f"{tag_padded}{name}/"
    return f"{tag_padded}{name} ({entry[3]}B)"


def load_view_lines(fname, width=36):
    lines = []
    with open(fname, "r") as f:
        for raw_line in f:
            if "\x00" in raw_line:
                raise UnicodeError
            text = raw_line.rstrip("\r\n").replace("\t", "  ")
            if not text:
                lines.append(" ")
            else:
                for i in range(0, len(text), width):
                    lines.append(text[i:i + width])
    return lines


def paginate_lines(header, lines):
    total_pages = (len(lines) + 16) // 17
    page = 0
    drain_stdin()

    def draw_cur(force=False):
        start = page * 17
        chunk = lines[start:start + 17]
        footer = f"[{page + 1:02d}|{total_pages:02d}] (B)ACK (N)EXT (Q)UIT"
        term.render_page(header, chunk, footer, force)

    draw_cur()
    try:
        while True:
            ev = read_event(50)
            if ev is None:
                continue
            kind, val = ev
            if kind == "SYNC":
                draw_cur(True)
            elif kind == "KEY" and val == KEY_ESC:
                term.clear_history()
                break
            elif kind == "CHAR":
                c = val.lower()
                if c == "q":
                    term.clear_history()
                    break
                elif c == "n":
                    if page + 1 < total_pages:
                        page += 1
                        draw_cur()
                elif c == "b":
                    if page > 0:
                        page -= 1
                        draw_cur()
    except KeyboardInterrupt:
        term.clear_history()


def confirm_prompt(msg):
    drain_stdin()
    term.push_line(msg)
    term.render(show_cursor=False)
    result = False
    try:
        while True:
            ev = read_event(50)
            if ev is None:
                continue
            kind, val = ev
            if kind == "SYNC":
                term.render(show_cursor=False, force=True)
            elif kind == "KEY" and val == KEY_ESC:
                break
            elif kind == "CHAR":
                c = val.lower()
                if c == "y":
                    result = True
                    break
                elif c == "n":
                    break
    except KeyboardInterrupt:
        result = False
    return result


def is_unsafe_target(name):
    n = name.rstrip("/") or "/"
    if n == "/" or n.split("/")[-1] in (".", ".."):
        return True
    cwd = os.getcwd()
    target = n if n.startswith("/") else cwd.rstrip("/") + "/" + n
    return cwd == target or cwd.startswith(target + "/")


def tree_has_protected(path):
    for entry in list(os.ilistdir(path)):
        if is_protected(entry[0]):
            return True
        if entry[1] == 0x4000 and tree_has_protected(path.rstrip("/") + "/" + entry[0]):
            return True
    return False


def remove_tree(path):
    base = path.rstrip("/")
    for entry in list(os.ilistdir(path)):
        full = base + "/" + entry[0]
        if entry[1] == 0x4000:
            remove_tree(full)
        else:
            os.remove(full)
    os.rmdir(path)


def remove_dir(name):
    try:
        os.rmdir(name)
        return
    except OSError:
        pass
    try:
        if not (os.stat(name)[0] & 0x4000) or not os.listdir(name):
            term.push_line(f"RM_FAILED: {name}")
            return
    except OSError:
        term.push_line(f"RM_FAILED: {name}")
        return
    if is_unsafe_target(name) or tree_has_protected(name):
        term.push_line(f"RM_FAILED: {name}")
        return
    if not confirm_prompt(f"{name} NOT EMPTY. DELETE ALL? Y/N"):
        term.push_line("RM_CANCELED")
        return
    try:
        remove_tree(name)
    except Exception:
        term.push_line(f"RM_FAILED: {name}")


def receive_file(fname, total):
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


def send_file(fname):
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


def run_script(fname):
    if not fname.lower().endswith(".py"):
        term.push_line("NOT_PY_FILE")
        return
    try:
        with open(fname, "r") as f:
            code = f.read()
    except Exception:
        term.push_line("RUN_FAILED")
        return

    drain_stdin()
    gc.collect()
    term.incoming_buf = ""
    term.current_line = ""
    term.cursor_pos = 0

    def _run_print(*args, sep=" ", end="\n"):
        text = sep.join(str(a) for a in args) + end
        term.incoming_buf += text
        while "\n" in term.incoming_buf:
            idx = term.incoming_buf.find("\n")
            line_part = term.incoming_buf[:idx]
            if line_part.endswith("\r"):
                line_part = line_part[:-1]
            term.incoming_buf = term.incoming_buf[idx + 1:]
            term.push_line(line_part)
        term.render(show_cursor=False)

    def _run_clear():
        term.incoming_buf = ""
        term.clear_history()
        term.render(show_cursor=False)

    def _run_getch():
        drain_stdin()
        term.render(show_cursor=False)
        while True:
            ev = read_event(50)
            if ev is None:
                continue
            kind, val = ev
            if kind == "SYNC":
                term.render(show_cursor=False, force=True)
            elif kind == "KEY":
                if val == KEY_ESC:
                    raise KeyboardInterrupt
                if val == KEY_ENTER:
                    return "\n"
            elif kind == "CHAR":
                return val

    def _run_read_key(timeout_ms=0):
        ev = read_event(timeout_ms)
        if ev is None:
            return None
        kind, val = ev
        if kind == "SYNC":
            disp.flush(True)
            return None
        if kind == "IDENTIFY":
            return None
        return ev

    def _run_input(prompt=""):
        if prompt:
            _run_print(prompt, end="")
        term.current_line = ""
        term.cursor_pos = 0
        term.render(show_cursor=True, script_mode=True)
        while True:
            ev = read_event(40)
            if ev is None:
                blink = (time.ticks_ms() // 500) & 1
                if blink != term.last_blink:
                    term.render(show_cursor=True, script_mode=True)
                continue
            kind, val = ev
            if kind == "SYNC":
                term.render(show_cursor=True, script_mode=True, force=True)
            elif kind == "CHAR":
                s = term.current_line
                p = term.cursor_pos
                term.current_line = s[:p] + val + s[p:]
                term.cursor_pos += 1
                term.render(show_cursor=True, script_mode=True)
            elif kind == "KEY":
                if val == KEY_ESC:
                    active_text = term.incoming_buf + term.current_line
                    if active_text:
                        term.push_line(active_text)
                    term.incoming_buf = ""
                    term.current_line = ""
                    term.cursor_pos = 0
                    raise KeyboardInterrupt
                elif val == KEY_ENTER:
                    result = term.current_line
                    full_line = term.incoming_buf + result
                    term.push_line(full_line)
                    term.incoming_buf = ""
                    term.current_line = ""
                    term.cursor_pos = 0
                    term.render(show_cursor=False)
                    return result
                elif val == KEY_BACKSPACE:
                    if term.cursor_pos > 0:
                        s = term.current_line
                        p = term.cursor_pos
                        term.current_line = s[:p - 1] + s[p:]
                        term.cursor_pos -= 1
                        term.render(show_cursor=True, script_mode=True)
                elif val == KEY_DELETE:
                    if term.cursor_pos < len(term.current_line):
                        s = term.current_line
                        p = term.cursor_pos
                        term.current_line = s[:p] + s[p + 1:]
                        term.render(show_cursor=True, script_mode=True)
                elif val == KEY_LEFT:
                    if term.cursor_pos > 0:
                        term.cursor_pos -= 1
                        term.render(show_cursor=True, script_mode=True)
                elif val == KEY_RIGHT:
                    if term.cursor_pos < len(term.current_line):
                        term.cursor_pos += 1
                        term.render(show_cursor=True, script_mode=True)
                elif val == KEY_HOME:
                    term.cursor_pos = 0
                    term.render(show_cursor=True, script_mode=True)
                elif val == KEY_END:
                    term.cursor_pos = len(term.current_line)
                    term.render(show_cursor=True, script_mode=True)
                elif val == KEY_PGUP or val == KEY_WHEEL_UP:
                    term.scroll_up(1)
                    term.render(show_cursor=True, script_mode=True)
                elif val == KEY_PGDN or val == KEY_WHEEL_DOWN:
                    term.scroll_down(1)
                    term.render(show_cursor=True, script_mode=True)

    env = {
        "__name__": "__main__",
        "print": _run_print,
        "input": _run_input,
        "clear": _run_clear,
        "getch": _run_getch,
        "read_key": _run_read_key,
        "display": disp,
        "KEY": KEY_CONSTS,
    }

    try:
        exec(code, env)
    except KeyboardInterrupt:
        if term.incoming_buf:
            term.push_line(term.incoming_buf)
            term.incoming_buf = ""
        term.push_line("STOPPED")
    except Exception as e:
        if term.incoming_buf:
            term.push_line(term.incoming_buf)
            term.incoming_buf = ""
        term.push_line(f"ERR: {e}")

    if term.incoming_buf:
        term.push_line(term.incoming_buf)
        term.incoming_buf = ""
    term.current_line = ""
    term.cursor_pos = 0
    gc.collect()


def execute_command(line, pending_drop):
    raw = line.strip().lower()
    line = line.strip()

    if not raw:
        return

    if pending_drop is not None:
        drop_size, drop_name = pending_drop
        if raw == "upload " + drop_name.lower() and line[7:] == drop_name:
            if is_protected(drop_name):
                term.push_line("PROTECTED FILE")
                return
            try:
                st = os.statvfs("/")
                free_bytes = st[0] * st[3]
                try:
                    existing_size = os.stat(drop_name)[6]
                    exists = True
                except Exception:
                    existing_size = 0
                    exists = False
                if drop_size > free_bytes + existing_size:
                    term.push_line("FILE IS HUGE")
                elif exists:
                    if confirm_prompt("FILE EXISTS. REPLACE? Y/N"):
                        receive_file(drop_name, drop_size)
                    else:
                        term.push_line("UPLOAD CANCELED")
                else:
                    receive_file(drop_name, drop_size)
            except Exception:
                term.push_line("UPLOAD FAILED")
            return

    if raw == "clear":
        term.clear_history()

    elif raw == "help":
        if len(HELP) <= 17:
            for ln in HELP:
                term.push_line(ln)
        else:
            paginate_lines("HELP LIST", HELP)

    elif raw == "led 1":
        led.value(1)
        term.push_line("LED_ON")
    elif raw == "led 0":
        led.value(0)
        term.push_line("LED_OFF")

    elif raw == "cpu -t":
        reading = sensor_temp.read_u16() * conversion_factor
        temperature = 27 - (reading - 0.706) / 0.001721
        term.push_line(f"{temperature:.1f} C")
    elif raw == "cpu -f":
        term.push_line(f"{machine.freq() // 1000000} MHZ")
    elif raw.startswith("cpu -f "):
        try:
            target_mhz = int(raw.split()[2])
            if 48 <= target_mhz <= 250:
                machine.freq(target_mhz * 1000000)
                term.push_line(f"FREQ_SET_{target_mhz}MHZ")
            else:
                term.push_line("INVALID_FREQ")
        except Exception:
            term.push_line("INVALID_FREQ")

    elif raw == "ram -f":
        free_m = gc.mem_free()
        tot_m = free_m + gc.mem_alloc()
        term.push_line(f"{free_m // 1024} KB ({(free_m * 100) // tot_m}%)")
    elif raw == "ram -a":
        alloc_m = gc.mem_alloc()
        tot_m = gc.mem_free() + alloc_m
        term.push_line(f"{alloc_m // 1024} KB ({(alloc_m * 100) // tot_m}%)")
    elif raw == "ram -t":
        term.push_line(f"{(gc.mem_free() + gc.mem_alloc()) // 1024} KB")

    elif raw == "disk -f":
        stat = os.statvfs("/")
        term.push_line(f"{(stat[0] * stat[3]) // 1024} KB ({(stat[3] * 100) // stat[2]}%)")
    elif raw == "disk -a":
        stat = os.statvfs("/")
        term.push_line(f"{(stat[0] * (stat[2] - stat[3])) // 1024} KB ({((stat[2] - stat[3]) * 100) // stat[2]}%)")
    elif raw == "disk -t":
        stat = os.statvfs("/")
        term.push_line(f"{(stat[0] * stat[2]) // 1024} KB")

    elif raw == "uptime":
        total = time.ticks_diff(time.ticks_ms(), boot) // 1000
        term.push_line(f"{total // 3600:02d}:{(total // 60) % 60:02d}:{total % 60:02d}")

    elif raw.startswith("cd "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_PATH")
        else:
            path = parts[1].strip()
            try:
                os.chdir(path)
                term.push_line("DIR_CHANGED")
            except Exception:
                term.push_line("INVALID_PATH")

    elif raw == "ls" or raw.startswith("ls "):
        parts = raw.split()
        if len(parts) == 1:
            entries = [e for e in os.ilistdir() if not is_protected(e[0])]
        elif len(parts) == 2 and parts[1] == "-d":
            entries = [e for e in os.ilistdir() if not is_protected(e[0]) and e[1] == 0x4000]
        elif len(parts) == 2 and parts[1] == "-f":
            entries = [e for e in os.ilistdir() if not is_protected(e[0]) and e[1] != 0x4000]
        elif len(parts) == 3 and parts[1] == "-f":
            ext = parts[2].lstrip(".")
            if not ext:
                entries = [
                    e for e in os.ilistdir()
                    if not is_protected(e[0])
                    and e[1] != 0x4000
                    and ("." not in e[0] or e[0].startswith("."))
                ]
            else:
                suffix = "." + ext
                entries = [
                    e for e in os.ilistdir()
                    if not is_protected(e[0])
                    and e[1] != 0x4000
                    and e[0].lower().endswith(suffix)
                ]
        else:
            term.push_line("UNKNOWN_COMMAND")
            return

        entries.sort(key=lambda e: (0 if e[1] == 0x4000 else 1, e[0].lower()))
        if not entries:
            term.push_line(get_short_path())
            term.push_line("EMPTY")
        elif len(entries) <= 17:
            term.push_line(get_short_path())
            for entry in entries:
                term.push_line(format_entry(entry))
        else:
            formatted = [format_entry(e) for e in entries]
            paginate_lines(get_short_path(), formatted)

    elif raw.startswith("mk -f ") or raw.startswith("mk -d "):
        parts = line.split()
        if len(parts) < 3:
            term.push_line("MISSING_NAME")
        else:
            mode = parts[1].lower()
            for name in parts[2:]:
                if len(name) > 20 or is_protected(name):
                    term.push_line(f"MK_FAILED: {name}")
                else:
                    try:
                        if mode == "-f":
                            target = name
                            if file_exists(name):
                                if not confirm_prompt(f"{name} EXISTS. REPLACE? Y/N"):
                                    target = get_next_filename(name)
                            open(target, "w").close()
                        else:
                            os.mkdir(name)
                    except Exception:
                        term.push_line(f"MK_FAILED: {name}")

    elif raw.startswith("rm -f ") or raw.startswith("rm -d "):
        parts = line.split()
        if len(parts) < 3:
            term.push_line("MISSING_NAME")
        else:
            mode = parts[1].lower()
            for name in parts[2:]:
                if is_protected(name):
                    term.push_line(f"RM_FAILED: {name}")
                    continue
                try:
                    if mode == "-f":
                        os.remove(name)
                    else:
                        remove_dir(name)
                except Exception:
                    term.push_line(f"RM_FAILED: {name}")

    elif raw.startswith("write "):
        parts = line.split(None, 2)
        if len(parts) < 3 or not parts[1].strip():
            term.push_line("INVALID_ARGS")
        else:
            name = parts[1].strip()
            text = parts[2].replace("\\n", "\n").replace("\\t", "\t")
            if is_protected(name):
                term.push_line("WRITE_FAILED")
            else:
                try:
                    with open(name, "w") as f:
                        f.write(text)
                    term.push_line("FILE_WRITTEN")
                except Exception:
                    term.push_line("WRITE_FAILED")


    elif raw.startswith("mv ") or raw.startswith("cp "):
        parts = line.split()
        if len(parts) < 3:
            term.push_line("MISSING_NAME")
        else:
            is_move = parts[0].lower() == "mv"
            src_name = parts[1]
            dst_name = parts[2]
            fail_tag = "MV_FAILED" if is_move else "CP_FAILED"
            ok_tag = "FILE_MOVED" if is_move else "FILE_COPIED"
            if is_protected(src_name) or is_protected(dst_name):
                term.push_line(fail_tag)
            else:
                try:
                    st = os.stat(src_name)
                    if st[0] & 0x4000:
                        term.push_line("NOT_A_FILE")
                    elif not is_move and file_exists(dst_name):
                        term.push_line("FILE_EXISTS")
                    else:
                        if not is_move:
                            stat = os.statvfs("/")
                            if st[6] > stat[0] * stat[3]:
                                term.push_line("FILE IS HUGE")
                            else:
                                with open(src_name, "rb") as fsrc:
                                    with open(dst_name, "wb") as fdst:
                                        while True:
                                            chunk = fsrc.read(256)
                                            if not chunk:
                                                break
                                            fdst.write(chunk)
                                term.push_line(ok_tag)
                        else:
                            os.rename(src_name, dst_name)
                            term.push_line(ok_tag)
                except Exception:
                    term.push_line(fail_tag)

    elif raw == "view" or raw.startswith("view "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_NAME")
        else:
            req_name = parts[1].strip()
            fname = None
            for entry in os.ilistdir():
                if not (entry[1] & 0x4000) and entry[0] == req_name:
                    fname = entry[0]
                    break
            if fname is None:
                term.push_line("FILE_NOT_FOUND")
            elif is_protected(fname):
                term.push_line("PROTECTED FILE")
            else:
                try:
                    gc.collect()
                    lines = load_view_lines(fname, 36)
                    if not lines:
                        term.push_line("EMPTY")
                    elif len(lines) <= 17:
                        for ln in lines:
                            term.push_line(ln)
                    else:
                        header = fname if len(fname) <= 36 else (fname[:33] + "...")
                        paginate_lines(header, lines)
                    lines = None
                    gc.collect()
                except UnicodeError:
                    term.push_line("BINARY_FILE")
                except MemoryError:
                    gc.collect()
                    term.push_line("FILE_TOO_LARGE")
                except Exception:
                    term.push_line("VIEW_FAILED")

    elif raw == "download" or raw.startswith("download "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_NAME")
        else:
            req_name = parts[1].strip()
            fname = None
            for entry in os.ilistdir():
                if not (entry[1] & 0x4000) and entry[0] == req_name:
                    fname = entry[0]
                    break
            if fname is None:
                term.push_line("FILE_NOT_FOUND")
            elif is_protected(fname):
                term.push_line("PROTECTED FILE")
            else:
                send_file(fname)

    elif raw == "run" or raw.startswith("run "):
        parts = line.split(None, 1)
        if len(parts) < 2 or not parts[1].strip():
            term.push_line("MISSING_NAME")
        else:
            req_name = parts[1].strip()
            fname = None
            for entry in os.ilistdir():
                if not (entry[1] & 0x4000) and entry[0] == req_name:
                    fname = entry[0]
                    break
            if fname is None:
                term.push_line("FILE_NOT_FOUND")
            else:
                run_script(fname)

    elif raw == "sys -u":
        try:
            os.remove("/main.py")
            try:
                os.remove("/font8x8.py")
            except Exception:
                pass
        except Exception:
            term.push_line("UPDATE_FAILED")
        else:
            term.push_line("UPDATING")
            term.render(show_cursor=False)
            time.sleep_ms(50)
            machine.reset()

    else:
        term.push_line("UNKNOWN_COMMAND")


tab_active = False
tab_base = ""
tab_index = -1
pending_drop = None


def reset_tab():
    global tab_active, tab_base, tab_index
    tab_active = False
    tab_base = ""
    tab_index = -1


term.render(force=True)

while True:
    try:
        ev = read_event(40)
        if ev is None:
            blink = (time.ticks_ms() // 500) & 1
            if blink != term.last_blink:
                term.render()
            continue

        kind, val = ev
        if kind == "IDENTIFY":
            continue

        if kind == "SYNC":
            term.render(force=True)
            continue

        if kind == "DROP":
            dsize, dname = val
            cl = term.current_line
            if pending_drop is not None or cl.lower() in ("upload", "upload "):
                upper_prefix = len(cl) > 0 and cl[0] == "U"
                pending_drop = (dsize, dname)
                cmd_history.reset_browse()
                reset_tab()
                term.current_line = ("UPLOAD " if upper_prefix else "upload ") + dname
                term.cursor_pos = len(term.current_line)
                term.scroll_offset = 0
                term.render()
            continue

        if kind == "CHAR":
            s = term.current_line
            p = term.cursor_pos
            term.current_line = s[:p] + val + s[p:]
            term.cursor_pos += 1
            reset_tab()
            term.render()
            continue

        if kind == "KEY":
            if val == KEY_PGUP or val == KEY_WHEEL_UP:
                term.scroll_up(1)
                term.render()
            elif val == KEY_PGDN or val == KEY_WHEEL_DOWN:
                term.scroll_down(1)
                term.render()
            elif val == KEY_LEFT:
                if term.cursor_pos > 0:
                    term.cursor_pos -= 1
                reset_tab()
                term.render()
            elif val == KEY_RIGHT:
                if term.cursor_pos < len(term.current_line):
                    term.cursor_pos += 1
                reset_tab()
                term.render()
            elif val == KEY_HOME:
                term.cursor_pos = 0
                reset_tab()
                term.render()
            elif val == KEY_END:
                term.cursor_pos = len(term.current_line)
                reset_tab()
                term.render()
            elif val == KEY_UP:
                recalled = cmd_history.prev(term.current_line)
                if recalled is not None:
                    term.current_line = recalled
                    term.cursor_pos = len(recalled)
                    reset_tab()
                    term.render()
            elif val == KEY_DOWN:
                recalled = cmd_history.next(term.current_line)
                if recalled is not None:
                    term.current_line = recalled
                    term.cursor_pos = len(recalled)
                    reset_tab()
                    term.render()
            elif val == KEY_BACKSPACE:
                if term.cursor_pos > 0:
                    s = term.current_line
                    p = term.cursor_pos
                    term.current_line = s[:p - 1] + s[p:]
                    term.cursor_pos -= 1
                    reset_tab()
                    term.render()
            elif val == KEY_DELETE:
                if term.cursor_pos < len(term.current_line):
                    s = term.current_line
                    p = term.cursor_pos
                    term.current_line = s[:p] + s[p + 1:]
                    reset_tab()
                    term.render()
            elif val == KEY_ESC:
                pending_drop = None
                cmd_history.reset_browse()
                reset_tab()
                term.current_line = ""
                term.cursor_pos = 0
                term.render()
            elif val == KEY_TAB or val == KEY_SHIFT_TAB:
                if pending_drop is None:
                    shift = (val == KEY_SHIFT_TAB)
                    if not tab_active:
                        if term.current_line and term.cursor_pos == len(term.current_line):
                            matches = get_command_matches(term.current_line)
                            if len(matches) == 1:
                                term.current_line = matches[0]
                                term.cursor_pos = len(term.current_line)
                            elif len(matches) > 1:
                                lcp = longest_common_prefix(matches)
                                if len(lcp) > len(term.current_line):
                                    term.current_line = lcp
                                    term.cursor_pos = len(lcp)
                                    tab_base = lcp
                                    tab_index = -1
                                    tab_active = True
                                else:
                                    tab_base = term.current_line
                                    tab_index = (len(matches) - 1) if shift else 0
                                    term.current_line = matches[tab_index]
                                    term.cursor_pos = len(term.current_line)
                                    tab_active = True
                    else:
                        matches = get_command_matches(tab_base)
                        if matches:
                            if shift:
                                tab_index = (len(matches) - 1) if tab_index <= 0 else (tab_index - 1)
                            else:
                                tab_index = 0 if tab_index < 0 else ((tab_index + 1) % len(matches))
                            term.current_line = matches[tab_index]
                            term.cursor_pos = len(term.current_line)
                        else:
                            reset_tab()
                    term.render()
            elif val == KEY_ENTER:
                cmd_history.reset_browse()
                reset_tab()
                entered = term.current_line
                active_drop = pending_drop
                pending_drop = None
                is_drop_cmd = (
                    active_drop is not None
                    and entered.lower() == "upload " + active_drop[1].lower()
                    and entered[7:] == active_drop[1]
                )
                if not is_drop_cmd:
                    cmd_history.push(entered)
                term.push_line(entered)
                term.current_line = ""
                term.cursor_pos = 0
                term.scroll_offset = 0
                term.render(show_cursor=False)
                execute_command(entered, active_drop if is_drop_cmd else None)
                term.render()
    except KeyboardInterrupt:
        pending_drop = None
        cmd_history.reset_browse()
        reset_tab()
        term.current_line = ""
        term.cursor_pos = 0
        term.render()
