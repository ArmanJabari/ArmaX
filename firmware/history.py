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