# i2c_lcd.py
# HD44780-compatible character LCD on a PCF8574 I2C "backpack" (the common
# blue/green 16x2 and 20x4 modules, e.g. the Freenove "I2C IIC LCD 2004").
#
#   import amyboard
#   lcd = amyboard.lcd()          # finds 0x27 or 0x3F, 20x4 by default
#   lcd.line(0, "Hello AMYboard")
#   lcd.move_to(0, 2); lcd.putstr("x=%d" % 5)
#   lcd.show()                    # push only the characters that changed
#
# Drawing calls only edit an in-memory copy of the screen; show() diffs it
# against what the glass already shows and sends just the changed runs.  On
# AMYboard firmware those bytes go out through the background I2C task
# (tulip.i2c_bg_write) in small transactions, so show() returns immediately
# and the CV ADC/DAC reads on the same bus interleave between chunks.
#
# Backpack wiring (fixed on these modules): P0=RS P1=RW P2=EN P3=backlight
# P4..P7=D4..D7, so the panel runs in 4-bit mode and is write-only (RW low).

import time

try:
    import tulip
except ImportError:
    tulip = None

# PCF8574 = 0x20..0x27 (modules ship at 0x27), PCF8574A = 0x38..0x3F (0x3F).
# Only the two factory defaults are auto-detected: 0x38..0x3D overlap the OLED
# and the Adafruit encoder jumper range, so other addresses need addr=.
LCD_ADDRS = (0x27, 0x3F)

_RS = 0x01
_EN = 0x04
_BL = 0x08

# HD44780 commands
_CLEAR = 0x01
_ENTRY_INC = 0x06
_DISPLAY_ON = 0x0C
_DISPLAY_OFF = 0x08
_FUNC_4BIT_2LINE = 0x28
_SET_DDRAM = 0x80

# Bytes per background transaction. Every command/character is 6 bytes on
# the wire (~135us at 400kHz), so 126 bytes = 21 characters ~= 2.8ms of bus.
_CHUNK = 126


