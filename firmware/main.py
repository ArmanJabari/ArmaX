import time
import display
import terminal
from protocol import *
from history import CmdHistory
import cmdline
import commands

disp = display.Display()
term = terminal.Terminal(disp)
cmd_history = CmdHistory()
completer = cmdline.TabCompleter()
editor = cmdline.LineEditor(term, cmd_history, completer)

pending_drop = None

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
                completer.reset()
                term.current_line = ("UPLOAD " if upper_prefix else "upload ") + dname
                term.cursor_pos = len(term.current_line)
                term.scroll_offset = 0
                term.render()
            continue

        if kind == "CHAR":
            editor.handle(kind, val)
            continue

        if kind == "KEY":
            if val == KEY_ESC:
                pending_drop = None
                cmd_history.reset_browse()
                completer.reset()
                term.current_line = ""
                term.cursor_pos = 0
                term.render()
            elif val == KEY_TAB or val == KEY_SHIFT_TAB:
                if pending_drop is None:
                    editor.tab(val == KEY_SHIFT_TAB)
            elif val == KEY_ENTER:
                cmd_history.reset_browse()
                completer.reset()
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
                commands.execute_command(entered, active_drop if is_drop_cmd else None, disp, term)
                term.render()
            else:
                editor.handle(kind, val)
    except KeyboardInterrupt:
        pending_drop = None
        cmd_history.reset_browse()
        completer.reset()
        term.current_line = ""
        term.cursor_pos = 0
        term.render()
