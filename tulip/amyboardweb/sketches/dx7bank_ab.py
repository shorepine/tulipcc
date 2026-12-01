# AMYboard Sketch
# Top-level code runs once at boot. loop() is called every 32nd note.
# DESCRIPTION: Step through a DX7 bank (paste your own .SYX) with a soft/hard, low/high test phrase

import amy
from amy import fm

# Paste a DX7 bank here to hear every voice in it. Any 32-voice bank sysex
# (4104 bytes) or single voice works, base64-encoded:
#   base64 -i YOURBANK.SYX
# Paste the output between the quotes. Left empty, the sketch steps through
# the DX7 voices built into AMY instead.
SYX = """
"""

BARS_PER_VOICE = 4      # how long each voice plays before the next one
FIRST_BUILTIN = 128     # AMY's built-in DX7 voices are patches 128-255

if SYX.strip():
    NAMES = fm.syx_names(SYX)
else:
    NAMES = None

voice = 0

def load_voice(v):
    if NAMES:
        fm.load_syx(SYX, voice=v, patch=1024)
        amy.send(synth=1, num_voices=6, patch=1024)
        print("Voice %d/%d: %s" % (v + 1, len(NAMES), NAMES[v]))
    else:
        amy.send(synth=1, num_voices=6, patch=FIRST_BUILTIN + v)
        print("Built-in DX7 voice %d (patch %d)" % (v + 1, FIRST_BUILTIN + v))

load_voice(voice)

# One bar, played in 8th notes: the same notes soft then hard, low then high,
# so velocity and keyboard scaling are easy to hear. MIDI channel 1 also
# plays the current voice; empty PHRASE to play only over MIDI.
PHRASE = [(36, 0.3), (36, 1.0), (48, 0.3), (48, 1.0),
          (72, 0.3), (72, 1.0), (84, 0.3), (84, 1.0)]
count = 0
playing = None

def loop(tick):
    global count, voice, playing
    if count % 4 == 0 and PHRASE:
        step = (count // 4) % len(PHRASE)
        if playing is not None:
            amy.send(synth=1, note=playing, vel=0)
        if step == 0 and count > 0 and (count // 32) % BARS_PER_VOICE == 0:
            voice = (voice + 1) % (len(NAMES) if NAMES else 32)
            load_voice(voice)
        note, vel = PHRASE[step]
        amy.send(synth=1, note=note, vel=vel)
        playing = note
    count += 1
