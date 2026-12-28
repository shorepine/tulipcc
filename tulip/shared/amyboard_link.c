// amyboard_link.c -- the editor's control link.  See amyboard_link.h.

#include "amyboard_link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(TULIP) || defined(AMYBOARD)
#include "py/runtime.h"
extern const mp_obj_fun_builtin_var_t tulip_amy_send_sysex_obj;
#define LINK_HAS_MP_RING 1
#endif

#define LINK_MAX_FILENAME 256

// AMY's replayable state as newline-separated wire commands; caller frees.
char *amy_dump_state_to_string(int *out_len);

static amyboard_link_platform_t platform;

void amyboard_link_init(const amyboard_link_platform_t *p) {
    if (p != NULL) platform = *p;
    else memset(&platform, 0, sizeof(platform));
}

static void seq_hold(void)    { if (platform.sequencer_stop) platform.sequencer_stop(); }
static void seq_release(void) { if (platform.sequencer_start) platform.sequencer_start(); }

static void send_frame2(char a, char b) {
    uint8_t frame[] = { 0xF0, 0x00, 0x03, 0x45, (uint8_t)a, (uint8_t)b, 0xF7 };
    midi_out(frame, sizeof(frame));
}

void amyboard_link_ack(void) { send_frame2('A', 'K'); }

// ---------------------------------------------------------------- base64

static const char b64_chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Encodes len bytes into out (which needs 4*((len+2)/3) + 1); returns the
// number of characters written, not counting the NUL.
static int b64_encode_into(const uint8_t *src, int len, char *out) {
    int o = 0;
    for (int i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)src[i] << 16;
        if (i + 1 < len) v |= (uint32_t)src[i + 1] << 8;
        if (i + 2 < len) v |= src[i + 2];
        out[o++] = b64_chars[(v >> 18) & 63];
        out[o++] = b64_chars[(v >> 12) & 63];
        out[o++] = (i + 1 < len) ? b64_chars[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < len) ? b64_chars[v & 63] : '=';
    }
    out[o] = '\0';
    return o;
}

static int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Decodes in place: the decoded bytes are never longer than the text.
// Stops at '=' or the first character that is not base64.  Returns the
// number of bytes.
static uint32_t b64_decode_in_place(char *text) {
    uint8_t *out = (uint8_t *)text;
    uint32_t o = 0, acc = 0;
    int bits = 0;
    for (char *p = text; *p; ++p) {
        int v = b64_value(*p);
        if (v < 0) break;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (uint8_t)(acc >> bits);
        }
    }
    return o;
}

// ------------------------------------------------------- receiving a file

static struct {
    bool active;
    uint32_t handle;
    uint32_t length;
    uint32_t stored;
    char filename[LINK_MAX_FILENAME];
} rx;

bool amyboard_link_receiving(void) { return rx.active; }

static void start_file(const char *filename, uint32_t length) {
    amy_config_t *c = &amy_global.config;
    if (c->amy_external_fopen_hook == NULL || c->amy_external_fwrite_hook == NULL
        || c->amy_external_fclose_hook == NULL) {
        fprintf(stderr, "file transfer hooks not enabled on platform\n");
        return;
    }
    if (rx.active) {   // a transfer that never finished: let go of its file
        c->amy_external_fclose_hook(rx.handle);
        rx.active = false;
    }
    uint32_t handle = c->amy_external_fopen_hook((char *)filename, "wb");
    if (handle == 0) {
        fprintf(stderr, "could not open file for transfer: %s\n", filename);
        return;
    }
    // The sequencer (and so the sketch's loop) is held while the file
    // arrives, and let go when the last chunk has.
    seq_hold();
    rx.handle = handle;
    rx.length = length;
    rx.stored = 0;
    strncpy(rx.filename, filename, sizeof(rx.filename) - 1);
    rx.filename[sizeof(rx.filename) - 1] = '\0';
    rx.active = true;
}

static void finish_file(void) {
    amy_global.config.amy_external_fclose_hook(rx.handle);
    rx.active = false;
    rx.handle = 0;
    // Before the done hook, so the hook sees a running sequencer and a
    // platform with no restart of its own is not left stopped.
    seq_release();
    if (platform.transfer_done) platform.transfer_done(rx.filename);
    rx.filename[0] = '\0';
}

