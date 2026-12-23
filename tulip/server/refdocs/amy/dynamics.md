# Bus dynamics: a compressor, a sidechain and a duck/gate from two hooks

AMY has per-bus distortion, EQ, chorus, echo and reverb, and no dynamics. A
host can add them without changing AMY: the bus hook already runs where a
compressor belongs, after a bus's effects and before the buses are mixed, and
a synth's note output can tell the host when a drum was hit.

This page walks through an example that builds three stages on those two
hooks:

- **a compressor on each bus**: threshold, ratio, soft knee, attack, release,
  makeup;
- **a sidechain**: the same compressor driven by the level of *another* bus,
  e.g. a pad ducked by a kick on its own bus;
- **a duck and a gate keyed by notes**: every note-on of one synth pulls
  chosen buses down by a set depth (duck), or opens them from a floor (gate),
  with an envelope whose shape does not depend on the drum's sound.

The code is [`examples/AMY_dynamics/amy_dynamics.c`](../examples/AMY_dynamics/amy_dynamics.c)
and its header, plain C on AMY's public API that any host can build; the
sketch beside them, `AMY_dynamics.ino`, plays a pad against a drum pattern
three ways: compressed by the drum bus, ducked on each kick, and gated
open on each kick.

## Setup

```c
#include "amy_dynamics.h"

amy_config_t c = amy_default_config();
dyn_install(&c);          // sets amy_external_bus_postprocess_hook and amy_external_cv_output_hook
amy_start(c);

// Bus 0: compressed 4:1 above -18 dB.
dyn_comp_t comp = { .threshold_db = -18, .ratio = 4, .knee_db = 6,
                    .attack_ms = 5, .release_ms = 120, .makeup_db = 3, .key_bus = -1 };
dyn_set_comp(0, &comp);
```

`dyn_set_comp(bus, NULL)` turns a compressor off; its bus ramps back to unity
over 32 frames and is then passed through untouched.

## Where the stages run

AMY calls `amy_external_bus_postprocess_hook(bus, buf, len)` once per bus per
block, from bus 0 up to `amy_global.highest_bus`, after that bus's effects.
`buf` holds `AMY_NCHANS` channel blocks one after the other (hooks table in
[api.md](api.md)). `amy_fill_buffer()` runs the effects and the hook for
every bus first and mixes the buses after that, so every bus block stays
writable until the last call returns.

**The example does its work at the last bus.** A compressor keyed by bus 1
that acts on bus 0 needs bus 1's block, which does not exist yet when bus 0's
call arrives. So the hook keeps each bus's pointer and, at the call for the
highest bus, runs every stage with all the blocks in view:

```mermaid
flowchart LR
    FX0["bus 0 FX"] --> H0["hook(0): keep pointer"]
    H0 --> FX1["bus 1 FX"] --> H1["hook(1) = highest bus"]
    H1 --> D["1. detect: every key level,<br/>before any gain"]
    D --> K["2. duck / gate<br/>on masked buses"]
    K --> C["3. compressor<br/>on each bus"]
    C --> M["mixdown"]
```

Detection comes first so that each compressor hears its key as the effects
left it, not after the duck or another compressor has turned it down.

`highest_bus` grows the first time something touches a higher bus. An event
from another thread does that between blocks; only a hook that itself loads a
patch or a sample can do it in the middle of a walk. The hook marks a block
done at bus 0 and does nothing for a bus that turns up after the stages ran;
that bus is processed from the next block on.

## The control loop every stage shares

All three stages update their gain once per **sub-block of 32 frames**
(0.67 ms at 48 kHz) and ramp it linearly across the sub-block's samples, so a
gain change is never a step. `AMY_BLOCK_SIZE` is a power of two of at least
32, so sub-blocks always tile a block.

Levels and gain reductions are kept in the **log2 domain** (1.0 = 6.02 dB),
using AMY's `log2_lut()` and `exp2_lut()`. A threshold, a ratio and a knee
are then additions and multiplications, and the gain is one `exp2_lut()` per
sub-block.

The **envelope** follows a target gain reduction with a one-pole step per
sub-block: the attack coefficient while the target is at or below the
current reduction, the release coefficient otherwise. Attack and release are
given as the time to cover 90 % of a step, so the coefficient for a time T is
`1 - exp(-0.667 ms x ln 10 / T)`. A hold time delays the release after the
last sub-block that pushed the reduction down.

