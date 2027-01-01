// tsequencer.c -- Tulip's and AMYboard's sequencer.  See tsequencer.h.

#include "tsequencer.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifndef TULIP_AUDIO_WASM   // the Python side: not in the web's audio wasm

MP_REGISTER_ROOT_POINTER(mp_obj_t sequencer_callbacks[SEQUENCER_SLOTS]);
uint32_t sequencer_period[SEQUENCER_SLOTS];
uint32_t sequencer_tick[SEQUENCER_SLOTS];

MP_REGISTER_ROOT_POINTER(mp_obj_t defer_callbacks[DEFER_SLOTS]);
MP_REGISTER_ROOT_POINTER(mp_obj_t defer_args[DEFER_SLOTS]);
int64_t defer_sysclock[DEFER_SLOTS];

#ifdef AMY_IS_EXTERNAL
uint32_t sequencer_tick_count = 0;
#endif

// The Python side of a tick.  Called from the tick clock below, or on the web
// (AMY_IS_EXTERNAL) from the page's amy_sequencer_js_hook.
void tulip_amy_sequencer_hook(uint32_t tick_count) {
    #ifdef AMY_IS_EXTERNAL
        sequencer_tick_count = tick_count;
    #endif
    for(uint8_t i=0;i<DEFER_SLOTS;i++) {
        if(MP_STATE_PORT(defer_callbacks)[i] != NULL && get_time_ms() > defer_sysclock[i]) {
            //fprintf(stderr, "calling defer with sysclock %" PRId64 " and actual %" PRId64"\n", defer_sysclock[i], get_time_ms() );
            mp_sched_schedule(MP_STATE_PORT(defer_callbacks)[i], MP_STATE_PORT(defer_args)[i]);
            MP_STATE_PORT(defer_callbacks)[i] = NULL; defer_sysclock[i] = 0; MP_STATE_PORT(defer_args)[i] = NULL;
        }
    }

    for(uint8_t i=0;i<SEQUENCER_SLOTS;i++) {
        if(sequencer_period[i]!=0) {
            uint32_t offset = tick_count % sequencer_period[i];
            if(offset == sequencer_tick[i]) {
                mp_sched_schedule(MP_STATE_PORT(sequencer_callbacks)[i], mp_obj_new_int(tick_count));
            }
        }
    }
}


void tsequencer_init() {
    for(uint8_t i=0;i<SEQUENCER_SLOTS;i++) { MP_STATE_PORT(sequencer_callbacks)[i] = NULL; sequencer_period[i] = 0; sequencer_tick[i] = 0; }
    for(uint8_t i=0;i<DEFER_SLOTS;i++) { MP_STATE_PORT(defer_callbacks)[i] = NULL; defer_sysclock[i] = 0; }
}

#endif  // !TULIP_AUDIO_WASM

#ifndef AMY_IS_EXTERNAL

// ---------------------------------------------------------------------------
// The event store.  This is AMY's, moved: the comments that explain why it is
// shaped this way came with it.
//
// Sequenced events are stored as the raw wire-message string plus the
// scheduling metadata needed to play it back.  The string is only parsed when
// the entry comes due.
typedef struct {
    char *wire;    // Stored wire message; NULL means the slot is free.
    uint32_t tick;
    uint32_t period;
    // The tag this entry answers to.  Events on a tag CUMULATE, so one tag can
    // own any number of slots.  Anonymous entries carry their own slot index
    // here: that keeps them sorting after every user tag (they live past
    // max_sequences) and, since tseq_add_wire() bounds-checks user tags below
    // max_sequences, no user tag can ever name one.
    uint32_t tag;
    // Next OCCUPIED slot, or -1 for the end.  Only meaningful while this entry
    // has a wire -- `wire != NULL` is what "in the list" means.
    int32_t next_active;
} tseq_event_t;

