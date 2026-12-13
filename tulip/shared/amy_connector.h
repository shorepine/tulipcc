//amy_connector.h
#ifndef AMYCONNECTOR_H
#define AMYCONNECTOR_H

#include "py/obj.h"


#define MAX_MIDI_BYTES_TO_PARSE 1024
#define MAX_MIDI_BYTES_PER_MESSAGE 3
#define MIDI_QUEUE_DEPTH 1024
#define MAX_SYSEX_BYTES (16384)
extern uint8_t * sysex_buffer;

// MIDI ports, as reported by tulip.midi_in(True) / tulip.sysex_in(True)
#define TULIP_MIDI_PORT_TRS 0    // TRS MIDI jack (on Desktop/Web: the host MIDI in)
#define TULIP_MIDI_PORT_USB 1    // USB host MIDI device (Tulip CC)
#define TULIP_MIDI_PORT_LOCAL 2  // tulip.midi_local()

void tulip_midi_set_thread_port(uint8_t port);
void tulip_midi_enqueue(uint8_t * data, uint16_t len, uint8_t is_sysex, uint8_t port, uint8_t run_mappings);
extern volatile bool tulip_usb_midi_to_synth;

// amy.message() in C -- builds a wire string from kwargs, or returns None
// to send the caller back to the Python original. Defined in amy_connector.c,
// exported as tulip.amy_message by modtulip.c.
MP_DECLARE_CONST_FUN_OBJ_KW(tulip_amy_message_obj);
#ifdef __EMSCRIPTEN__
void midi_out(uint8_t * bytes, uint16_t len) ;

void midi_local(uint8_t * bytes, uint16_t len);
#endif

#endif