**Fixed point and float.** The example uses only AMY's `SAMPLE` macros
(`F2S`, `S2F`, `SMULR6`, `log2_lut`, `exp2_lut`), so it builds unchanged with
`AMY_FLOAT_SAMPLES`. Float math runs in the setters, the meter readout and
the CV hook only; built for a Cortex-M0+ the render path calls no float
helper.

## Compressor

**Detector.** The peak of the key bus over each sub-block, both channels
linked: the louder channel sets the gain for both, which keeps the stereo
image still.

**Static curve.** With `over = level - threshold` and
`slope = 1/ratio - 1`, the gain reduction is

| region | reduction |
|---|---|
| `over <= -knee/2` | 0 |
| `-knee/2 < over < knee/2` | `slope x (over + knee/2)^2 / (2 x knee)` |
| `over >= knee/2` | `slope x over` |

A ratio of 0 stands for infinity (`slope = -1`): a level above the threshold
comes out at it. A ratio between 0 and 1 is taken as 1. At the threshold itself a 6 dB knee at 4:1 takes 0.56 dB off,
`slope x knee / 8`.

**Gain.** The reduction goes through the envelope; makeup is added in the
log2 domain before `exp2_lut()`. The smoothed reduction is published once a
block for a meter (`dyn_comp_reduction_db()`).

**The threshold is relative to the bus before its `volume`.** The detector
reads the post-effects bus block, which is upstream of the mixdown's
per-bus `volume`, so turning a bus's `volume` down does not change how hard
its compressor works. A host that wants the threshold to follow `volume` can
multiply the detected peak by `amy_global.volume[key]`.

## Sidechain: one bus keyed by another

`key_bus` names the bus whose level drives the compressor; `-1` is the
compressor's own bus. The gain still applies only to the compressor's bus;
the key bus is not changed by it.

The classic use is a pad pumping against a kick. Route the kick's synth to
its own bus and key the pad's bus by it:

```python
amy.send(synth=10, bus=1)          # the kick on bus 1; the pad stays on bus 0
```

```c
dyn_comp_t sc = { .threshold_db = 6, .ratio = 10, .knee_db = 0,
                  .attack_ms = 1, .release_ms = 150, .makeup_db = 0, .key_bus = 1 };
dyn_set_comp(0, &sc);              // bus 0 follows bus 1's level
```

The threshold sits above 0 dB because the key is read before the bus
`volume`: in the sketch's render, the default drum kit peaks near +11 dB on
the kick and +5 dB on a closed hat there. Between the two, only the kick pumps the pad (about
4 dB per kick with these settings); at +3 dB the hats start to pump it as
well. `examples/AMY_dynamics/AMY_dynamics.ino` plays this setup.

An audio key follows the kick as it sounds: a longer or louder kick ducks
longer or deeper, and a kick with a slow attack ducks late. When the duck
should have a fixed shape per hit instead, key it by notes.

## Duck and gate keyed by notes

**The trigger is a note output.** A synth with
`note_output='CV_GATE,...'` calls the host's `amy_external_cv_output_hook`
with a voltage for each note event, *in addition* to playing its own voices
(see [note_outputs.md](note_outputs.md)). The example puts the velocity on
control output `DYN_TRIGGER_CV` and parks pitch and gate on `DYN_PARK_CV`,
which its hook ignores:

```python
amy.send(synth=10, note_output='%d,2,2,3' % amy.NOTE_OUTPUT_CV_GATE)
```

or from C, `dyn_trigger_wire(buf, 10); amy_add_message(buf);`. A synth with
no voices works too: it then triggers the duck and makes no sound.

**The velocity output carries the trigger, not the gate.** `CV_GATE` is
monophonic and legato: a note-on while another note is held moves the pitch
and leaves the gate high, so a drum that is never released would raise its
gate only once. The velocity voltage is written on every note-on, so it is
the one that marks every hit.

```c
dyn_duck_t duck = { .depth_db = 24, .attack_ms = 2, .hold_ms = 30, .release_ms = 300,
                    .bus_mask = 1u << 0, .gate = 0, .velocity = 0 };
dyn_set_duck(&duck);
```

**Shape.** A hit pulls the masked buses down to `depth` in `attack_ms`,
holds them there for `hold_ms`, then releases them over `release_ms` (90 %
of the way back). To land on the depth in exactly the attack time, the
attack heads for `depth / 0.9` and stops at `depth`: a one-pole covers 90 %
of its step in its time constant, and 90 % of `depth / 0.9` is `depth`. A
softer hit during a deeper release does not pull the reduction back up.

