"""Host-side test: midi.py's port-aware MIDI dispatch (USB vs TRS split).

Stubs the firmware modules midi.py imports and drives c_fired_midi_event() with
a fake tulip.midi_in(True) queue.

Run from anywhere:  python3 tulip/shared/test_midi_ports.py
"""
import os, sys
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "py"))
for name in ("amy", "arpegg", "synth"):
    sys.modules[name] = mock.MagicMock(name=name)

TRS, USB, LOCAL = 0, 1, 2
queue = []
state = {"usb_to_synth": True}
tulip = mock.MagicMock(name="tulip")
tulip.midi_in = lambda with_port=False: (queue.pop(0) if with_port else queue.pop(0)[0]) if queue else None
tulip.usb_midi_to_synth = lambda *a: state["usb_to_synth"]
sysex_queue = []
tulip.sysex_in = lambda with_port=False: (sysex_queue.pop(0) if with_port else sysex_queue.pop(0)[0]) if sysex_queue else None
sys.modules["tulip"] = tulip

import midi

failures = 0
def check(cond, msg):
    global failures
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        failures += 1

assert (midi.TRS, midi.USB, midi.LOCAL) == (TRS, USB, LOCAL)

default_seen, plain_seen, port_seen = [], [], []
midi.midi_event_cb = lambda m: default_seen.append(bytes(m))  # stand-in default callback
midi.MIDI_CALLBACKS.clear()
midi.start_default_callback()
plain = lambda m: plain_seen.append(bytes(m))
with_port = lambda m, p: port_seen.append((bytes(m), p))
midi.add_callback(plain)
midi.add_callback(with_port, with_port=True)

def fire(msgs):
    default_seen.clear(); plain_seen.clear(); port_seen.clear()
    queue.extend(msgs)
    midi.c_fired_midi_event(False)

NOTE = b"\x90\x3c\x7f"
PAD = b"\x96\x00\x05"

# Default: merged -- everything reaches everyone, now with the port.
fire([(NOTE, TRS), (PAD, USB), (NOTE, LOCAL)])
check(default_seen == [NOTE, PAD, NOTE], "default callback sees TRS, USB and local by default")
check(plain_seen == [NOTE, PAD, NOTE], "plain callbacks keep getting fn(message)")
check(port_seen == [(NOTE, TRS), (PAD, USB), (NOTE, LOCAL)], "with_port callbacks get fn(message, port)")

# USB off the synth: default callback skips USB only; user callbacks still get it.
state["usb_to_synth"] = False
fire([(NOTE, TRS), (PAD, USB)])
check(default_seen == [NOTE], "usb_midi_to_synth(False): default callback skips USB")
check(plain_seen == [NOTE, PAD], "usb_midi_to_synth(False): plain callbacks still get USB")
check(port_seen == [(NOTE, TRS), (PAD, USB)], "usb_midi_to_synth(False): with_port callbacks still get USB")
state["usb_to_synth"] = True

# remove_callback works for both kinds, and still raises for unknown fns.
midi.remove_callback(with_port)
midi.remove_callback(plain)
fire([(NOTE, USB)])
check(port_seen == [] and plain_seen == [], "remove_callback removes plain and with_port callbacks")
try:
    midi.remove_callback(plain)
    check(False, "remove_callback of an unregistered fn raises KeyError")
except KeyError:
    check(True, "remove_callback of an unregistered fn raises KeyError")

# Sysex: midi.sysex_callback gets fn(sysex); set_sysex_callback(fn, with_port=True)
# gets fn(sysex, port).
SYSEX = b"\xf0\x7e\x00\x06\x02\x47\xf7"
sysex_seen = []
def fire_sysex(item):
    sysex_seen.clear()
    sysex_queue.append(item)
    midi.c_fired_midi_event(True)

midi.sysex_callback = lambda s: sysex_seen.append(bytes(s))
fire_sysex((SYSEX, USB))
check(sysex_seen == [SYSEX], "midi.sysex_callback = fn still gets fn(sysex)")

midi.set_sysex_callback(lambda s, p: sysex_seen.append((bytes(s), p)), with_port=True)
check(midi.sysex_callback is None, "set_sysex_callback(with_port=True) replaces the plain sysex callback")
fire_sysex((SYSEX, USB))
check(sysex_seen == [(SYSEX, USB)], "set_sysex_callback(fn, with_port=True) gets fn(sysex, port) for USB")
fire_sysex((SYSEX, TRS))
check(sysex_seen == [(SYSEX, TRS)], "set_sysex_callback(fn, with_port=True) gets fn(sysex, port) for TRS")

midi.set_sysex_callback(lambda s: sysex_seen.append(bytes(s)))
check(midi.sysex_port_callback is None, "set_sysex_callback(fn) replaces the with_port sysex callback")
fire_sysex((SYSEX, TRS))
check(sysex_seen == [SYSEX], "set_sysex_callback(fn) gets fn(sysex)")

midi.set_sysex_callback(None)
fire_sysex((SYSEX, TRS))
check(sysex_seen == [] and sysex_queue == [(SYSEX, TRS)], "no sysex callback: sysex is left unread")
sysex_queue.clear()

sys.exit(1 if failures else 0)
