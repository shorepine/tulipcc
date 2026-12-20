# Driver for GP8413 dual-channel 0-10V DACs on the I2C port:
# the Makerfabs Mabee DAC (https://www.makerfabs.com/mabee-dac-gp8413.html)
# and the M5Stack DAC2 unit (see m5dac2.py).
#
#   import mabeedac
#   mabeedac.set(5.0, channel=0)   # up to 10.0V
#
# Each unit has two outputs, so channels 2n and 2n+1 are the unit at
# mabeedac.addrs[n]. The chip's address is 0x58 + A0 + 2*A1 + 4*A2, set by
# solder straps. A Mabee DAC ships at 0x59 (A0 high, A1 and A2 low). On the
# Mabee DAC V1.1 schematic: R3 pulls A0 high (fitted), R5 and R12 pull A1
# and A2 high (not fitted), and R4, R11, R13 are their counterparts to GND.
#
# AMYboard's own CV output DAC is the same chip, fixed at 0x58, so 0x58 is left
# out of the list there: never strap an external unit to 0x58 on an AMYboard.
# Set mabeedac.addrs yourself to use a different set or order of addresses.
from machine import I2C

ONBOARD_ADDR = 0x58  # AMYboard's CV output DAC


def _default_addrs():
    # 0x59 then 0x58 first: the order this driver has always used on Tulip.
    addrs = (0x59, 0x58, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F)
    try:
        import tulip
        if tulip.board() == "AMYBOARD":
            addrs = tuple(a for a in addrs if a != ONBOARD_ADDR)
    except Exception:
        pass
    return addrs


i2c = I2C(0, freq=400000)
addrs = _default_addrs()


def set(volts, channel=0):
    unit = channel // 2
    if channel < 0 or unit >= len(addrs):
        raise ValueError("channel %d: mabeedac.addrs has %d DACs (channels 0-%d)"
                         % (channel, len(addrs), 2 * len(addrs) - 1))
    val = int((volts/10.0) * 65535.0)
    if(val>65535): val = 65535
    if(val<0): val = 0
    b1 = (val & 0xff00) >> 8
    b0 = (val & 0x00ff)
    ch = 0x04 if channel % 2 else 0x02
    i2c.writeto_mem(addrs[unit], ch, bytes([b0,b1]))
