//  tsequencer.h
//
// Tulip's and AMYboard's sequencer.  It was AMY's (amy/src/sequencer.c); AMY
// now only plays a message at the time it is given, and repeating patterns,
// tags, transport, MIDI clock sync and the Python tick callbacks live here.
//
// It reaches AMY through AMY's host hooks, set by tsequencer_install():
//   block start     the 48 PPQ tick clock, on AMY's sample clock
//   wire message    H<tick>[,<period>[,<tag>]]<message>   (ticks=)
//   z command       zY<0|1> transport, zC<0|1|2> MIDI clock sync, zB<bpm> tempo
//   reset           RESET_SEQUENCER clears every event
//   MIDI realtime   F8/FA/FC when following an external clock
// RESET_TIMEBASE zeroes the tick count.
//
// AMY has no tempo and no ticks: the tempo, the tick count and the PPQ are
// all ours.  amy.send(tempo=) reaches here as zB<bpm>.
//
// On the web AMY runs apart from MicroPython, as its own wasm in an
// AudioWorklet.  This file is compiled into BOTH there: into the audio wasm
// with TULIP_AUDIO_WASM (the event store and tick clock, no Python), and into
// MicroPython with AMY_IS_EXTERNAL (the Python callbacks, no AMY).  The audio
// wasm hands each tick to the page's amy_sequencer_js_hook, which calls
// tulip_amy_sequencer_hook in MicroPython.
#ifndef __TSEQUENCERH
#define __TSEQUENCERH

#define SEQUENCER_SLOTS 8
#define DEFER_SLOTS 32
#include <stdio.h>
#ifndef TULIP_AUDIO_WASM
#include "py/mphal.h"
#include "py/runtime.h"
#include "polyfills.h"
#endif
#ifndef AMY_IS_EXTERNAL
#include "amy.h"
#else
extern uint32_t sequencer_tick_count;
#endif
#define TSEQ_DEFAULT_BPM 108.0f
#ifndef AMY_SEQUENCER_PPQ
#define AMY_SEQUENCER_PPQ 48
#endif
#ifndef TULIP_AUDIO_WASM
extern uint32_t sequencer_period[SEQUENCER_SLOTS];
extern uint32_t sequencer_tick[SEQUENCER_SLOTS];

// 64-bit absolute deadline (get_time_ms()). This was uint32_t off the 32-bit
// tick, so a defer straddling the 49.7-day rollover either fired instantly or
// waited another 49.7 days.
extern int64_t defer_sysclock[DEFER_SLOTS];


void tsequencer_init();
// The Python side of a tick: deferred calls and tulip.seq_add_callback().
void tulip_amy_sequencer_hook(uint32_t tick_count);
#endif  // !TULIP_AUDIO_WASM

#ifdef TULIP_AUDIO_WASM
// AMY's web build calls these (AMY_WEB_CONFIG_HOOK, AMY_WEB_MAIN_LOOP_HOOK):
// the first on the config before amy_start(), the second from the browser's
// main thread, where the page's JS can be reached.
void tulip_audio_wasm_config(amy_config_t *config);
void tulip_audio_wasm_main_loop(void);
#endif

#ifndef AMY_IS_EXTERNAL
#define TSEQ_MIDI_PPQ 24  // MIDI clocks per quarter note
// How many tagged events the store holds (tags are 0..TSEQ_MAX_TAGS-1), as
// AMY's max_sequencer_tags was.  Untagged events have 256 slots more.
#define TSEQ_MAX_TAGS 256
// MIDI clock sync modes, for tseq_midi_sync() and zC.
#define AMY_MIDI_SYNC_OFF 0     // internal clock; realtime neither followed nor sent
#define AMY_MIDI_SYNC_FOLLOW 1  // follow incoming F8/FA/FC
#define AMY_MIDI_SYNC_SEND 2    // send F8/FA/FC: we are the clock master
// Point AMY's hooks at the sequencer.  Call on the config before amy_start().
void tsequencer_install(amy_config_t *config);
// AMY's message hook (takes 'H') and z-command hook (takes zY and zC), for
// the caller to chain with its own.
bool tseq_message_hook(char *message, bool from_sysex);
uint16_t tseq_wire_command_hook(char *arg);
uint32_t tseq_ticks(void);
// Store a wire message (no leading 'H').  With a tag, events ACCUMULATE on it;
// tick and period both 0 clears the tag.  Without one it cannot be addressed
// again.  A one-off (period 0) already due plays at once.  Copies wire.
uint8_t tseq_add_wire(uint32_t tick, uint32_t period, uint32_t tag, bool has_tag, const char *wire);
void tseq_clear_tag(uint32_t tag);
void tseq_reset(void);        // drop every event
void tseq_start(void);        // transport; also what MIDI Start does
void tseq_stop(void);
bool tseq_running(void);
// AMY_MIDI_SYNC_OFF, _FOLLOW (take F8/FA/FC from MIDI in) or _SEND (send them).
void tseq_midi_sync(uint8_t mode);
void tseq_set_tempo(float bpm);   // quarter notes a minute; what zB<bpm> sets
float tseq_tempo(void);
uint32_t tseq_count(void);    // events stored
void tseq_debug(void);
#endif

#endif
