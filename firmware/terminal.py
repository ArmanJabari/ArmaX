import time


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
        self.status = None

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
        spinner_pos = (self.OX, self.OY)

        if self.status is not None:
            rows.append((self.status, False, 3))
            show_cursor = False
        elif uploading:
            rows.append(("UPLOADING", False, 1))
            show_cursor = False
        elif downloading:
            rows.append(("DOWNLOADING", False, 2))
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
                disp.text("UPLOADING", self.OX + 16, y, 1, 0)
                spinner_pos = (self.OX, y)
            elif mode == 2:
                disp.text("DOWNLOADING", self.OX + 16, y, 1, 0)
                spinner_pos = (self.OX, y)
            elif mode == 3:
                disp.text(txt, self.OX + 16, y, 1, 0)
                disp.spinner(self.OX, y, time.ticks_ms() // 166)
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