class I2CLCD:
    """HD44780 character LCD behind a PCF8574 I2C expander.

    i2c: a machine.I2C (or None for a display-less "virtual" LCD that just
    keeps the text, which is what amyboard.lcd() returns on the web/VCV
    simulators and when no panel answers).  addr: I2C address, or None to
    auto-detect 0x27 / 0x3F.  background: send refreshes through the
    firmware's background I2C queue when it exists (AMYboard)."""

    def __init__(self, i2c=None, addr=None, cols=20, rows=4, backlight=True,
                 background=True):
        self.cols = cols
        self.rows = rows
        self.addr = None
        self.errors = 0
        self._i2c = i2c
        self._bl = _BL if backlight else 0
        self._bg = bool(background and tulip is not None
                        and hasattr(tulip, 'i2c_bg_write'))
        self._last_bg_err = 0
        # 20x4 DDRAM row starts are 0x00 0x40 0x14 0x54; 16x2 uses the first two.
        self._row_addr = (0x00, 0x40, cols, 0x40 + cols)
        self._want = [bytearray(b' ' * cols) for _ in range(rows)]
        self._shown = None     # what the glass shows; None == unknown, redraw all
        self._col = 0
        self._row = 0
        if i2c is None:
            return
        present = i2c.scan()
        if addr is None:
            for a in LCD_ADDRS:
                if a in present:
                    addr = a
                    break
            if addr is None:
                raise OSError("no I2C LCD found at 0x27 or 0x3F")
        elif addr not in present:
            raise OSError("no I2C device at 0x%02x" % addr)
        self.addr = addr
        self.init()

    @property
    def available(self):
        """True if a physical panel is attached (False for a virtual LCD)."""
        return self.addr is not None

    # -- low level ---------------------------------------------------------

    def _write_sync(self, data):
        self._i2c.writeto(self.addr, data)

    def _drain(self, max_ms=500):
        if self._bg:
            while tulip.i2c_bg_pending() and max_ms > 0:
                time.sleep_ms(5)
                max_ms -= 5

    def _encode(self, out, val, rs):
        # One byte = two nibbles, each latched on EN's falling edge. The two
        # trailing idle bytes give the controller >=80us (at 400kHz) to finish
        # the instruction before the next one's first nibble arrives, so no
        # busy-flag polling is needed.
        hi = (val & 0xF0) | rs | self._bl
        lo = ((val << 4) & 0xF0) | rs | self._bl
        out.append(hi | _EN)
        out.append(hi)
        out.append(lo | _EN)
        out.append(lo)
        out.append(lo)
        out.append(lo)

    def _cmd_sync(self, val, delay_ms=0):
        out = bytearray()
        self._encode(out, val, 0)
        self._write_sync(out)
        if delay_ms:
            time.sleep_ms(delay_ms)

    def _send(self, data):
        if not data:
            return
        if self._bg:
            mv = memoryview(data)
            for off in range(0, len(data), _CHUNK):
                tulip.i2c_bg_write(self.addr, bytes(mv[off:off + _CHUNK]))
            return
        try:
            mv = memoryview(data)
            for off in range(0, len(data), _CHUNK):
                self._write_sync(mv[off:off + _CHUNK])
        except OSError:
            # Panel unplugged / bus glitch: forget what the glass shows so the
            # next show() rewrites everything, rather than crashing the sketch.
            self.errors += 1
            self._shown = None

    # -- setup ---------------------------------------------------------------

    def init(self):
        """(Re)initialize the controller: 4-bit mode, display on, blank.
        Call again after the panel has been unplugged and replugged."""
        if self.addr is None:
            return
        # Init runs synchronously (it needs real delays); let any queued
        # background writes (OLED, a previous LCD) finish first.
        self._drain()
        self._write_sync(bytes([self._bl]))
        time.sleep_ms(50)
        # Power-on reset dance: three "8-bit mode" nibbles, then 4-bit mode.
        for nib, ms in ((0x30, 5), (0x30, 1), (0x30, 1), (0x20, 1)):
            self._write_sync(bytes([nib | self._bl | _EN, nib | self._bl]))
            time.sleep_ms(ms)
        self._cmd_sync(_FUNC_4BIT_2LINE)
        self._cmd_sync(_DISPLAY_OFF)
        self._cmd_sync(_CLEAR, 3)
        self._cmd_sync(_ENTRY_INC)
        self._cmd_sync(_DISPLAY_ON)
        self._shown = [bytearray(b' ' * self.cols) for _ in range(self.rows)]
        if self._bg:
            self._last_bg_err = tulip.i2c_bg_errors()

    def backlight(self, on=True):
        """Turn the backlight on or off (takes effect immediately)."""
        self._bl = _BL if on else 0
        if self.addr is None:
            return
        self._send(bytes([self._bl]))

    # -- drawing (edits the in-memory screen; call show() to push) -----------

    def clear(self):
        """Blank the whole screen and home the cursor."""
        for r in self._want:
            for i in range(self.cols):
                r[i] = 0x20
        self._col = self._row = 0

    def move_to(self, col, row):
        """Set the position the next putstr() writes at."""
        self._col = col
        self._row = row

    def putstr(self, s):
        """Write text at the cursor. '\\n' moves to the start of the next row;
        text past the right edge is clipped."""
        for ch in str(s):
            if ch == '\n':
                self._col = 0
                self._row += 1
                continue
            if 0 <= self._row < self.rows and 0 <= self._col < self.cols:
                c = ord(ch)
                self._want[self._row][self._col] = c if 32 <= c < 127 else 0x3F
            self._col += 1

    def line(self, row, s, align='left'):
        """Replace a whole row with s, padded with spaces (or clipped) to the
        display width. align may be 'left', 'right' or 'center'."""
        s = str(s)[:self.cols]
        pad = self.cols - len(s)
        if align == 'right':
            s = ' ' * pad + s
        elif align == 'center':
            s = ' ' * (pad // 2) + s
        self.move_to(0, row)
        self.putstr(s + ' ' * (self.cols - len(s)))

    def text(self):
        """The current (wanted) screen contents as a list of row strings."""
        return [bytes(r).decode() for r in self._want]

    # -- refresh -------------------------------------------------------------

    def show(self, full=False):
        """Send the characters that differ from what the panel shows.
        Returns the number of characters sent."""
        if self.addr is None:
            return 0
        if self._bg:
            err = tulip.i2c_bg_errors()
            if err != self._last_bg_err:
                # some queued write (ours or the OLED's) failed: resync fully
                self._last_bg_err = err
                self._shown = None
        if full or self._shown is None:
            self._shown = [bytearray(b'\x00' * self.cols) for _ in range(self.rows)]
        out = bytearray()
        sent = 0
        cols = self.cols
        for r in range(self.rows):
            want = self._want[r]
            shown = self._shown[r]
            c = 0
            while c < cols:
                if want[c] == shown[c]:
                    c += 1
                    continue
                # Start of a changed run. Extend it across a single unchanged
                # character: rewriting it costs the same as the set-address
                # command a new run would need.
                start = c
                end = c + 1
                c += 1
                while c < cols:
                    if want[c] != shown[c]:
                        end = c + 1
                    elif c - end >= 1:
                        break
                    c += 1
                self._encode(out, _SET_DDRAM | (self._row_addr[r] + start), 0)
                for i in range(start, end):
                    self._encode(out, want[i], _RS)
                    shown[i] = want[i]
                sent += end - start
        self._send(out)
        return sent
