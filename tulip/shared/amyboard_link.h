// amyboard_link.h
//
// The control link between an AMYboard (or Tulip) and the editor: what
// arrives as MIDI sysex with the Shore Pine id (F0 00 03 45 ...) and is not
// sound.  It was inside AMY; AMY now hands it over through its host hooks.
//
//   zB[mode]            reboot (0 bootloader, 1 normal)        pure C, no ack
//   zI                  ping, answered with an "OK" frame      pure C, no ack
//   zT<name>,<size>     start receiving a file; the sysex messages that
//                       follow are base64 chunks of it
//   zD[name]            dump AMY's state, or a file, as "0"/"C"/"E" frames
//   zP<python>          run Python
//   anything else       an AMY wire message
//
// Everything but zB and zI runs on the MicroPython thread, one message at a
// time, and is answered with an "AK" frame once it has been handled: the
// editor keeps one message in flight.  The bytes on the wire are unchanged.
#ifndef __AMYBOARD_LINK_H
#define __AMYBOARD_LINK_H

#include <stdbool.h>
#include <stdint.h>
#include "amy.h"

// What the link needs from the platform; any may be NULL.
typedef struct {
    void (*exec)(const char *code);                 // zP
    void (*reboot)(uint8_t mode);                   // zB
    void (*transfer_done)(const char *filename);    // a zT file has all arrived
    void (*sequencer_stop)(void);                   // held while a transfer or
    void (*sequencer_start)(void);                  //   dump runs
} amyboard_link_platform_t;

void amyboard_link_init(const amyboard_link_platform_t *platform);

// AMY's hooks.  The message and z-command hooks are chained by the caller
// with the sequencer's (amy_connector.c); the sysex hook is the link's alone.
bool amyboard_link_message_hook(char *message, bool from_sysex);
uint16_t amyboard_link_wire_command_hook(char *arg);
bool amyboard_link_sysex_hook(uint8_t *payload, uint16_t len, uint8_t port);

// The next sysex message waiting for the MicroPython thread, or NULL.  The
// string is the link's; it stays valid until the slot comes round again.
char *amyboard_link_next_sysex(void);
// Send the "AK" frame.
void amyboard_link_ack(void);
bool amyboard_link_receiving(void);

#endif