// A fixed pool of event slots.  Slots [0, max_sequences) hold TAGGED events
// and slots past that hold anonymous ones.
static tseq_event_t *sequences = NULL;
// Size of the tagged region, and the exclusive upper bound on a user tag.
static int32_t max_sequences = 0;
// Head of the list of occupied slots, ascending by tag; -1 when empty.  The
// tick costs what is scheduled now, not the size of the table.
static int32_t first_active = -1;
// Lowest tagged slot that may be free.
static int32_t free_hint = 0;
// Anonymous (no-tag) entries, allocated round-robin; a new one silently
// evicts the oldest once the pool wraps around.
#define TSEQ_ANON_SLOTS 256
static int32_t anon_cursor = 0;

static volatile uint32_t tick_count = 0;
static uint64_t next_tick_us = 0;
static uint64_t last_now_us = 0;
static volatile bool seq_running = true;
static volatile bool external_clock = false;
static volatile uint8_t sync_mode = AMY_MIDI_SYNC_OFF;
static uint8_t clock_out_phase = 0;
static bool amy_sequencer_parked = false;
// Firing a stored message parses it, and parsing (e.g. a patch load) can call
// amy_execute_deltas(), which calls back into the block-start hook.  This
// flag makes those nested calls no-ops so a tick is never processed twice.
static volatile bool wire_firing = false;

uint32_t tseq_ticks(void) { return tick_count; }
bool tseq_running(void) { return seq_running; }

static void tseq_alloc(uint32_t max_tags, uint32_t caps) {
    if (sequences != NULL) return;
    max_sequences = (int32_t)max_tags;
    int32_t total_slots = max_sequences + TSEQ_ANON_SLOTS;
    sequences = (tseq_event_t *)malloc_caps(total_slots * sizeof(tseq_event_t), caps);
    if (sequences == NULL) { max_sequences = 0; return; }
    for (int32_t i = 0; i < total_slots; ++i) {
        sequences[i].wire = NULL;
        sequences[i].tick = 0;
        sequences[i].period = 0;
        sequences[i].tag = 0;
        sequences[i].next_active = -1;
    }
    first_active = -1;
    free_hint = 0;
    anon_cursor = 0;
}

uint32_t tseq_count(void) {
    uint32_t n = 0;
    if (sequences == NULL) return 0;
    amy_grab_lock();
    for (int32_t t = first_active; t != -1; t = sequences[t].next_active) ++n;
    amy_release_lock();
    return n;
}

void tseq_debug(void) {
    if (sequences == NULL) return;
    fprintf(stderr, "sequencer: max_sequences %" PRIi32 " active %" PRIu32 " tick %" PRIu32 " %s\n",
            max_sequences, tseq_count(), (uint32_t)tick_count, seq_running ? "running" : "stopped");
    for (int32_t slot = first_active; slot != -1; slot = sequences[slot].next_active) {
        if (sequences[slot].wire) {
            fprintf(stderr, "sequence slot %" PRIi32 " tag %" PRIu32 "%s tick %" PRIu32 " period %" PRIu32 " wire \"%s\"\n",
                    slot, sequences[slot].tag, slot >= max_sequences ? " (anon)" : "",
                    sequences[slot].tick, sequences[slot].period, sequences[slot].wire);
        }
    }
}

/* The occupied slots, threaded through the table as a list ASCENDING BY TAG.
 *
 * Sorted by tag because two sequences that hit on the same tick play in the
 * order they are visited, so the order decides which one wins if they touch
 * the same parameter.  A new entry is spliced in AFTER every entry with the
 * same tag, so events cumulated onto one tag fire in the order they were
 * added, and tseq_clear_tag() finds a tag's events as one adjacent run.
 *
 * Link mutations happen only under the amy lock.  The tick WALK runs without
 * it, which is safe because the links are INDICES INTO A FIXED ARRAY, not
 * pointers, and every mutation publishes with a single store. */
static void active_link(int32_t slot)
{
    uint32_t tag = sequences[slot].tag;
    int32_t *prev = &first_active;
    while (*prev != -1 && sequences[*prev].tag <= tag)
        prev = &sequences[*prev].next_active;
    sequences[slot].next_active = *prev;
    *prev = slot;
}

static void active_unlink(int32_t slot)
{
    int32_t *prev = &first_active;
    while (*prev != -1 && *prev != slot)
        prev = &sequences[*prev].next_active;
    if (*prev == slot)
        *prev = sequences[slot].next_active;
}

