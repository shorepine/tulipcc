"""Host-side test: restarting a sketch must not pile up its MIDI callbacks.

A sketch that calls midi.add_callback() (arp, chords, midi2cv, ...) used to
leave its old callback -- bound to the old module's globals -- registered after
every amyboard.restart_sketch(), so N restarts meant N+1 copies firing. This
stubs the firmware modules amyboard.py imports, writes real sketch.py files to a
temp env dir, and drives run_sketch()/restart_sketch() for real.

Run from anywhere:  python3 tulip/shared/test_amyboard_sketch_midi_callbacks.py
"""
import os, sys, tempfile, types
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "amyboard-py"))
for name in ("tulip", "amy", "upysh"):
    sys.modules[name] = mock.MagicMock(name=name)
sys.modules["amy"].AMY_SEQUENCER_PPQ = 48
sys.modules["tulip"].board = lambda: "AMYBOARD"

# A real (tiny) midi module: the callback registry is what's under test.
midi = types.ModuleType("midi")
midi.MIDI_CALLBACKS = set()
midi.MIDI_PORT_CALLBACKS = set()
midi.sysex_callback = None
midi.sysex_port_callback = None
midi.add_callback = lambda fn, with_port=False: (midi.MIDI_PORT_CALLBACKS if with_port else midi.MIDI_CALLBACKS).add(fn)
midi.remove_callback = lambda fn: midi.MIDI_CALLBACKS.remove(fn)
sys.modules["midi"] = midi

import amyboard

ENV = tempfile.mkdtemp()
amyboard._ensure_current_env_layout = lambda: ENV
amyboard._extract_knobs_from_file = lambda path: ""
amyboard._apply_knobs_text = lambda text: None
amyboard._start_sketch_loop = lambda fn: None
amyboard.display = object()  # skip init_display()

SKETCH_CB = """
import midi
def on_midi(m):
    pass
midi.add_callback(on_midi)
"""
SKETCH_SYSEX = SKETCH_CB + """
def on_sysex(s):
    pass
midi.sysex_callback = on_sysex
"""
SKETCH_STOPS_DEFAULT = """
import midi
midi.remove_callback(midi.SYSTEM_CB)
"""
SKETCH_EMPTY = "x = 1\n"
SKETCH_SYSEX_PORT = """
import midi
def on_sysex_port(s, port):
    pass
midi.sysex_port_callback = on_sysex_port
"""
SKETCH_PORT_CB = """
import midi
def on_midi_port(m, port):
    pass
midi.add_callback(on_midi_port, with_port=True)
"""


def write_sketch(src):
    with open(os.path.join(ENV, "sketch.py"), "w") as f:
        f.write(src)


def sketch_cbs():
    return [fn for fn in midi.MIDI_CALLBACKS if fn is not midi.SYSTEM_CB]


def system_cb(m):
    pass


failures = []


def check(cond, msg):
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        failures.append(msg)


# Firmware registers its own callback before any sketch runs (Tulip's
# midi.start_default_callback() does this); it must survive every restart.
midi.SYSTEM_CB = system_cb
midi.add_callback(system_cb)

write_sketch(SKETCH_CB)
amyboard.run_sketch()  # boot
check(len(sketch_cbs()) == 1, "boot: one sketch callback")

for i in range(5):
    amyboard.restart_sketch()
check(len(sketch_cbs()) == 1, "5 restarts: still exactly one sketch callback (got %d)" % len(sketch_cbs()))
check(sketch_cbs()[0] is sys.modules["sketch"].on_midi, "the remaining callback is the NEW module's")
check(system_cb in midi.MIDI_CALLBACKS, "system callback kept")

write_sketch(SKETCH_SYSEX)
amyboard.restart_sketch()
check(midi.sysex_callback is sys.modules["sketch"].on_sysex, "sysex_callback set by sketch")

write_sketch(SKETCH_EMPTY)
amyboard.restart_sketch()
check(sketch_cbs() == [], "switching to a sketch with no callbacks removes the old one")
check(midi.sysex_callback is None, "old sketch's sysex_callback cleared")
check(midi.MIDI_CALLBACKS == {system_cb}, "only the system callback remains")

write_sketch(SKETCH_STOPS_DEFAULT)
amyboard.restart_sketch()
check(system_cb not in midi.MIDI_CALLBACKS, "sketch may remove the system callback while it runs")
write_sketch(SKETCH_EMPTY)
amyboard.restart_sketch()
check(system_cb in midi.MIDI_CALLBACKS, "system callback restored after that sketch is replaced")

# Port-aware callbacks (midi.add_callback(fn, with_port=True)) live in their
# own set and must be cleaned up on restart too.
write_sketch(SKETCH_PORT_CB)
for i in range(4):
    amyboard.restart_sketch()
check(len(midi.MIDI_PORT_CALLBACKS) == 1, "4 restarts: exactly one with_port sketch callback (got %d)" % len(midi.MIDI_PORT_CALLBACKS))
check(next(iter(midi.MIDI_PORT_CALLBACKS)) is sys.modules["sketch"].on_midi_port, "the remaining with_port callback is the NEW module's")
write_sketch(SKETCH_EMPTY)
amyboard.restart_sketch()
check(midi.MIDI_PORT_CALLBACKS == set(), "switching sketches removes the old with_port callback")

# A with_port sysex callback (midi.set_sysex_callback(fn, with_port=True))
# is cleared on restart too.
write_sketch(SKETCH_SYSEX_PORT)
amyboard.restart_sketch()
check(midi.sysex_port_callback is sys.modules["sketch"].on_sysex_port, "sysex_port_callback set by sketch")
write_sketch(SKETCH_EMPTY)
amyboard.restart_sketch()
check(midi.sysex_port_callback is None, "old sketch's sysex_port_callback cleared")

if failures:
    print("\n%d FAILED" % len(failures))
    sys.exit(1)
print("\nall passed")
