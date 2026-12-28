//  tsequencer.h
//
// Tulip's and AMYboard's sequencer.  It was AMY's (amy/src/sequencer.c); AMY
// now only plays a message at the time it is given, and repeating patterns,
// tags, transport, MIDI clock sync and the Python tick callbacks live here.
//
// It reaches AMY through AMY's host hooks, set by tsequencer_install():
//   block start     the 48 PPQ tick clock, on AMY's sample clock
//   wire message    H<tick>[,<period>[,<tag>]]<message>   (ticks=)
//   z command       zY<0|1> transport, zC<0|1|2> MIDI clock sync
//   reset           RESET_SEQUENCER clears every event
//   MIDI realtime   F8/FA/FC when following an external clock
// RESET_TIMEBASE zeroes the tick count, and the tempo is AMY's global one.
//
// (Not sequencer.h: AMY still has a header of that name on the include path.)
#ifndef __TSEQUENCERH
#define __TSEQUENCERH

#define SEQUENCER_SLOTS 8
#define DEFER_SLOTS 32
#include "py/mphal.h"
#include "py/runtime.h"
#include <stdio.h>
#include "polyfills.h"
#ifndef AMY_IS_EXTERNAL
#include "amy.h"
#else
extern uint32_t sequencer_tick_count;
#define AMY_SEQUENCER_PPQ 48
#endif
extern uint32_t sequencer_period[SEQUENCER_SLOTS];
extern uint32_t sequencer_tick[SEQUENCER_SLOTS];

// 64-bit absolute deadline (get_time_ms()). This was uint32_t off the 32-bit
// tick, so a defer straddling the 49.7-day rollover either fired instantly or
// waited another 49.7 days.
extern int64_t defer_sysclock[DEFER_SLOTS];


void tsequencer_init();
// The Python side of a tick: deferred calls and tulip.seq_add_callback().
void tulip_amy_sequencer_hook(uint32_t tick_count);

#ifndef AMY_IS_EXTERNAL
#define TSEQ_MIDI_PPQ 24  // MIDI clocks per quarter note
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
uint32_t tseq_count(void);    // events stored
void tseq_debug(void);
#endif

#endif