// AMY's message hook.  While a file is arriving, every message that came in
// as sysex is a base64 chunk of it; messages sent from inside (a sketch's
// amy.send) are not, and pass through.
bool amyboard_link_message_hook(char *message, bool from_sysex) {
    if (!from_sysex || !rx.active) return false;
    uint32_t n = b64_decode_in_place(message);
    if (n > 0) rx.stored += amy_global.config.amy_external_fwrite_hook(rx.handle, (uint8_t *)message, n);
    if (rx.stored >= rx.length) finish_file();
    return true;
}

// ----------------------------------------------------- dumping over sysex

// Raw bytes per frame: 768 = 3 * 256 is exactly 1024 base64 characters with
// no padding, so the receiver can join the frames and decode once.  Chrome's
// Web MIDI is unreliable with sysex much over a kilobyte.
#define DUMP_RAW_CHUNK 768
#define DUMP_B64_MAX 1024

typedef struct {
    uint8_t *raw;
    int raw_pos;
    uint8_t *frame;    // F0 00 03 45 <marker> <base64...> F7
    int frames_sent;
} dump_t;

static bool dump_begin(dump_t *d) {
    d->raw = (uint8_t *)malloc_caps(DUMP_RAW_CHUNK, amy_global.config.ram_caps_sysex);
    d->frame = (uint8_t *)malloc_caps(DUMP_B64_MAX + 8, amy_global.config.ram_caps_sysex);
    d->raw_pos = 0;
    d->frames_sent = 0;
    if (d->raw == NULL || d->frame == NULL) {
        fprintf(stderr, "zD: no memory\n");
        free(d->raw); free(d->frame);
        return false;
    }
    return true;
}

// 'C' when more frames follow; on the last, 'E', or '0' if it is the only one.
static void dump_frame(dump_t *d, bool is_last) {
    d->frame[0] = 0xF0; d->frame[1] = 0x00; d->frame[2] = 0x03; d->frame[3] = 0x45;
    d->frame[4] = is_last ? (d->frames_sent == 0 ? '0' : 'E') : 'C';
    int n = b64_encode_into(d->raw, d->raw_pos, (char *)d->frame + 5);
    d->frame[5 + n] = 0xF7;
    midi_out(d->frame, (uint16_t)(6 + n));
    d->frames_sent++;
    d->raw_pos = 0;
}

static void dump_write(dump_t *d, const uint8_t *data, int len) {
    while (len > 0) {
        if (d->raw_pos == DUMP_RAW_CHUNK) dump_frame(d, false);
        int take = DUMP_RAW_CHUNK - d->raw_pos;
        if (take > len) take = len;
        memcpy(d->raw + d->raw_pos, data, take);
        d->raw_pos += take;
        data += take;
        len -= take;
    }
}

// Always at least one frame, so an empty dump is still a well-formed answer.
static void dump_end(dump_t *d) {
    dump_frame(d, true);
    free(d->raw);
    free(d->frame);
}

static void dump_state(void) {
    if (!amy_global.config.midi) return;
    seq_hold();
    dump_t d;
    if (dump_begin(&d)) {
        int len = 0;
        char *state = amy_dump_state_to_string(&len);
        if (state != NULL) {
            dump_write(&d, (const uint8_t *)state, len);
            free(state);
        }
        dump_end(&d);
    }
    seq_release();
}

static void dump_file(const char *filename) {
    amy_config_t *c = &amy_global.config;
    if (!c->midi) return;
    if (!c->amy_external_fopen_hook || !c->amy_external_fread_hook || !c->amy_external_fclose_hook) {
        fprintf(stderr, "zD: file I/O hooks unavailable\n");
        return;
    }
    seq_hold();
    uint32_t fh = c->amy_external_fopen_hook((char *)filename, "r");
    if (!fh) {
        fprintf(stderr, "zD: could not open '%s'\n", filename);
        seq_release();
        return;
    }
    dump_t d;
    uint8_t *buf = (uint8_t *)malloc_caps(DUMP_RAW_CHUNK, c->ram_caps_sysex);
    if (buf != NULL && dump_begin(&d)) {
        for (;;) {
            uint32_t n = c->amy_external_fread_hook(fh, buf, DUMP_RAW_CHUNK);
            if (n == 0) break;
            dump_write(&d, buf, (int)n);
        }
        dump_end(&d);
    }
    free(buf);
    c->amy_external_fclose_hook(fh);
    seq_release();
}

// ------------------------------------------------------------ z commands

