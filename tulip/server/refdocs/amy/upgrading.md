# Upgrading between versions of AMY

Here we will post breaking APIs between releases of AMY and tips on porting.


## 1.2.X -> 1.3.0

AMY 1.3.0 is smaller. It does synthesis, effects, MIDI and CV, and it plays an event at a time you name. Three things that had grown inside it have moved out to the programs that host AMY (Tulip and AMYboard keep all of them, in their own code):

| Gone from AMY | What to use |
| --- | --- |
| The sequencer: `ticks=` (wire `H`), tags, repeating patterns, `sequencer_run` (`zY`), `amy.sequencer_ticks()`, `amy_external_sequencer_hook`, `max_sequencer_tags` | `time=` and `time_delta=`, below. Keep the pattern in your own code and schedule a little ahead |
| `tempo` (wire `j`), and `fit` in ticks | `fit` in milliseconds; keep the tempo in your own code |
| `amy.ticks_ms()` | `amy.time_ms()`, the same millisecond clock |
| MIDI clock sync: `external_midi_sync` (`zC`), `amy_external_midi_sync()`, MIDI clock out | `amy_external_midi_realtime_hook` to read clock, `midi_out()` to send it |
| Samples over the wire: `z<preset>,<frames>,...` followed by base64 chunks | `amy.load_sample()` still works where Python is linked to AMY. From C, `amy_pcm_alloc()` and `amy_pcm_write()`. For an AMY at the far end of a link, `disk_sample` |
| File transfer and device control: `transfer_file` (`zT`), `zD`, `zP`, `zB`, `zI`, and the hooks `amy_external_file_transfer_done_hook`, `amy_external_exec_hook`, `amy_external_reboot_hook` | These are AMYboard's, and live in its firmware now. The bytes on the wire to an AMYboard are the same |

### If you used AMY's sequencer

One-off events move straight across. Times are milliseconds now, not ticks:

```python
# before
amy.send(osc=0, note=50, vel=1, ticks=amy.sequencer_ticks() + 96)
# after: absolute, on AMY's clock...
amy.send(osc=0, note=50, vel=1, time=amy.time_ms() + 1000)
# ...or relative
amy.send(osc=0, note=50, vel=1, time_delta=1000)
```

`time_delta` also gives you something `ticks` never did: a note-off sent along with its note-on (`amy.send(..., vel=0, time_delta=300)`), which nothing you do afterwards can lose.

Repeating events (`ticks="tick,period,tag"`) have no replacement inside AMY. Keep the pattern yourself and, a few times a second, schedule whatever falls in the next few hundred milliseconds with `time=`. Because the events carry AMY's own sample-clock times, the result is as tight as the old sequencer was, however uneven your loop is. [`examples/BillieJeanScheduled`](https://github.com/shorepine/amy/blob/main/examples/BillieJeanScheduled/BillieJeanScheduled.ino) does this in C and the [gamma9001 drum machine](https://github.com/shorepine/amy/blob/main/docs/gamma9001/app.js) does it in JavaScript. `amy.send(reset=amy.RESET_EVENTS)` cancels everything waiting.

A message that starts with `H` is now dropped with a warning (once), unless a host has taken it in `amy_external_message_hook`.

`tempo` (wire `j`) is gone as well, and with it the last thing in AMY measured in ticks: PCM `fit` is now a length in milliseconds. Where you sent `fit=96` at 120 BPM (96 ticks, two beats), send `fit=1000`. In general `fit_ms = fit_ticks * 60000 / (bpm * 48)`. A `fit` note no longer follows a tempo change while it sounds; it keeps the length it started with.

`amy.time_ms()` is now `amy.time_ms()`. It was always a millisecond clock and never counted ticks.

### If you embed AMY in C