static void slot_freed(int32_t slot)
{
    if (slot < free_hint) free_hint = slot;
}

// Empty a slot that is already out of the walk.  Caller holds the amy lock.
static void slot_empty(int32_t slot)
{
    if (sequences[slot].wire) free(sequences[slot].wire);
    sequences[slot].wire = NULL;
    sequences[slot].tick = 0;
    sequences[slot].period = 0;
    slot_freed(slot);
}

static void slot_release(int32_t slot)
{
    active_unlink(slot);
    slot_empty(slot);
}

// Lowest free slot in the tagged region, or -1 if the pool is full.  Lowest
// rather than round-robin so "clear the tag, re-add the pattern" lands on the
// same slots every time.  Caller holds the amy lock.
static int32_t alloc_tagged_slot(void)
{
    for (int32_t slot = free_hint; slot < max_sequences; ++slot) {
        if (sequences[slot].wire == NULL) {
            free_hint = slot + 1;
            return slot;
        }
    }
    free_hint = max_sequences;
    return -1;
}

void tseq_reset(void) {
    if (sequences == NULL) return;
    amy_grab_lock();
    for (int32_t i = 0; i < max_sequences + TSEQ_ANON_SLOTS; ++i) {
        if (sequences[i].wire) {
            free(sequences[i].wire);
            sequences[i].wire = NULL;
            sequences[i].tick = 0;
            sequences[i].period = 0;
            sequences[i].tag = 0;
        }
        sequences[i].next_active = -1;
    }
    first_active = -1;
    free_hint = 0;
    amy_release_lock();
}

void tseq_clear_tag(uint32_t tag)
{
    if (sequences == NULL) return;
    if (tag >= (uint32_t)max_sequences) {
        fprintf(stderr, "sequencer clear tag %" PRIu32 " is greater than or eq max_sequences %" PRIi32 "\n",
                tag, max_sequences);
        return;
    }
    amy_grab_lock();
    int32_t *prev = &first_active;
    while (*prev != -1 && sequences[*prev].tag < tag)
        prev = &sequences[*prev].next_active;
    while (*prev != -1 && sequences[*prev].tag == tag) {
        int32_t slot = *prev;
        *prev = sequences[slot].next_active;
        slot_empty(slot);
    }
    amy_release_lock();
}

uint8_t tseq_add_wire(uint32_t tick, uint32_t period, uint32_t tag, bool has_tag, const char *wire_in) {
    if (sequences == NULL) return 0;
    if (has_tag) {
        if (tag >= (uint32_t)max_sequences) {
            fprintf(stderr, "sequencer tag %" PRIu32 " (with tick %" PRIu32 ", period %" PRIu32 ") is greater than or eq max_sequences %" PRIi32 "\n",
                    tag, tick, period, max_sequences);
            return 0;
        }
        if (tick == 0 && period == 0) {  // Non-schedulable event: clear the tag.
            tseq_clear_tag(tag);
            return 0;
        }
    } else if (tick == 0 && period == 0) {
        return 0;   // nothing to cancel and nothing to schedule
    }
    if (wire_in == NULL) return 0;
    size_t len = strlen(wire_in);
    char *wire = (char *)malloc_caps(len + 1, amy_global.config.ram_caps_events);
    if (wire == NULL) { amy_oom("sequencer add"); return 0; }
    memcpy(wire, wire_in, len + 1);
    if (period == 0 && tick <= tick_count) {
        // A one-off that is already due or overdue.  Play it NOW rather than
        // dropping it: a caller that reads the tick clock and schedules
        // relative to it always runs a little after the tick it read (every
        // Python path arrives via a deferred callback).  Dropping made that
        // lost race silent -- it is what made the Tulip arpeggiator play
        // nothing at all.  Played outside the lock: amy_play_message()
        // re-enters the parser, which can land back in this function.
        amy_play_message(wire);
        free(wire);
        return 1;
    }
    amy_grab_lock();
    int32_t slot;
    if (has_tag) {
        slot = alloc_tagged_slot();
        if (slot < 0) {
            amy_release_lock();
            fprintf(stderr, "sequencer full (%" PRIi32 " events), dropping tag %" PRIu32 "\n",
                    max_sequences, tag);
            free(wire);
            return 0;
        }
    } else {
        slot = max_sequences + anon_cursor;
        anon_cursor = (anon_cursor + 1) % TSEQ_ANON_SLOTS;
        slot_release(slot);     // round-robin: evict the oldest
        tag = (uint32_t)slot;   // sorts after every user tag
    }
    sequences[slot].tick = tick;
    sequences[slot].period = period;
    sequences[slot].tag = tag;
    sequences[slot].wire = wire;
    active_link(slot);
    amy_release_lock();
    return 1;
}

