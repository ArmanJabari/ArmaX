from protocol import *
from config import COMMANDS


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


class TabCompleter:
    def __init__(self):
        self.active = False
        self.base = ""
        self.index = -1

    def reset(self):
        self.active = False
        self.base = ""
        self.index = -1

    def complete(self, line, cursor_pos, shift=False):
        if not self.active:
            if line and cursor_pos == len(line):
                matches = get_command_matches(line)
                if len(matches) == 1:
                    return matches[0]
                if len(matches) > 1:
                    lcp = longest_common_prefix(matches)
                    if len(lcp) > len(line):
                        self.base = lcp
                        self.index = -1
                        self.active = True
                        return lcp
                    self.base = line
                    self.index = (len(matches) - 1) if shift else 0
                    self.active = True
                    return matches[self.index]
            return None

        matches = get_command_matches(self.base)
        if not matches:
            self.reset()
            return None
        if shift:
            self.index = (len(matches) - 1) if self.index <= 0 else (self.index - 1)
        else:
            self.index = 0 if self.index < 0 else ((self.index + 1) % len(matches))
        return matches[self.index]


class LineEditor:
    def __init__(self, term, history=None, completer=None, script_mode=False):
        self.term = term
        self.history = history
        self.completer = completer
        self.script_mode = script_mode

    def _render(self):
        self.term.render(show_cursor=True, script_mode=self.script_mode)

    def _reset_tab(self):
        if self.completer is not None:
            self.completer.reset()

    def _set_line(self, text):
        self.term.current_line = text
        self.term.cursor_pos = len(text)

    def tab(self, shift=False):
        if self.completer is None:
            return
        term = self.term
        result = self.completer.complete(term.current_line, term.cursor_pos, shift)
        if result is not None:
            self._set_line(result)
        self._render()

    def handle(self, kind, val):
        term = self.term

        if kind == "CHAR":
            s = term.current_line
            p = term.cursor_pos
            term.current_line = s[:p] + val + s[p:]
            term.cursor_pos += 1
            self._reset_tab()
            self._render()
            return True

        if kind != "KEY":
            return False

        if val == KEY_PGUP or val == KEY_WHEEL_UP:
            term.scroll_up(1)
            self._render()
        elif val == KEY_PGDN or val == KEY_WHEEL_DOWN:
            term.scroll_down(1)
            self._render()
        elif val == KEY_LEFT:
            if term.cursor_pos > 0:
                term.cursor_pos -= 1
            self._reset_tab()
            self._render()
        elif val == KEY_RIGHT:
            if term.cursor_pos < len(term.current_line):
                term.cursor_pos += 1
            self._reset_tab()
            self._render()
        elif val == KEY_HOME:
            term.cursor_pos = 0
            self._reset_tab()
            self._render()
        elif val == KEY_END:
            term.cursor_pos = len(term.current_line)
            self._reset_tab()
            self._render()
        elif val == KEY_UP or val == KEY_DOWN:
            if self.history is not None:
                if val == KEY_UP:
                    recalled = self.history.prev(term.current_line)
                else:
                    recalled = self.history.next(term.current_line)
                if recalled is not None:
                    self._set_line(recalled)
                    self._reset_tab()
                    self._render()
        elif val == KEY_BACKSPACE:
            if term.cursor_pos > 0:
                s = term.current_line
                p = term.cursor_pos
                term.current_line = s[:p - 1] + s[p:]
                term.cursor_pos -= 1
                self._reset_tab()
                self._render()
        elif val == KEY_DELETE:
            if term.cursor_pos < len(term.current_line):
                s = term.current_line
                p = term.cursor_pos
                term.current_line = s[:p] + s[p + 1:]
                self._reset_tab()
                self._render()
        else:
            return False
        return True
