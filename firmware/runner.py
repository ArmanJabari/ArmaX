import gc
import time
from protocol import *
from cmdline import LineEditor


def run_script(fname, disp, term):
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
        editor = LineEditor(term, script_mode=True)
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
            elif kind == "KEY" and val == KEY_ESC:
                active_text = term.incoming_buf + term.current_line
                if active_text:
                    term.push_line(active_text)
                term.incoming_buf = ""
                term.current_line = ""
                term.cursor_pos = 0
                raise KeyboardInterrupt
            elif kind == "KEY" and val == KEY_ENTER:
                result = term.current_line
                full_line = term.incoming_buf + result
                term.push_line(full_line)
                term.incoming_buf = ""
                term.current_line = ""
                term.cursor_pos = 0
                term.render(show_cursor=False)
                return result
            else:
                editor.handle(kind, val)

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