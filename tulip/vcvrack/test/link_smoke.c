// Offline test of the editor's control link (tulip/shared/amyboard_link.c)
// inside the full AMYboard firmware.  The link was AMY's; it is Tulip's own
// now, on AMY's host hooks.  sysex_smoke.c checks the editor's Write flow end
// to end; this checks the link's own edges: a file in many chunks with every
// byte value, the sequencer held while it arrives, a sketch's own amy.send
// not mistaken for a chunk, a file dumped back in several frames, and the
// two messages answered in C.
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "amy.h"

void run_amy(void);
void tsequencer_init(void);
int amyboard_vcv_mp_start(void);
void amyboard_vcv_mp_stop(void);
int amyboard_vcv_mp_booted(void);
void amyboard_vcv_sysex_push(const uint8_t *payload, int len);
bool tseq_running(void);
bool amyboard_link_receiving(void);
char *amy_dump_state_to_string(int *out_len);

static int failures = 0;
#define CHECK(cond, fmt, ...) do {                                        \
    if (cond) { printf("  ok   " fmt "\n", ##__VA_ARGS__); }              \
    else { printf("  FAIL " fmt "\n", ##__VA_ARGS__); failures++; }       \
    fflush(stdout);                                                       \
} while (0)

// midi_out, captured (vcv_midi.c is not linked here).
#define MAX_FRAMES 256
static uint8_t out_frames[MAX_FRAMES][2048];
static int out_lens[MAX_FRAMES];
static volatile int out_count = 0;
void midi_out(uint8_t *bytes, uint16_t len) {
    if (out_count < MAX_FRAMES && len <= sizeof(out_frames[0])) {
        memcpy(out_frames[out_count], bytes, len);
        out_lens[out_count] = len;
        out_count++;
    }
}

static void render_ms(int ms) {
    long blocks = (long)ms * AMY_SAMPLE_RATE / 1000 / AMY_BLOCK_SIZE + 1;
    for (long b = 0; b < blocks; b++) {
        amy_simple_fill_buffer();
        usleep(1000000L * AMY_BLOCK_SIZE / AMY_SAMPLE_RATE / 2);
    }
}

static int is2(int i, char a, char b) {
    return out_lens[i] == 7 && out_frames[i][4] == a && out_frames[i][5] == b;
}

// Send one control message the way the editor does and wait for its AK.
static bool send_wait_ack(const char *payload) {
    int prev = out_count;
    amyboard_vcv_sysex_push((const uint8_t *)payload, (int)strlen(payload));
    for (int waited = 0; waited < 3000; waited += 5) {
        for (int i = prev; i < out_count; i++) if (is2(i, 'A', 'K')) return true;
        render_ms(5);
    }
    return false;
}

static const char b64tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static int b64enc(const uint8_t *in, int len, char *out) {
    int o = 0;
    for (int i = 0; i < len; i += 3) {
        int n = in[i] << 16 | (i + 1 < len ? in[i + 1] : 0) << 8 | (i + 2 < len ? in[i + 2] : 0);
        out[o++] = b64tab[(n >> 18) & 63];
        out[o++] = b64tab[(n >> 12) & 63];
        out[o++] = i + 1 < len ? b64tab[(n >> 6) & 63] : '=';
        out[o++] = i + 2 < len ? b64tab[n & 63] : '=';
    }
    out[o] = 0;
    return o;
}
static int b64dec(const char *in, int len, uint8_t *out) {
    int o = 0, bits = 0;
    uint32_t acc = 0;
    for (int i = 0; i < len; i++) {
        const char *p = in[i] == '=' ? NULL : strchr(b64tab, in[i]);
        if (p == NULL) break;
        acc = (acc << 6) | (uint32_t)(p - b64tab);
        bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (uint8_t)(acc >> bits); }
    }
    return o;
}

// Join the base64 of the dump frames from `from` on; returns the decoded
// length, and the markers seen as a string like "CCE" or "0".
static int collect_dump(int from, uint8_t *out, char *markers) {
    static char joined[200000];
    int j = 0, m = 0;
    for (int i = from; i < out_count; i++) {
        uint8_t tag = out_frames[i][4];
        if (out_lens[i] == 7 && (is2(i, 'A', 'K') || is2(i, 'O', 'K'))) continue;
        if (tag != '0' && tag != 'C' && tag != 'E') continue;
        markers[m++] = (char)tag;
        memcpy(joined + j, out_frames[i] + 5, out_lens[i] - 6);
        j += out_lens[i] - 6;
    }
    markers[m] = 0;
    return b64dec(joined, j, out);
}

#define FILE_BYTES 2000
#define CHUNK 188    // what the editor and amy.py send: 252 characters of base64

int main(void) {
    run_amy();
    tsequencer_init();
    amyboard_vcv_mp_start();
    int waited = 0;
    while (!amyboard_vcv_mp_booted() && waited < 30000) {
        amy_simple_fill_buffer();
        usleep(2900);
        waited += 3;
    }
    render_ms(500);

    uint8_t data[FILE_BYTES];
    for (int i = 0; i < FILE_BYTES; i++) data[i] = (uint8_t)(i * 7 + (i >> 8));
    char path[1024];
    snprintf(path, sizeof(path), "%s/Documents/AMYboard/user/current/link_test.bin", getenv("HOME"));
    remove(path);

    printf("receiving a file\n");
    char header[128];
    snprintf(header, sizeof(header), "zT/user/current/link_test.bin,%dZ", FILE_BYTES);
    CHECK(tseq_running() && !amyboard_link_receiving(), "before: sequencer running, nothing arriving");
    CHECK(send_wait_ack(header), "zT header is acked");
    CHECK(amyboard_link_receiving(), "the link is receiving");
    CHECK(!tseq_running(), "the sequencer is held while the file arrives");
    char b64[400];
    int sent = 0, chunks = 0, acks = 0;
    bool passed_through = false;
    while (sent < FILE_BYTES) {
        int n = FILE_BYTES - sent < CHUNK ? FILE_BYTES - sent : CHUNK;
        b64enc(data + sent, n, b64);
        if (send_wait_ack(b64)) acks++;
        sent += n;
        chunks++;
        if (chunks == 3) {
            // A sketch's own amy.send mid-transfer is a wire message, not a chunk.
            char m[32];
            snprintf(m, sizeof(m), "v110w%dZ", TRIANGLE);
            amy_add_message(m);
            render_ms(20);
            passed_through = synth[110] != NULL && synth[110]->wave == TRIANGLE;
        }
    }
    CHECK(acks == chunks, "every chunk acked (%d of %d)", acks, chunks);
    CHECK(passed_through, "a message sent from inside mid-transfer still plays");
    render_ms(200);
    CHECK(!amyboard_link_receiving(), "done after the last chunk");
    CHECK(tseq_running(), "...and the sequencer is running again");
    static uint8_t got[FILE_BYTES + 16];
    FILE *f = fopen(path, "rb");
    int n = f ? (int)fread(got, 1, sizeof(got), f) : -1;
    if (f) fclose(f);
    CHECK(n == FILE_BYTES && memcmp(got, data, FILE_BYTES) == 0, "the file on disk is byte for byte (%d bytes)", n);

    printf("dumping it back\n");
    int prev = out_count;
    CHECK(send_wait_ack("zD/user/current/link_test.binZ"), "zD<file> is acked");
    static uint8_t dumped[200000];
    char markers[64];
    n = collect_dump(prev, dumped, markers);
    CHECK(strcmp(markers, "CCE") == 0, "2000 bytes come back as frames C, C, E (\"%s\")", markers);
    CHECK(n == FILE_BYTES && memcmp(dumped, data, FILE_BYTES) == 0, "...carrying the same bytes (%d)", n);
    CHECK(tseq_running(), "the sequencer is running after the dump");

    printf("dumping AMY's state\n");
    int want_len = 0;
    char *want = amy_dump_state_to_string(&want_len);
    prev = out_count;
    CHECK(send_wait_ack("zDZ"), "zD is acked");
    n = collect_dump(prev, dumped, markers);
    CHECK(want != NULL && n == want_len && memcmp(dumped, want, n) == 0,
          "it is amy.dump_state(), %d bytes in %d frame(s)", n, (int)strlen(markers));
    free(want);

    printf("answered in C, through AMY's MIDI parser\n");
    if (sysex_buffer == NULL) sysex_buffer = (uint8_t *)malloc(MAX_SYSEX_BYTES);
    prev = out_count;
    uint8_t ping[] = { 0xF0, 0x00, 0x03, 0x45, 'z', 'I', 0xF7 };
    convert_midi_bytes_to_messages_port(ping, sizeof(ping), 0, AMY_MIDI_PORT_UART);
    CHECK(out_count == prev + 1 && is2(prev, 'O', 'K'), "zI is answered with OK, at once");
    uint8_t sx[48];
    int len = snprintf((char *)sx, sizeof(sx), "\xF0%c\x03\x45v111w%dZ\xF7", 0, SAW_UP);
    convert_midi_bytes_to_messages_port(sx, len, 0, AMY_MIDI_PORT_UART);
    render_ms(50);
    CHECK(synth[111] != NULL && synth[111]->wave == SAW_UP, "a wire message in a sysex still plays");

    remove(path);
    amyboard_vcv_mp_stop();
    amy_stop();
    if (failures) { printf("%d FAILURES\n", failures); return 1; }
    printf("all ok\n");
    return 0;
}
