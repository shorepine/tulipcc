# Driver for the M5Stack DAC2 unit: the same GP8413 chip as the Mabee DAC, so
# this is the mabeedac driver under another name.
#   import m5dac2; m5dac2.set(5.0, channel=0)   # up to 10.0V
# Channels 2n and 2n+1 are the unit at mabeedac.addrs[n]; see mabeedac.py for
# the addresses, and for why 0x58 is not used on an AMYboard.
import mabeedac

def set(volts, channel=0):
    mabeedac.set(volts, channel)
