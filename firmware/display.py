import sys
import framebuf
import font8x8

stdout = sys.stdout.buffer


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