- Removed from `amy_config_t`: `max_sequencer_tags`, `amy_external_sequencer_hook`, `amy_external_file_transfer_done_hook`, `amy_external_exec_hook`, `amy_external_reboot_hook`. Removed from `amy_event`: `ticks[]`.
- `src/sequencer.c` is gone: take it out of your build's source list.
- `pcm_load_file()` takes its arguments directly: `pcm_load_file(preset, filename, midinote)`.
- A sysex carrying a wire message is played on the thread that reads MIDI, unless you take it in `amy_external_sysex_hook`.
- New hooks let a host add what was removed, or anything else: `amy_external_message_hook`, `amy_external_wire_command_hook`, `amy_external_block_start_hook`, `amy_external_sysex_hook`, `amy_external_midi_realtime_hook`, `amy_external_reset_hook`. See [api.md](api.md). `block_start` is where a sequencer ticks; count on `amy_sysclock64()` and play entries with `amy_play_message()`.
- From Python, a host that keeps wire codes of its own teaches them to `amy.send()` with `amy.add_wire_codes([('ticks', 'HL')], leading=True)`.

## 1.0.X -> 1.1.X

This is a big change that moves a lot of stuff you used to have to do yourself into AMY itself -- voice and synth handling, note stealing, MIDI, I2S. (It also brought a sequencer, which left again in 1.3.0.)

V1.1.0 is not backwards compatible with V1.0.3 Arduino scripts.  We updated because we believe we have substantially improved the functionality under Arduino.  In particular, we incorporated MIDI and I2S within AMY for common MCU boards.  See the new [`AMY_MIDI_Synth.ino`](https://github.com/shorepine/amy/blob/main/examples/AMY_MIDI_Synth/AMY_MIDI_Synth.ino).

To migrate your old AMY scripts:

* There's no ``amy`` object.   Instead, the API consists of a bunch of functions with ``amy_`` (underscore) prefix (defined in [`api.c`](https://github.com/shorepine/amy/blob/main/src/api.c)).
* There's a new `amy_config` structure that you use to set startup options.  You initialize it as, e.g.:
```c
  amy_config_t amy_config = amy_default_config();
  amy_config.features.chorus = 0;  // etc, as desired.
  amy_config.features.default_synths = 0;
  // If you want MIDI over UART (5-pin or 3-pin serial MIDI)
  amy_config.midi = AMY_MIDI_IS_UART;
  // Pins for i2s board
  amy_config.i2s_bclk = 8;
  amy_config.i2s_lrc = 9;
  amy_config.i2s_dout = 10;
  ...
  amy_start(amy_config);  // instead of amy.begin()
  amy_live_start();  // performs I2S initialization
```
.. and (subject to several caveats and using supported hardware) MIDI input and I2S output will work.
* `amy_add_event()` now takes a pointer to an event instead of the structure itself:
```c
  amy_event e = amy_default_event();
  e.osc = 0;
  e.wave = SINE;
  e.freq_coefs[COEF_CONST] = 440;
  e.velocity = 1;
  amy_add_event(&e);  // instead of amy.add_event(e)
```
* The main loop is intended to be very simple:
```c
void loop() {
  amy_update(); 
}
```
But if you want to continue handling I2S and MIDI yourself, you can instead do something like:
```c
I2S i2s(OUTPUT);
void setup() {
  amy_config_t amy_config = amy_default_config();
  amy_config.features.default_synths = 0;
  amy_start(amy_config); 
  ...
  // Do your own i2s config
  i2s.begin(AMY_SAMPLE_RATE);
}
void loop() {
  int16_t * samples = amy_simple_fill_buffer();
  for(int i = 0; i < AMY_BLOCK_SIZE; i++) {
    // AMY always renders in stereo.
    i2s.write16(samples[2 * i], samples[2 * i + 1]);
  }
}
```

`patches_store_patch()` doesn't fit so well into our current API, and we're trying to make the use of wire string constants more of an exceptional case - you can do a similar thing by issuing a number of events with the `patch_number` set.  However, you can still use `patches_store_patch()`, it's just that the syntax has changed - rather than having the patch number as a prefix to the string, it's provided in an event structure.  So,
```c
    amy_event e = amy_default_event();
    e.patch_number = 1024;
    patches_store_patch(&e, "v0w7f0");  // Or whatever the wire string defining your patch is.
```


