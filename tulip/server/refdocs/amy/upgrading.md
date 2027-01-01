# Upgrading between versions of AMY

Here we will post breaking APIs between releases of AMY and tips on porting.


## File transfer, samples over the wire and AMYboard control have left AMY

AMY does synthesis, effects, MIDI, CV and its sequencer. Things that only a particular host needs have moved out to that host (Tulip and AMYboard keep all of them, in their own firmware; the bytes on the wire to an AMYboard are the same):

| Gone from AMY | What to use |
| --- | --- |
| Samples over the wire: `z<preset>,<frames>,...` followed by base64 chunks | `amy.load_sample()` and `amy.load_sample_bytes()` still work where Python is linked to AMY. From C, `amy_pcm_alloc()` and `amy_pcm_write()`. For an AMY at the far end of a link, `disk_sample` |
| File transfer: `amy.transfer_file()` (`zT`), `amy_external_file_transfer_done_hook` | A host's own, taken in `amy_external_wire_command_hook` and `amy_external_message_hook` |
| Device control: `zD` (dump over sysex), `zP` (exec), `zB` (reboot), `zI` (ping), `amy_external_exec_hook`, `amy_external_reboot_hook` | A host's own, taken in `amy_external_sysex_hook` |

If you embed AMY in C:

- Removed from `amy_config_t`: `amy_external_file_transfer_done_hook`, `amy_external_exec_hook`, `amy_external_reboot_hook`.
- `pcm_load_file()` takes its arguments directly: `pcm_load_file(preset, filename, midinote)`, and `zF` (`disk_sample`) reads the file on the thread that parses the message. A host whose file system belongs to another thread takes `zF` in its wire command hook.
- A sysex carrying a wire message is played on the thread that reads MIDI, unless you take it in `amy_external_sysex_hook`.
- `z<preset>,0` still unloads a sample; the Python keyword for it is `unload_sample` (it was `load_sample`).
- New hooks let a host add what was removed, or take over the sequencer: `amy_external_message_hook`, `amy_external_wire_command_hook`, `amy_external_block_start_hook`, `amy_external_sysex_hook`, `amy_external_midi_realtime_hook`, `amy_external_reset_hook`. See [api.md](api.md).
- From Python, a host teaches `amy.send()` its own wire codes with `amy.add_wire_codes([('transfer_file', 'zTL')])`.

The sequencer (`ticks=`, `tempo`, `sequencer_run`, `external_midi_sync`) is unchanged.

## 1.0.X -> 1.1.X

This is a big change that moves a lot of stuff you used to have to do yourself into AMY itself -- voice and synth handling, note stealing, MIDI, I2S, sequencer.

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


