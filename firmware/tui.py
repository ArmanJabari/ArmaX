from protocol import *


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


def paginate_lines(term, header, lines):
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


def confirm_prompt(term, msg):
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