**Gate** (`.gate = 1`) uses the same envelope inverted against a floor: the
masked buses sit at `-depth` between hits and a hit opens them to unity,
holds them open, and closes them over the release. The sketch's gate is
the duck above with `.gate = 1`: the pad sits 24 dB down, and each kick
opens it and lets it close over 300 ms. Keyed by a 16th-note rhythm on the
trigger synth instead, the same gate turns a held pad into a pulsing one.

**Velocity** (`.velocity = 1`) scales the depth by the hit's velocity: a hit
at velocity 0.5 ducks 12 dB of a 24 dB depth.

### What to know before keying by notes

- **The trigger fires when the note event is added, not when it plays.** AMY
  calls the CV hook while it turns the event into queued changes. A note
  played now, or fired by AMY's sequencer, plays in the same block, and the
  duck starts in that block. With `latency_ms` set, or a note sent with a
  future `time`, the note plays that much later and the duck leads it: by
  104.5 ms at `latency_ms=100` (256-frame blocks at 44.1 kHz). Keep
  `latency_ms` at 0 for a note-keyed duck, or key by audio.
- **Every note of the trigger synth is a hit.** A drum kit played from one
  synth ducks on the snare too. Give the kick its own synth, or extend the
  hook to accept one note: the pitch voltage is written before the velocity
  on every note-on, so the hook can latch the last pitch and compare it.
- **The control outputs are shared with real CV jacks.** On a host that
  drives a DAC from `amy_external_cv_output_hook`, choose `DYN_TRIGGER_CV`
  and `DYN_PARK_CV` among outputs it does not use (raise `AMY_MAX_CV_OUT` if
  needed) and call `dyn_cv_output()` from the host's own hook instead of
  letting `dyn_install()` take the slot.

## Threads

| entry | runs on | rule |
|---|---|---|
| bus hook | the render thread, inside `amy_fill_buffer()`, queue lock not held | takes `amy_grab_lock()` only in a block after a setter ran, to copy the settings |
| CV hook | whichever thread adds the note event; may hold AMY's queue lock | must not take the lock; stores one 32-bit word |
| `dyn_set_comp()`, `dyn_set_duck()` | any thread, outside AMY's hooks | derive coefficients, then copy them in under `amy_grab_lock()` |

The trigger word packs a hit count and the velocity, and only the CV hook
writes it. Two threads adding trigger notes at the same instant can lose one
of the two hits; a hit is never invented. The stages read the word once per
block, so hits that land in the same block are one hit, at the later
velocity.

## Cost

Per sample and channel, each stage that is changing a bus costs one
multiply for the gain ramp, and each active compressor scans its key for the
peak. A stage at unity skips its bus (a duck between hits, a compressor
below threshold with no makeup), and with every stage off the blocks are
not touched. Per sub-block a compressor adds one `log2_lut()` and one
`exp2_lut()`.

Estimated from the compiled inner loops for a Cortex-M0+ (RP2040), not
measured: a gain ramp is about 33 cycles per stereo frame and a key scan
about 22, so each bus being ramped costs about 1.1 % of a 133 MHz core at
44.1 kHz and each key scan about 0.7 %. On that core `SMULR6` has no 64-bit
multiply and rounds both operands to 12 fractional bits, the same order of
precision as the mixdown's own `MUL8_SS`.

## Extending it

The example keeps to the core of each stage. Directions a host can take it:

- **Parallel compression**: blend the gain toward unity,
  `g = 1 + mix x (g - 1)`.
- **A sidechain filter**: run the key's `(L+R)/2` through a one-pole low-pass
  (or its complementary high-pass) before the peak, so a compressor reacts
  to the kick and not to the hats.
- **A release synced to the tempo**: derive `release_ms` from
  `amy_global.tempo` and a note length whenever the tempo changes.
- **A note-selective trigger**: latch the pitch output as described above.
- **A limiter on the sum**: the same pattern at the last bus, solving one
  gain for all buses from their weighted sum, with one sub-block of
  lookahead (delay every bus 32 frames).
- **Settings swept every block** (a knob or an LFO on the host side): each
  setter call takes `amy_grab_lock()` and makes the next block take it too.
  Publishing each field as its own 32-bit word, with the render deriving
  the coefficients when a word changes, keeps the lock out of both paths.
  C11 `atomic_load()`/`atomic_store()` of a 32-bit word compile to a plain
  load or store plus `dmb` even on Cortex-M0; read-modify-write atomics
  there call libatomic. The `expf()` then runs in the render on each
  change, so on a core without an FPU a table or a fixed-point series keeps
  it off soft float.
