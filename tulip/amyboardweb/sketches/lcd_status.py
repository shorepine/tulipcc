# AMYboard Sketch
# Top-level code runs once at boot. loop() is called every 32nd note.
# DESCRIPTION: Show the patch name, filter, last note and bar count on a 20x4 I2C character LCD.
#
# Plug a PCF8574-backpack HD44780 LCD (e.g. Freenove "I2C IIC LCD 2004", address
# 0x27 or 0x3F) into the I2C port -- see docs/amyboard/lcd.md for wiring.
# Play channel 1 over MIDI and the screen follows along:
#
#   001 A11 Brass Set 1     <- channel-1 patch number + name (MIDI program change)
#   Cut  1200Hz Res 0.70    <- channel-1 filter, read back from AMY
#   Note C#4 vel 100        <- last note played on channel 1
#   CC74=64      Bar 12.3   <- last CC received, sequencer bar.beat
#
# Without an LCD attached (or in the web simulator) the first 16 columns are
# mirrored onto the OLED / simulator screen instead.
import amy, amyboard, midi
from patches import patches as PATCH_NAMES

CHANNEL = 1          # MIDI channel / AMY synth to follow
REFRESH_STEPS = 2    # redraw every 2 x 32nd notes (~7 Hz at 108 BPM)
FILTER_POLL_STEPS = 8  # re-read the filter from AMY at least this often

lcd = amyboard.lcd()
oled = amyboard.display if (not lcd.available and amyboard.display is not None
                            and amyboard.display.available) else None

_EXTRA_NAMES = {
    256: "Piano",
    257: "AMYboard",
    258: "GM drums",
    384: "TR-808 kit", 385: "TR-909 kit", 386: "Linn 9000 kit",
    387: "MR-12 kit", 388: "Tokyo Synth kit", 389: "Power kit",
    390: "Percussion kit",
}
_NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")


def patch_name(n):
    if 0 <= n < len(PATCH_NAMES):
        return PATCH_NAMES[n].strip()
    return _EXTRA_NAMES.get(n, "patch")


def note_name(n):
    return "%s%d" % (_NOTE_NAMES[n % 12], n // 12 - 1)


# --- state, updated from the MIDI callback and read by loop() ---------------
patch = None          # channel-1 patch number; read from the knobs on first loop()
bank_msb = None       # last CC0 on our channel, mirrors amy_midi.c's PC banking
last_note = None
last_vel = 0
last_cc = None        # (cc, value)
cutoff = None
resonance = None
filter_dirty = True


def midi_cb(m):
    global patch, bank_msb, last_note, last_vel, last_cc, filter_dirty
    if not m or m[0] < 0x80 or m[0] >= 0xF0:
        return
    if (m[0] & 0x0F) + 1 != CHANNEL:
        return
    status = m[0] & 0xF0
    if status == 0x90 and len(m) > 2 and m[2] > 0:
        last_note, last_vel = m[1], m[2]
    elif status == 0xB0 and len(m) > 2:
        last_cc = (m[1], m[2])
        if m[1] == 0:
            bank_msb = m[2]
        filter_dirty = True
    elif status == 0xC0 and len(m) > 1:
        # Same bank resolution AMY's own program change handler uses.
        bank = bank_msb
        if bank is None:
            bank = (patch or 0) >> 7
            if bank == 2:
                bank = 0
        patch = m[1] + 128 * bank
        filter_dirty = True


# Sketch restarts don't clear MIDI callbacks, so drop the previous run's first.
try:
    midi.remove_callback(midi._lcd_status_cb)
except (AttributeError, KeyError):
    pass
midi._lcd_status_cb = midi_cb
midi.add_callback(midi_cb)


def _num_after(s, key):
    """Float after the first `key` letter in an AMY wire command, or None."""
    i = s.find(key)
    if i < 0:
        return None
    j = i + 1
    while j < len(s) and s[j] in "0123456789.-":
        j += 1
    try:
        return float(s[i + 1:j])
    except ValueError:
        return None


def read_filter():
    """Base filter cutoff / resonance of the synth's first filtered osc."""
    global cutoff, resonance
    try:
        cmds = amy.get_synth_commands(CHANNEL)
    except Exception:
        return
    cutoff = resonance = None
    for c in cmds.split("\n"):
        if not c.startswith("v"):
            continue
        f = _num_after(c, "F")
        if f is not None:
            cutoff = f
            resonance = _num_after(c, "R")
            return


def knob_patch():
    """Channel-1 patch the sketch's knobs (or the boot default) set up."""
    for line in globals().get("_auto_generated_knobs", "").split("\n"):
        line = line.strip()
        prefix = "i%dK" % CHANNEL
        if line.startswith(prefix):
            j = len(prefix)
            while j < len(line) and line[j].isdigit():
                j += 1
            if j > len(prefix):
                return int(line[len(prefix):j])
    return 257


def draw(step):
    lcd.line(0, "%03d %s" % (patch, patch_name(patch)))
    if cutoff is None:
        lcd.line(1, "Cut   --    Res  --")
    else:
        res = "%4.2f" % resonance if resonance is not None else "  --"
        lcd.line(1, "Cut %5dHz Res %s" % (int(cutoff), res))
    if last_note is None:
        lcd.line(2, "Note --")
    else:
        lcd.line(2, "Note %-4s vel %3d" % (note_name(last_note), last_vel))
    cc = "CC%d=%d" % last_cc if last_cc else "CC --"
    bar = "Bar %d.%d" % (step // 32 + 1, (step % 32) // 8 + 1)
    lcd.line(3, cc + " " * (lcd.cols - len(cc) - len(bar)) + bar)
    if lcd.available:
        lcd.show()
    elif oled is not None:
        oled.fill(0)
        for r, s in enumerate(lcd.text()):
            oled.text(s[:16], 0, r * 14, 255)
        oled.show()


def loop(tick):
    global patch, filter_dirty
    step = tick // amyboard.TICKS_PER_STEP
    if step % REFRESH_STEPS:
        return
    if patch is None:
        patch = knob_patch()
    if filter_dirty or step % FILTER_POLL_STEPS == 0:
        filter_dirty = False
        read_filter()
    draw(step)

# Do not edit. Set automatically by the knobs on AMYboard Online.
_auto_generated_knobs = """
"""