// Whether `slot` fires on this tick; *one_shot says whether firing empties it.
static bool slot_due(int32_t slot, bool *one_shot)
{
    uint32_t period = sequences[slot].period;
    if (period != 0) {
        *one_shot = false;
        return tick_count % period == sequences[slot].tick;
    }
    // Absolute tick.  <= rather than ==: the walk runs without the lock, and a
    // stale link can make it skip an entry for a single tick; <= lets it fire
    // on the next one instead of sitting there forever.
    *one_shot = true;
    return sequences[slot].tick <= tick_count;
}

// ---------------------------------------------------------------------------
// MIDI clock out, when we are the clock master (AMY_MIDI_SYNC_SEND): Timing
// Clock (F8) at 24 PPQ, Start (FA) and Stop (FC) with the transport.

#ifdef __EMSCRIPTEN__
// The tick clock runs in the AudioWorklet's thread, and midi_out() can only
// reach the page's MIDI output from the browser's main thread.  Queue the
// bytes here; tulip_audio_wasm_main_loop() sends them.
#define CLOCK_OUT_QUEUE_LEN 64
static volatile uint8_t clock_out_queue[CLOCK_OUT_QUEUE_LEN];
static volatile uint8_t clock_out_write = 0;
static volatile uint8_t clock_out_read = 0;

static void realtime_out(uint8_t byte) {
    uint8_t next = (clock_out_write + 1) % CLOCK_OUT_QUEUE_LEN;
    if (next == clock_out_read) return;   // full: drop rather than block audio
    clock_out_queue[clock_out_write] = byte;
    clock_out_write = next;
}
#else
static void realtime_out(uint8_t byte) {
    midi_out(&byte, 1);
}
#endif

static bool clock_out_enabled(void) { return sync_mode == AMY_MIDI_SYNC_SEND; }

static void clock_out_tick(void) {
    if (!clock_out_enabled()) return;
    if (clock_out_phase == 0) realtime_out(0xF8);
    clock_out_phase = (clock_out_phase + 1) % (AMY_SEQUENCER_PPQ / TSEQ_MIDI_PPQ);
}

// ---------------------------------------------------------------------------
// The tick.

static void process_tick(void) {
    tick_count++;
    // amy.sequencer_ticks() and the JS amy_c_api read AMY's count: keep it ours.
    amy_global.sequencer_tick_count = tick_count;
    clock_out_tick();
    bool was_firing = wire_firing;
    wire_firing = true;
    // `steps` bounds the walk at one full table: the list is sorted by tag,
    // not slot index, so a torn read during a concurrent splice could in
    // principle close a cycle.
    int32_t steps = max_sequences + TSEQ_ANON_SLOTS;
    int32_t slot = first_active;
    while (slot != -1 && steps-- > 0) {
        // Read the link BEFORE anything below can unlink this entry.
        int32_t next = sequences[slot].next_active;
        bool delete;
        if (sequences[slot].wire != NULL && slot_due(slot, &delete)) {
            // Take the message out (one-shot) or a copy of it (repeating)
            // under the lock, and ask again whether it is due: a clear and
            // re-add can refill this slot between the unlocked test and here.
            char *wire = NULL;
            amy_grab_lock();
            if (sequences[slot].wire != NULL && slot_due(slot, &delete)) {
                if (delete) {
                    wire = sequences[slot].wire;
                    sequences[slot].wire = NULL;
                    sequences[slot].tick = 0;
                    sequences[slot].period = 0;
                    active_unlink(slot);
                    slot_freed(slot);
                } else {
                    size_t len = strlen(sequences[slot].wire);
                    wire = (char *)malloc_caps(len + 1, amy_global.config.ram_caps_events);
                    if (wire != NULL) memcpy(wire, sequences[slot].wire, len + 1);
                    else amy_oom("sequencer fire");
                }
            }
            amy_release_lock();
            if (wire != NULL) {
                // Parse and play now; the deltas play back within this block.
                amy_play_message(wire);
                free(wire);
            }
        }
        slot = next;
    }
    wire_firing = was_firing;
#ifndef TULIP_AUDIO_WASM
    tulip_amy_sequencer_hook(tick_count);
#endif
    // (In the audio wasm the Python side is in another wasm; the main thread
    // replays the ticks to the page: tulip_audio_wasm_main_loop().)
}

