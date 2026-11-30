"""Host-side test of amyboard.slider() (Adafruit NeoSlider, product 5295)
against a register-level fake seesaw bus, plus the encoder-autodetect
exclusion that keeps a NeoSlider from being taken for a rotary encoder.

Same approach as test_amyboard_encoder.py: amyboard.py is frozen into the
firmware, so stub the firmware modules it imports and drive it on the host.

Run from anywhere:  python3 tulip/shared/test_amyboard_neoslider.py
"""
import os, sys, struct
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "amyboard-py"))
for name in ("tulip", "midi", "amy"):
    sys.modules[name] = mock.MagicMock(name=name)
sys.modules["amy"].AMY_SEQUENCER_PPQ = 48
sys.modules["tulip"].board = lambda: "AMYBOARD"

import amyboard

SEESAW_HW_ID = 0x87  # ATtiny817


class FakeI2C:
    """devices: {addr: seesaw product id, or 'other' for a non-seesaw chip}."""
    def __init__(self, devices, pot=None):
        self.devices = devices
        self.pot = pot or {}      # {addr: 0..1023}
        self.pending = {}
        self.writes = []
        self.fail = set()         # addrs whose next transactions raise OSError

    def scan(self):
        return sorted(self.devices)

    def writeto(self, addr, data):
        if addr not in self.devices or addr in self.fail:
            raise OSError("no device at 0x%02x" % addr)
        self.writes.append((addr, bytes(data)))
        self.pending[addr] = bytes(data)

    def writeto_mem(self, addr, reg, data):
        self.writes.append((addr, bytes([reg]) + bytes(data)))

    def readfrom(self, addr, n):
        if addr not in self.devices or addr in self.fail:
            raise OSError("no device")
        req = self.pending.get(addr, b"")
        prod = self.devices[addr]
        if prod == "other":
            return bytes([0x12] * n)
        if req[:2] == bytes([0x00, 0x01]):
            return bytes([SEESAW_HW_ID]) + bytes(n - 1)
        if req[:2] == bytes([0x00, 0x02]):
            return struct.pack(">I", (prod << 16) | 1)[:n]
        if req[:2] == bytes([0x09, 0x07 + 18]):      # ADC channel for seesaw pin 18
            return struct.pack(">H", self.pot.get(addr, 0))
        if req[:2] == bytes([0x01, 0x04]):
            return b"\xff\xff\xff\xff"
        return bytes(n)

    def readfrom_into(self, addr, buf):
        buf[:] = self.readfrom(addr, len(buf))


def use(devices, **kw):
    bus = FakeI2C(devices, **kw)
    amyboard.get_i2c = lambda: bus
    amyboard._seesaw_missing.clear()
    return bus


fails = []
def check(label, got, want):
    ok = got == want
    print(("  ok   " if ok else "  FAIL ") + "%s: %r%s" % (label, got, "" if ok else " (want %r)" % (want,)))
    if not ok:
        fails.append(label)

amyboard.time.sleep = lambda s: None

print("1. NeoSlider alone at its default 0x30")
bus = use({0x30: 5295}, pot={0x30: 1023})
s = amyboard.slider()
check("available", s.available, True)
check("addr", s.addr, 0x30)
check("neopixel pin 14", (0x30, bytes([0x0E, 0x01, 14])) in bus.writes, True)
check("neopixel buffer 4 px", (0x30, bytes([0x0E, 0x03, 0, 12])) in bus.writes, True)
check("raw", s.raw(), 1023)
check("value at top", s.value(), 1.0)
bus.pot[0x30] = 0
check("value at bottom", s.value(), 0.0)
bus.pot[0x30] = 512
check("cc mid", s.cc(), 64)

print("2. invert flips the direction")
s2 = amyboard.slider(invert=True)
bus.pot[0x30] = 1023
check("inverted top", s2.value(), 0.0)

print("3. pixels")
bus.writes.clear()
s.fill(10, 20, 30)
check("fill buffer write (GRB x4)", bus.writes[0], (0x30, bytes([0x0E, 0x04, 0, 0]) + bytes([20, 10, 30]) * 4))
check("fill then show", bus.writes[1], (0x30, bytes([0x0E, 0x05])))
bus.writes.clear()
s.pixel(2, 255, 0, 0); s.pixel(9, 1, 1, 1); s.show()
check("pixel 2 staged, out-of-range ignored, show",
      bus.writes, [(0x30, bytes([0x0E, 0x04, 0, 6, 0, 255, 0])), (0x30, bytes([0x0E, 0x05]))])

print("4. bus error keeps the last good value")
bus.pot[0x30] = 1023
s.value()
bus.fail.add(0x30)
check("raw None on error", s.raw(), None)
check("value holds", s.value(), 1.0)

print("5. no slider: virtual Slider, everything no-ops")
bus = use({0x48: "other", 0x58: "other"})
s = amyboard.slider()
check("available", s.available, False)
check("value", s.value(), 0.0)
check("cc", s.cc(), 0)
s.fill(1, 2, 3); s.pixel(0, 1, 2, 3); s.show()
check("no writes", bus.writes, [])

print("6. autodetect skips OLED / LCD addresses; explicit addr= reaches them")
bus = use({0x3C: "other", 0x3F: "other", 0x3E: 5295})
s = amyboard.slider()
check("not autodetected at 0x3E", s.available, False)
check("nothing written to OLED / LCD",
      [w for w in bus.writes if w[0] in (0x3C, 0x3F)], [])
s = amyboard.slider(addr=0x3E)
check("explicit 0x3E", (s.available, s.addr), (True, 0x3E))
check("explicit missing addr", amyboard.slider(addr=0x31).available, False)

print("7. a second slider; first one found is the lowest address")
use({0x32: 5295, 0x31: 5295})
check("first", amyboard.slider().addr, 0x31)

print("8. a NeoSlider in the encoder range is not an encoder")
use({0x36: 5295, 0x37: 4991})
check("encoder devices", amyboard._detect_encoder_devices(), [("adafruit_single", 0x37)])
use({0x36: 5295})
check("encoder() finds none", amyboard.encoder().type, None)

print("9. scan_i2c names it")
use({0x30: 5295, 0x48: "other"})
rows = amyboard.scan_i2c(verbose=False)
check("0x30 row", rows[0], (0x30, None, "seesaw board, firmware product 5295 (Adafruit NeoSlider)"))

print("10. web simulator: virtual slider, no bus access")
sys.modules["tulip"].board = lambda: "AMYBOARD_WEB"
amyboard.get_i2c = lambda: (_ for _ in ()).throw(AssertionError("bus touched"))
s = amyboard.slider()
check("web available", s.available, False)
sys.modules["tulip"].board = lambda: "AMYBOARD"

print()
if fails:
    print("%d FAILED: %s" % (len(fails), ", ".join(fails)))
    sys.exit(1)
print("all passed")
