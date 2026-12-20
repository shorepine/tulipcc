"""Host-side test of the GP8413 accessory DAC drivers (mabeedac, m5dac2).

AMYboard's own CV output DAC is the same chip at 0x58, so on an AMYboard the
drivers must never write there; on Tulip they keep their original 0x59, 0x58
order. Both are frozen into the firmware, so stub `machine` and `tulip`.

Run from anywhere:  python3 tulip/shared/test_mabeedac.py
"""
import os, sys
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "py"))

failures = 0
def check(cond, msg):
    global failures
    print(("  ok   " if cond else "  FAIL ") + msg)
    if not cond:
        failures += 1


class FakeI2C:
    def __init__(self, *args, **kwargs):
        self.writes = []
    def writeto_mem(self, addr, reg, data):
        self.writes.append((addr, reg, bytes(data)))


def load(board):
    for name in ("mabeedac", "m5dac2"):
        sys.modules.pop(name, None)
    sys.modules["machine"] = mock.MagicMock(I2C=FakeI2C)
    sys.modules["tulip"] = mock.MagicMock(board=lambda: board)
    import mabeedac, m5dac2
    return mabeedac, m5dac2


print("1. AMYboard: no channel reaches the on-board DAC at 0x58")
dac, dac2 = load("AMYBOARD")
check(0x58 not in dac.addrs, "0x58 is not in addrs")
check(dac.addrs == (0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F), "addrs are 0x59..0x5F in order")
for ch in range(2 * len(dac.addrs)):
    dac.set(5.0, channel=ch)
hit = [w[0] for w in dac.i2c.writes]
check(0x58 not in hit, "14 channels written, none to 0x58")
check(hit[:4] == [0x59, 0x59, 0x5A, 0x5A], "channels 0-3 go to 0x59, 0x59, 0x5A, 0x5A")
check([w[1] for w in dac.i2c.writes[:4]] == [0x02, 0x04, 0x02, 0x04], "outputs alternate 0x02, 0x04")
try:
    dac.set(1.0, channel=14)
    check(False, "channel 14 raises ValueError")
except ValueError:
    check(True, "channel 14 raises ValueError")
try:
    dac.set(1.0, channel=-1)
    check(False, "channel -1 raises ValueError")
except ValueError:
    check(True, "channel -1 raises ValueError")

print("2. Tulip: the original mapping is unchanged")
dac, dac2 = load("TULIP4_R11")
for ch in range(4):
    dac.set(10.0, channel=ch)
check([(w[0], w[1]) for w in dac.i2c.writes] == [(0x59, 0x02), (0x59, 0x04), (0x58, 0x02), (0x58, 0x04)],
      "channels 0-3 go to 0x59 then 0x58")
check(len(dac.addrs) == 8, "eight units addressable")

print("3. values")
dac.i2c.writes.clear()
dac.set(10.0); dac.set(0.0); dac.set(5.0); dac.set(12.0); dac.set(-1.0)
vals = [w[2][0] | (w[2][1] << 8) for w in dac.i2c.writes]
check(vals == [65535, 0, 32767, 65535, 0], "10V, 0V, 5V, and clamping above and below (%s)" % vals)

print("4. addrs can be overridden")
dac.addrs = (0x59, 0x5B, 0x5D, 0x5F)
dac.i2c.writes.clear()
dac.set(1.0, channel=7)
check(dac.i2c.writes[0][:2] == (0x5F, 0x04), "channel 7 goes to 0x5F")

print("5. m5dac2 is the same driver")
dac, dac2 = load("AMYBOARD")
dac2.set(2.5, channel=3)
check(dac.i2c.writes == [(0x5A, 0x04, bytes([0xff, 0x3f]))], "m5dac2 channel 3 goes to 0x5A, not 0x58")

if failures:
    print("%d FAILED" % failures)
    sys.exit(1)
print("all ok")
