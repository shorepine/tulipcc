// Offline test of the sequencer (tulip/shared/tsequencer.c) inside the full
// AMYboard firmware: MicroPython + AMY in-process, audio rendered on this
// thread.  The sequencer is Tulip's own, on AMY's host hooks; this checks
// that everything a sketch or the editor already sends still does what it
// did when the sequencer was AMY's.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

#include "amy.h"

void run_amy(void);
void tsequencer_init(void);
int amyboard_vcv_mp_start(void);
void amyboard_vcv_mp_stop(void);
int amyboard_vcv_mp_booted(void);
void amyboard_vcv_exec(const char *code);
extern float amyboard_vcv_cv_out[2];
uint32_t tseq_ticks(void);
uint32_t tseq_count(void);
bool tseq_running(void);

static int failures = 0;
#define CHECK(cond, fmt, ...) do {                                        \
    if (cond) { printf("  ok   " fmt "\n", ##__VA_ARGS__); }              \
    else { printf("  FAIL " fmt "\n", ##__VA_ARGS__); failures++; }       \
    fflush(stdout);                                                       \
} while (0)

static void render_ms(float ms) {
    long blocks = (long)(ms * AMY_SAMPLE_RATE / 1000 / AMY_BLOCK_SIZE) + 1;
    for (long b = 0; b < blocks; b++) {
        amy_simple_fill_buffer();
        usleep(1000000L * AMY_BLOCK_SIZE / AMY_SAMPLE_RATE / 2);
    }
}

// Peak of the output over the next `ms`.
static int last_peak;
static int peak_ms(float ms) {
    long blocks = (long)(ms * AMY_SAMPLE_RATE / 1000 / AMY_BLOCK_SIZE) + 1;
    int peak = 0;
    for (long b = 0; b < blocks; b++) {
        int16_t *out = amy_simple_fill_buffer();
        for (int i = 0; i < AMY_BLOCK_SIZE * AMY_NCHANS; i++) {
            int v = out[i] < 0 ? -out[i] : out[i];
            if (v > peak) peak = v;
        }
        usleep(1000000L * AMY_BLOCK_SIZE / AMY_SAMPLE_RATE / 2);
    }
    last_peak = peak;
    return peak;
}

static void wire(const char *m) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", m);
    amy_add_message(buf);
}

// MIDI out, captured: vcv_midi.c is not linked here, so this is midi_out().
static int clocks_out, starts_out, stops_out;
void midi_out(uint8_t *bytes, uint16_t len) {
    for (uint16_t i = 0; i < len; i++) {
        if (bytes[i] == 0xF8) clocks_out++;
        else if (bytes[i] == 0xFA) starts_out++;
        else if (bytes[i] == 0xFC) stops_out++;
    }
}

#ifndef AMY_SEQUENCER_PPQ
#define AMY_SEQUENCER_PPQ 48   // the sequencer's; AMY has no ticks
#endif
static float ticks_per_s(float bpm) { return bpm * AMY_SEQUENCER_PPQ / 60.0f; }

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

    printf("the tick clock\n");
    uint32_t t0 = tseq_ticks();
    render_ms(2000);
    float got = (tseq_ticks() - t0) / 2.0f;
    CHECK(fabsf(got - ticks_per_s(108)) < 4, "ticks at the default 108 bpm (%.1f/s)", got);
    // amy.sequencer_ticks() left AMY with the sequencer; tulip.py puts it back.
    amyboard_vcv_exec("import tulip, amy, amyboard\n"
                      "amyboard.cv_out(1.0 if abs(amy.sequencer_ticks() - tulip.seq_ticks()) < 3 else 0.0, 1)\n");
    render_ms(300);
    CHECK(amyboard_vcv_cv_out[1] > 0.5f, "amy.sequencer_ticks() reads the same count");
    amyboard_vcv_exec("amyboard.cv_out(0.0, 1)");
    render_ms(100);
    wire("zB150Z");
    render_ms(100);
    t0 = tseq_ticks();
    render_ms(2000);
    got = (tseq_ticks() - t0) / 2.0f;
    CHECK(fabsf(got - ticks_per_s(150)) < 4, "tempo= moves it (%.1f/s at 150)", got);
    amyboard_vcv_exec("import amy\namy.send(tempo=90)\n");
    render_ms(100);
    t0 = tseq_ticks();
    render_ms(2000);
    got = (tseq_ticks() - t0) / 2.0f;
    CHECK(fabsf(got - ticks_per_s(90)) < 4, "amy.send(tempo=) from Python moves it (%.1f/s at 90)", got);
    amyboard_vcv_exec("import amy, tulip, amyboard\n"
                      "amyboard.cv_out(1.0 if abs(amy.time_ms() - tulip.amy_ticks_ms()) < 50 and amy.time_ms() > 0 else 0.0, 1)\n");
    render_ms(100);
    CHECK(amyboard_vcv_cv_out[1] > 0.5f, "amy.time_ms() and the old tulip.amy_ticks_ms() read AMY's clock");
    amyboard_vcv_exec("amyboard.cv_out(0.0, 1)\ntulip.seq_bpm(120)\n");
    render_ms(100);

    printf("ticks= on the wire\n");
    uint32_t n0 = tseq_count();
    char m[96];
    snprintf(m, sizeof(m), "H%u,0v100w%dZ", (unsigned)tseq_ticks() + 30, SAW_UP);
    wire(m);
    CHECK(tseq_count() == n0 + 1, "a one-off is stored");
    render_ms(600);
    CHECK(tseq_count() == n0 && synth[100] != NULL && synth[100]->wave == SAW_UP, "...played at its tick, and forgotten");
    wire("H0,24,7v101l1Z");
    wire("H12,24,7v101l0Z");
    CHECK(tseq_count() == n0 + 2, "two events accumulate on one tag");
    wire("H0,0,7Z");
    CHECK(tseq_count() == n0, "ticks=0,0,tag clears the tag");

    printf("Python on the tick\n");
    amyboard_vcv_exec("import tulip, amyboard\n"
                      "_n = [0]\n"
                      "def _cb(t): _n[0] += 1\n"
                      "_slot = tulip.seq_add_callback(_cb, 0, 12)\n");
    render_ms(2000);
    amyboard_vcv_exec("tulip.seq_remove_callback(_slot); amyboard.cv_out(_n[0] / 10.0, 0)");
    render_ms(300);
    float calls = amyboard_vcv_cv_out[0] * 10.0f;
    CHECK(fabsf(calls - 2.0f * ticks_per_s(120) / 12.0f) <= 3, "a 12-tick callback ran %.0f times in 2 s (want 16)", calls);
    amyboard_vcv_exec("import sequencer, amy\n"
                      "_s = sequencer.AMYSequence(4, 4)\n"
                      "_s.add(0, amy.send, osc=102, wave=amy.TRIANGLE)\n");
    render_ms(2300);   // a bar is 2 s at 120 bpm, and its start can be that far off
    CHECK(synth[102] != NULL && synth[102]->wave == TRIANGLE, "sequencer.AMYSequence plays through it");
    amyboard_vcv_exec("_s.clear()");
    render_ms(200);
    CHECK(tseq_count() == n0, "...and clears (%u left)", (unsigned)(tseq_count() - n0));

    printf("transport\n");
    wire("zY0Z");
    t0 = tseq_ticks();
    render_ms(500);
    CHECK(!tseq_running() && tseq_ticks() == t0, "sequencer_run=0 holds the count");
    wire("zY1Z");
    render_ms(500);
    CHECK(tseq_running() && tseq_ticks() > t0, "sequencer_run=1 resumes");
    amyboard_vcv_exec("import sequencer; sequencer.stop()");
    render_ms(300);
    CHECK(!tseq_running(), "sequencer.stop() from Python");
    amyboard_vcv_exec("import sequencer; sequencer.start()");
    render_ms(300);
    CHECK(tseq_running(), "sequencer.start() from Python");

    // Not the sequencer's, but the same kind of thing: AMY hands zF to the
    // host, which reads the WAV on the MicroPython thread (modtulip.c).
    printf("disk_sample\n");
    {
        // Two WAVs, one silent and one a loud square wave.  Whichever was
        // loaded from disk last is what the preset plays.
        amyboard_vcv_exec("import struct, amy\n"
                          "def _wav(name, hi):\n"
                          "    d = (struct.pack('<h', hi) * 50 + struct.pack('<h', -hi) * 50) * 200\n"
                          "    f = open(name, 'wb')\n"
                          "    f.write(b'RIFF' + struct.pack('<I', 36 + len(d)) + b'WAVEfmt '\n"
                          "            + struct.pack('<IHHIIHH', 16, 1, 1, 44100, 88200, 2, 16)\n"
                          "            + b'data' + struct.pack('<I', len(d)) + d)\n"
                          "    f.close()\n"
                          "_wav('zf_quiet.wav', 0)\n"
                          "_wav('zf_loud.wav', 20000)\n"
                          "amy.disk_sample('zf_quiet.wav', preset=1024, midinote=60)\n");
        render_ms(400);
        amyboard_vcv_exec("amy.send(osc=110, wave=amy.PCM, preset=1024, note=60, vel=1)\n");
        render_ms(100);
        CHECK(peak_ms(100) < 100, "amy.disk_sample() of a silent WAV plays silence (peak %d)", last_peak);
        amyboard_vcv_exec("amy.send(osc=110, vel=0)\n"
                          "amy.disk_sample('zf_loud.wav', preset=1024, midinote=60)\n");
        render_ms(400);
        amyboard_vcv_exec("amy.send(osc=110, wave=amy.PCM, preset=1024, note=60, vel=1)\n");
        render_ms(100);
        CHECK(peak_ms(100) > 1000, "...and of a loud one plays that (peak %d)", last_peak);
        amyboard_vcv_exec("amy.send(osc=110, vel=0); amy.unload_sample(1024)");
        render_ms(300);
    }

    // amy.transfer_file() left AMY with the file transfer; tulip.py keeps it.
    printf("transfer_file\n");
    amyboard_vcv_exec("amy.transfer_file('zf_loud.wav', 'zf_copy.wav')");
    render_ms(1500);
    amyboard_vcv_exec("import amyboard\n"
                      "try:\n"
                      "    _same = open('zf_copy.wav', 'rb').read() == open('zf_loud.wav', 'rb').read()\n"
                      "except OSError:\n"
                      "    _same = False\n"
                      "amyboard.cv_out(1.0 if _same else 0.0, 1)\n");
    render_ms(300);
    CHECK(amyboard_vcv_cv_out[1] > 0.5f, "amy.transfer_file() copies a file through the link, byte for byte");
    amyboard_vcv_exec("amyboard.cv_out(0.0, 1)");
    render_ms(100);

    printf("reset\n");
    wire("H0,24,9v101l0Z");
    snprintf(m, sizeof(m), "S%dZ", RESET_SEQUENCER);
    wire(m);
    render_ms(100);
    CHECK(tseq_count() == 0, "RESET_SEQUENCER clears every event");
    render_ms(400);
    snprintf(m, sizeof(m), "S%dZ", RESET_TIMEBASE);
    wire(m);
    render_ms(100);
    CHECK(tseq_ticks() < 30, "RESET_TIMEBASE restarts the count (%u)", (unsigned)tseq_ticks());

    printf("MIDI clock\n");
    wire("zC2Z");                       // we are the clock master
    clocks_out = starts_out = stops_out = 0;
    render_ms(2000);
    CHECK(abs(clocks_out - (int)(2 * 24 * 120 / 60)) <= 4, "sends F8 at 24 PPQ (%d in 2 s, want 96)", clocks_out);
    wire("zY0Z");
    wire("zY1Z");
    CHECK(stops_out == 1 && starts_out == 1, "sends Stop and Start with the transport");
    wire("zC1Z");                       // follow an external clock
    render_ms(200);
    t0 = tseq_ticks();
    uint8_t clk = 0xF8;
    for (int i = 0; i < 24; i++) convert_midi_bytes_to_messages_port(&clk, 1, 0, AMY_MIDI_PORT_UART);
    CHECK(tseq_ticks() - t0 == 48, "24 incoming clocks are 48 ticks (%u)", (unsigned)(tseq_ticks() - t0));
    render_ms(500);
    CHECK(tseq_ticks() - t0 == 48, "...and the internal clock stays out of it");
    uint8_t stop = 0xFC, start = 0xFA;
    convert_midi_bytes_to_messages_port(&stop, 1, 0, AMY_MIDI_PORT_UART);
    CHECK(!tseq_running(), "incoming Stop stops it");
    convert_midi_bytes_to_messages_port(&start, 1, 0, AMY_MIDI_PORT_UART);
    CHECK(tseq_running() && tseq_ticks() == 0, "incoming Start restarts the count");
    wire("zC0Z");
    render_ms(500);
    CHECK(tseq_ticks() > 20, "sync off: back on the internal clock (%u)", (unsigned)tseq_ticks());

    amyboard_vcv_mp_stop();
    amy_stop();
    if (failures) { printf("%d FAILURES\n", failures); return 1; }
    printf("all ok\n");
    return 0;
}
