import time
import display
import terminal
import commands
import cmdline
from protocol import *
from history import CmdHistory

disp = display.Display()
term = terminal.Terminal(disp)
cmd_history = CmdHistory()
completer = cmdline.TabCompleter()
editor = cmdline.LineEditor(term, cmd_history, completer)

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
            upper_prefix = term.current_line[:6] == "UPLOAD"
            cmd_history.reset_browse()
            completer.reset()
            term.current_line = ("UPLOAD " if upper_prefix else "upload ") + val
            term.cursor_pos = len(term.current_line)
            term.scroll_offset = 0
            term.render()
            continue

        if kind == "CHAR":
            editor.handle(kind, val)
            continue

        if kind == "KEY":
            if val == KEY_ESC:
                cmd_history.reset_browse()
                completer.reset()
                term.current_line = ""
                term.cursor_pos = 0
                term.render()
            elif val == KEY_TAB or val == KEY_SHIFT_TAB:
                editor.tab(val == KEY_SHIFT_TAB)
            elif val == KEY_ENTER:
                cmd_history.reset_browse()
                completer.reset()
                entered = term.current_line
                cmd_history.push(entered)
                term.push_line(entered)
                term.current_line = ""
                term.cursor_pos = 0
                term.scroll_offset = 0
                term.render(show_cursor=False)
                commands.execute_command(entered, disp, term)
                term.render()
            else:
                editor.handle(kind, val)
    except KeyboardInterrupt:
        cmd_history.reset_browse()
        completer.reset()
        term.current_line = ""
        term.cursor_pos = 0
        term.render()
