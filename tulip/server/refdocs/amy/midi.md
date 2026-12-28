# AMY MIDI Mode

AMY assigns `synth`s between 1 and 16 to MIDI channels and listens to MIDI messages on those synths. For example, to set up a MIDI channel with a Juno-6 patch, you simply do

```python
amy.send(synth=1, patch_number=3, num_voices=5)
```

Where `num_voices` indicates the polyphony supported for that channel. AMY will handle note stealing and voice allocation. 

## Note ons, offs, pitch bend, sustain

AMY responds to [MIDI note ons](http://midi.teragonaudio.com/tech/midispec/noteon.htm) and [note offs.](http://midi.teragonaudio.com/tech/midispec/noteoff.htm)

AMY responds to [MIDI pitch bend messages.](http://midi.teragonaudio.com/tech/midispec/wheel.htm) This does apply to every note played on the entire AMY instance.

AMY responds to [MIDI sustain pedal messages.](http://midi.teragonaudio.com/tech/midispec/hold.htm)

## Control changes

AMY will turn off all notes when receiving an [All Notes Off control change.](http://midi.teragonaudio.com/tech/midispec/ntnoff.htm)

If you enable a [MIDI input hook](api.md) you can add more controller mappings. In the AMY source we provide [midi_mappings.c](../src/midi_mappings.c) with examples. The `juno_filter_midi_handler` assigns MIDI CC 70 to `filter_freq` and 71 to `resonance`. You probably want to make your own [MIDI input hook](api.md) to expand on this for your use cases.

AMY responds to a so far small set of [MIDI CC changes](http://midi.teragonaudio.com/tech/midispec/ctl.htm) to apply to [CtrlCoefs](synth.md) on that channel.

**TODO: fill this in**

## Program changes

AMY responds to [MIDI program changes](http://midi.teragonaudio.com/tech/midispec/pgm.htm). Since program changes are limited to 0-127, right now, we only support switching within an AMY "bank" -- if a synth is setup for Juno-6 (0-127), you can only change between other Juno-6 patches. If a synth is setup for DX-7 (128-255), you can set any DX-7 patch. For example, to change a DX7 patch from 5 to 3, send a program change to that synth with `128+3 = 131`. 

**TODO: BANKS**

## SYSEX

AMY can receive its [wire messages](api.md) over [SYSEX](http://midi.teragonaudio.com/tech/midispec/sysex.htm). Since wire messages are always in lower ASCII, you do not need to encode your wire message before sending it to AMY. 

Preface your wire message with AMY's SYSEX manufacturer code: `0x00 0x03 0x45`. 

For example, to send the wire message `v0f440l1` (sine wave, 440Hz, note on) to AMY over SYSEX, you'd send `0xF0 0x00 0x03 0x45 v 0 f 4 4 0 l 1 0xF7`. 


## Others

AMY does not act on MIDI realtime messages (`0xF8` Timing Clock, `0xFA` Start, `0xFB` Continue, `0xFC` Stop) and does not send MIDI clock: both were part of its sequencer, which now belongs to the program hosting AMY. Start, Continue and Stop are still passed to your `amy_external_midi_input_hook` like any other message, and all four reach `amy_external_midi_realtime_hook`, which is where a host's sequencer reads clock. A host that wants to send clock writes the bytes with `midi_out()`.

## Sending MIDI out

As well as responding to incoming MIDI, AMY can _send_ MIDI out. Set any oscillator's `wave` to `amy.AMY_MIDI` and it stops producing audio — instead, every note you play on that osc is emitted as a MIDI message out whatever MIDI interface you've configured (`amy_config.midi`, e.g. UART or USB gadget).

```python
amy.send(osc=0, wave=amy.AMY_MIDI)   # osc 0 is now a MIDI sender, not an audio oscillator
amy.send(osc=0, note=60, vel=1)      # -> MIDI note on:  channel 1, note 60, velocity 127
amy.send(osc=0, note=60, vel=0)      # -> MIDI note off (sent as a note on with velocity 0)
```

- Messages always go out on **MIDI channel 1** (status byte `0x90`).
- The event's `note` (`midi_note`) and `vel` become the MIDI note number and velocity. Velocity is scaled from AMY's `0.0`–`1.0` range to `0`–`127`. A note-off is sent as a note-on with velocity 0.
- Notes that AMY received over MIDI *in* are **not** echoed back out, so you won't create a feedback loop. Only notes you generate inside AMY are forwarded.

### Scheduling MIDI out

Because an `AMY_MIDI` osc emits MIDI in response to ordinary note events, you can schedule it like any other note and get MIDI output timed on AMY's sample clock:

```python
amy.send(osc=0, wave=amy.AMY_MIDI)                    # set up the MIDI sender once

# Four quarter notes at 120 bpm on MIDI channel 1, each held for an eighth note.
for beat in range(4):
    amy.send(osc=0, note=60, vel=1, time_delta=beat * 500)
    amy.send(osc=0, note=60, vel=0, time_delta=beat * 500 + 250)
```

See [Scheduling events ahead of time](synth.md#scheduling-events-ahead-of-time).