static uint64_t now_us(void) { return amy_sysclock64() * 1000ULL; }

// The block-start hook's sample time on the same clock: whole ms, as
// amy_sysclock64() counts them, in us.
static uint64_t samples_to_us(uint64_t samples) {
    return samples * 1000ULL / AMY_SAMPLE_RATE * 1000ULL;
}

void tseq_start(void) {
    // MIDI "Start" restarts the count when following an external clock; on
    // the internal clock the count carries on.
    if (external_clock) {
        tick_count = 0;
        amy_global.sequencer_tick_count = 0;
    }
    // No burst of the ticks that elapsed while stopped.
    next_tick_us = now_us();
    seq_running = true;
    if (clock_out_enabled()) {
        clock_out_phase = 0;   // the first clock after Start is the downbeat
        realtime_out(0xFA);
    }
}

void tseq_stop(void) {
    seq_running = false;
    if (clock_out_enabled()) realtime_out(0xFC);
}

void tseq_midi_sync(uint8_t mode) {
    if (mode > AMY_MIDI_SYNC_SEND) mode = AMY_MIDI_SYNC_OFF;
    sync_mode = mode;
    clock_out_phase = 0;
    if (mode != AMY_MIDI_SYNC_FOLLOW) {
        // Hand back to the internal timer.  Without this the external-clock
        // latch would leave the sequencer dead once the external clock stops.
        external_clock = false;
        seq_running = true;
        next_tick_us = now_us();
    }
}

// AMY's block-start hook: once per block on the render thread.  Ticks are
// decided against AMY's sample clock, so the sequencer advances on AMY time
// in any rendering context.
static void tseq_block_start(uint64_t sample_time) {
    if (sequences == NULL) return;
    if (!amy_sequencer_parked) {
        // AMY still has a sequencer of its own.  Nothing schedules on it any
        // more; stop it so the two do not both count amy's tick.
        extern void sequencer_midi_stop(void);
        sequencer_midi_stop();
        amy_sequencer_parked = true;
    }
    uint64_t now = samples_to_us(sample_time);
    if (now < last_now_us) {
        // AMY's clock went back: RESET_TIMEBASE.  The count restarts with it.
        tick_count = 0;
        next_tick_us = now;
    }
    last_now_us = now;
    amy_global.sequencer_tick_count = tick_count;
    if (external_clock) return;
    if (wire_firing) return;
    // As clock master, realtime clock keeps flowing while the transport is
    // stopped so slaves stay tempo-locked.
    if (!seq_running && !clock_out_enabled()) return;
    // More than a second behind (stopped and restarted, a long stall): skip
    // ahead instead of playing hundreds of backed-up ticks at once.
    if (now > next_tick_us + 1000000ULL) next_tick_us = now;
    uint32_t us_per_tick = amy_global.us_per_tick;   // AMY's global tempo
    if (us_per_tick < 50) us_per_tick = 50;
    while (now >= next_tick_us) {
        if (seq_running) process_tick();
        else clock_out_tick();
        next_tick_us += (uint64_t)us_per_tick;
    }
}

// AMY's MIDI realtime hook: every F8/FA/FB/FC that arrives.
static void tseq_midi_realtime(uint8_t byte, uint8_t port) {
    (void)port;
    if (sync_mode != AMY_MIDI_SYNC_FOLLOW) return;
    if (byte == 0xFA) tseq_start();
    else if (byte == 0xFC) tseq_stop();
    else if (byte == 0xF8) {
        external_clock = true;
        if (!seq_running || sequences == NULL) return;
        for (uint8_t i = 0; i < AMY_SEQUENCER_PPQ / TSEQ_MIDI_PPQ; ++i) process_tick();
    }
}