// "The rest of the message" as an argument: a filename or Python source may
// hold any character, a capital Z included, so only a final Z (the wire's
// end marker) is taken off.  Returns the length of the whole command, which
// is everything, so the parser stops here.
static uint16_t rest_of_message(char *arg, char *out, size_t out_len) {
    size_t len = 0;
    while (arg[1 + len] && len < out_len - 1) { out[len] = arg[1 + len]; len++; }
    out[len] = '\0';
    if (len > 0 && out[len - 1] == 'Z') out[--len] = '\0';
    return (uint16_t)strlen(arg);
}

// AMY's z-command hook.  arg starts at the letter after the 'z'.
uint16_t amyboard_link_wire_command_hook(char *arg) {
    if (arg[0] == 'T') {
        // zT<destination>,<size>
        char filename[LINK_MAX_FILENAME];
        char *m = arg + 1;
        while (*m == ' ') ++m;
        size_t n = 0;
        while (*m && *m != ',' && n < sizeof(filename) - 1) filename[n++] = *m++;
        while (n > 0 && filename[n - 1] == ' ') --n;
        filename[n] = '\0';
        uint32_t size = 0;
        if (*m == ',') size = (uint32_t)strtol(m + 1, &m, 0);
        if (filename[0] != '\0') start_file(filename, size);
        return (uint16_t)(m - arg);
    }
    if (arg[0] == 'D') {
        char filename[LINK_MAX_FILENAME];
        uint16_t used = rest_of_message(arg, filename, sizeof(filename));
        if (filename[0] == '\0') dump_state();
        else dump_file(filename);
        return used;
    }
    if (arg[0] == 'P') {
        char code[256];
        uint16_t used = rest_of_message(arg, code, sizeof(code));
        if (platform.exec) platform.exec(code);
        return used;
    }
    return 0;
}

// ------------------------------------------------------------------ sysex

#ifdef LINK_HAS_MP_RING
// MIDI arrives on its own task, and a wire message may need MicroPython (a
// file write, zP), so each message is copied to a slot here and a callback is
// scheduled on the MicroPython thread to play it and then send the AK.  A
// ring, so a message that arrives before the last was played does not
// overwrite it.
#define LINK_RING_SLOTS 8
static char *ring[LINK_RING_SLOTS];
static volatile uint8_t ring_write = 0;   // the MIDI task
static volatile uint8_t ring_read = 0;    // the MicroPython callback

static char *ring_slot(uint8_t i) {
    if (ring[i] == NULL) ring[i] = (char *)malloc_caps(MAX_SYSEX_BYTES, amy_global.config.ram_caps_sysex);
    return ring[i];
}
#endif

char *amyboard_link_next_sysex(void) {
#ifdef LINK_HAS_MP_RING
    char *slot = ring[ring_read];
    ring_read = (ring_read + 1) % LINK_RING_SLOTS;
    return slot;
#else
    return NULL;
#endif
}

// AMY's sysex hook: payload is what followed the id, F0/F7 removed.
bool amyboard_link_sysex_hook(uint8_t *payload, uint16_t len, uint8_t port) {
    (void)port;
    // zB and zI are answered here, in C, so they get through even when a
    // sketch's loop() is hogging the MicroPython scheduler.
    if (len >= 2 && payload[0] == 'z' && payload[1] == 'B') {
        uint8_t mode = 0;
        if (len >= 3 && payload[2] >= '0' && payload[2] <= '9') mode = payload[2] - '0';
        if (platform.reboot) platform.reboot(mode);
        return true;
    }
    if (len >= 2 && payload[0] == 'z' && payload[1] == 'I') {
        send_frame2('O', 'K');
        return true;
    }
#ifdef LINK_HAS_MP_RING
    // The AK is sent by the callback AFTER the message is played, not here:
    // the sender moves on only once this slot has been drained.
    char *slot = ring_slot(ring_write);
    if (slot != NULL) {
        uint16_t n = len < MAX_SYSEX_BYTES - 1 ? len : MAX_SYSEX_BYTES - 1;
        memcpy(slot, payload, n);
        slot[n] = '\0';
        ring_write = (ring_write + 1) % LINK_RING_SLOTS;
    }
    mp_sched_schedule(MP_OBJ_FROM_PTR(&tulip_amy_send_sysex_obj), mp_const_none);
    return true;
#else
    // No MicroPython task to hand it to: AMY plays it as a wire message, as
    // it always has here.
    return false;
#endif
}