// AMY's message hook: H<tick>[,<period>[,<tag>]] and then the message to
// store, claimed only as the first command of a message.
bool tseq_message_hook(char *message, bool from_sysex) {
    (void)from_sysex;
    if (message[0] != 'H') return false;
    uint32_t v[3] = {0, 0, 0};
    int n = 0;
    char *p = message + 1;
    while (n < 3) {
        /* An empty field is 0: ticks=",,5" is the tag-clear form. */
        v[n++] = isdigit((unsigned char)*p) ? (uint32_t)strtoul(p, &p, 10) : 0;
        if (*p != ',') break;
        ++p;
    }
    while (*p != '\0' && !isalpha((unsigned char)*p)) ++p;   // to the payload
    // A tag is only "given" if all 3 values were present.
    tseq_add_wire(v[0], v[1], v[2], n >= 3, p);
    return true;
}

// AMY's z-command hook: zY<0|1> transport, zC<mode> MIDI clock sync.
uint16_t tseq_wire_command_hook(char *arg) {
    if (arg[0] != 'Y' && arg[0] != 'C') return 0;
    char *end = arg + 1;
    long v = strtol(arg + 1, &end, 10);
    if (arg[0] == 'Y') {
        if (v) tseq_start();
        else tseq_stop();
    } else {
        tseq_midi_sync((uint8_t)v);
    }
    return (uint16_t)(end - arg);
}

static void tseq_reset_hook(uint32_t flags) {
    if (flags & RESET_SEQUENCER) tseq_reset();
}

void tsequencer_install(amy_config_t *config) {
    tseq_alloc(config->max_sequencer_tags, config->ram_caps_synth);
    seq_running = true;
    external_clock = false;
    sync_mode = AMY_MIDI_SYNC_OFF;
    wire_firing = false;
    amy_sequencer_parked = false;
    tick_count = 0;
    next_tick_us = 0;
    last_now_us = 0;
    config->amy_external_block_start_hook = tseq_block_start;
    // The message and z-command hooks are shared with the editor link, so
    // the caller chains them: tulip_message_hook() in amy_connector.c.
    config->amy_external_reset_hook = tseq_reset_hook;
    config->amy_external_midi_realtime_hook = tseq_midi_realtime;
}

#ifdef TULIP_AUDIO_WASM
// The web's audio wasm has only the sequencer to install: the editor's link
// talks to a real board over MIDI, never to the AMY in the page.
void tulip_audio_wasm_config(amy_config_t *config) {
    tsequencer_install(config);
    config->amy_external_message_hook = tseq_message_hook;
    config->amy_external_wire_command_hook = tseq_wire_command_hook;
}

// From the browser's main thread: replay the ticks counted since the last
// call to the page's amy_sequencer_js_hook, and send queued MIDI clock.
void tulip_audio_wasm_main_loop(void) {
    static uint32_t last_reported_tick = 0;
    uint32_t tick = tick_count;
    if (tick < last_reported_tick) last_reported_tick = tick;   // the count was reset
    // More than a second behind (the page was in the background and this loop
    // paused): skip ahead rather than fire a burst of stale ticks.
    if (amy_global.us_per_tick > 0) {
        uint32_t ticks_per_sec = 1000000 / amy_global.us_per_tick;
        if (tick - last_reported_tick > ticks_per_sec) last_reported_tick = tick - ticks_per_sec;
    }
    while (last_reported_tick < tick) {
        ++last_reported_tick;
        EM_ASM({
            if (typeof amy_sequencer_js_hook === 'function') {
                amy_sequencer_js_hook($0);
            }
        }, last_reported_tick);
    }
    while (clock_out_read != clock_out_write) {
        uint8_t byte = clock_out_queue[clock_out_read];
        clock_out_read = (clock_out_read + 1) % CLOCK_OUT_QUEUE_LEN;
        midi_out(&byte, 1);
    }
}
#endif

#endif  // !AMY_IS_EXTERNAL
