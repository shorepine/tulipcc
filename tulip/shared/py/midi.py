# midi.py
# always running midi listener
# based on dan's polyvoice

import amy
import arpegg
import tulip

# the synths we apply to MIDI channels
from synth import PatchSynth, OscSynth, DrumSynth

class Synth(PatchSynth): 
    def __init__(self, *args, **kwargs): 
        print("midi.Synth is deprecated -- use synth.PatchSynth instead")
        super().__init__(*args, **kwargs)

class MidiConfig:
    """System-wide Midi input config."""

    def __init__(self, voices_per_channel={}, patch_per_channel={}, show_warnings=True, synths_already_initialized=False):
        self.show_warnings = show_warnings
        self.synth_per_channel = dict()
        self.arpeggiator_per_channel = dict()
        for channel, patch in patch_per_channel.items():
            num_voices = voices_per_channel[channel] if channel in voices_per_channel else 4  # Default 4 voices per synth.
            synth = PatchSynth(patch=patch, num_voices=num_voices, synth_already_initialized=synths_already_initialized)
            self.add_synth(channel=channel, synth=synth)

    def reset(self):
        """Clear the midi config, release all the synths."""
        for channel in self.synth_per_channel.keys():
            self.release_synth_for_channel(channel)
        # For now, for convenience, reset the whole system too, clearing any synth definitions.
        PatchSynth.reset()

    def release_synth_for_channel(self, channel):
        if channel in self.synth_per_channel:
            # Explcitly release the synth; doesn't really do anything with new AMY synths.
            self.synth_per_channel[channel].release()
            del self.synth_per_channel[channel]
        if channel in self.arpeggiator_per_channel:
            self.arpeggiator_per_channel[channel].synth = None

    def add_synth(self, synth=None, patch=None, channel=1, num_voices=None):
        if synth is None and patch is None:
            raise ValueError('No synth (or patch) specified')
        self.release_synth_for_channel(channel)
        if synth is None:
            print('add_synth(patch=..) is deprecated and will be removed.  Use add_synth(PatchSynth(patch=..)) instead.')
            if num_voices is None:
                num_voices = 6  # Default
            synth = PatchSynth(num_voices=num_voices, patch=patch, channel=channel)
        elif patch is not None or num_voices is not None:
            raise ValueError('You cannot specify both synth and patch/num_voices')
            # .. because we can't reconfigure num_voices which you might be expecting.
        self.synth_per_channel[channel] = synth
        synth.set_channel(channel)
        if channel in self.arpeggiator_per_channel:
            self.arpeggiator_per_channel[channel].synth = synth
        if hasattr(synth, 'deferred_init'):
            synth.deferred_init()
        # Return the newly-created synth object so client can tweak it.
        return synth

    def insert_arpeggiator(self, channel, arpeggiator):
        if channel in self.synth_per_channel:
            self.arpeggiator_per_channel[channel] = arpeggiator
            arpeggiator.synth = self.synth_per_channel[channel]

    def remove_arpeggiator(self, channel):
        if channel in self.arpeggiator_per_channel:
            self.arpeggiator_per_channel.synth = None
            del self.arpeggiator_per_channel[channel]

    def program_change(self, channel, patch):
        # update the map
        self.synth_per_channel[channel].program_change(patch)

    def get_active_channels(self):
        """Return numbers of MIDI channels with allocated synths."""
        return list(self.synth_per_channel.keys())

    def get_synth(self, channel):
        """Return the synth associated with a given channel."""
        return self.synth_per_channel[channel] if channel in self.synth_per_channel else None

    def channel_info(self, channel):
        """Report the current patch and polyphony."""
        if channel not in self.synth_per_channel:
            return (None, None)
        return (
            self.synth_per_channel[channel].patch,
            self.synth_per_channel[channel].num_voices
        )

    def get_channel_state(self, channel):
        if channel not in self.synth_per_channel:
            return None
        return self.synth_per_channel[channel].get_patch_state()

    def set_channel_state(self, channel, state):
        if channel not in self.synth_per_channel:
            #raise ValueError('Attempting to set state for unallocated channel %d.' % channel)
            return
        self.synth_per_channel[channel].set_patch_state(state)


# Global MidiConfig object.
config = None

arpeggiator = arpegg.ArpeggiatorSynth(synth=None)

def add_default_synths():
    """Add the default synths (Juno on Chan1, drums on 10) e.g. after config.reset()."""
    # This now duplicates amy.c:amy_default_setup(), but it should be harmless.
    global config
    # utility sine wave bleeper on channel 0 - the "system bleep" synth
    # (which for the moment steals one of the drum machine oscs, I think).
    config.add_synth(channel=0, synth=OscSynth(num_voices=1, wave=amy.SINE))
    # drum machine always on channel 10
    # GeneralMidi Drums. Drum kits are single-voice (amy#913): the one voice
    # is a container holding one dedicated osc per drum sound.
    config.add_synth(channel=10, synth=DrumSynth(num_voices=1))
    # Default Juno synth on Channel 1.
    config.add_synth(channel=1, synth=PatchSynth(patch=0, num_voices=6))
    config.insert_arpeggiator(channel=1, arpeggiator=arpeggiator)


# Hooks for Arpeggiator UI control from MIDI input CCs.

def get_voices_app():
    # Return voices app if it exists, else None.
    return tulip.running_apps.get("voices", None)

def tempo_update(midi_value):
    """Called when arpeggiator rate knob turned."""
    # Log range from 30 to 240 bpm.
    new_bpm = int(round(30 * (2 ** (midi_value / (127 / 3)))))
    tulip.seq_bpm(new_bpm)
    if get_voices_app():
        get_voices_app().settings.set_tempo(new_bpm)

def arp_on():
    arpeggiator.set('active', not arpeggiator.active)
    if get_voices_app():
        get_voices_app().settings.update_from_arp(arpeggiator)

def arp_hold():
    arpeggiator.set('hold', not arpeggiator.hold),
    if get_voices_app():
        get_voices_app().settings.update_from_arp(arpeggiator)

def arp_mode_next():
    arpeggiator.cycle_direction()
    if get_voices_app():
        get_voices_app().settings.update_from_arp(arpeggiator)

def arp_rng_next():
    arpeggiator.cycle_octaves()
    if get_voices_app():
        get_voices_app().settings.update_from_arp(arpeggiator)


# Wire up MIDI controls
# Oxygen49 slider IDs, starting from left.
#SLIDER_IDS = [0x49, 0x4b, 0x48, 0x4a, 0x4f, 0x54, 0x5b, 0x5d, 0x7]
SLIDER_IDS = [74, 71, 91, 93, 73, 72, 5, 84, 7]
# Oxygen49 knobs, top row then second row.
#KNOB_IDS = [0x10, 0x11, 0x12, 0x0a, 0x13, 0x50, 0x51, 0x14]
KNOB_IDS = [75, 76, 92, 95, 10, 77, 78, 79]
# Oxygen49 buttons.  They toggle between 0 and 0x7f.
#BUTTON_IDS = [0x18, 0x19, 0x1a, 0x1b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30,
#              0x71, 0x72, 0x73, 0x74, 0x75, 0x76]
# I had to program these.  See Oxygen49-UserGuide-v1.3.pdf + notes.
BUTTON_IDS = [96, 97, 98, 99, 100, 101, 102, 103, 104,   113, 114, 115, 116, 117, 118]

PITCH_WHEEL = 0   # Pitch wheel is a special case, hard-coded in juno.py.
MOD_WHEEL = 1

def setup_midi_codes():
    """Set up the global MIDI controller codes.  Happens late so filesystem is present."""
    global SLIDER_IDS, KNOB_IDS, BUTTON_IDS
    try:
        import json
        midi_cc_file = tulip.root_dir() + 'user/midi_cc_file.json'
        data = json.loads(open(midi_cc_file, 'rt').read())
        SLIDER_IDS = data['sliders']
        KNOB_IDS = data['knobs']
        BUTTON_IDS = data['buttons']
        #print('MIDI CC mappings read from', midi_cc_file)
    except OSError:  # Anticipating midi_cc_file not found.
        pass
    except TypeError: # data is not a dict
        pass
    except KeyError: # data doesn't have one of the required things in it
        pass

def setup_global_midi_cc_bindings():
    """Set up the global midi control code bindings, once the code arrays are set."""
    global GLOBAL_MIDI_CC_BINDINGS
    # My default connection of MIDI CCs to sequencer/arpeggiator
    # to the Oxygen49 transport keys.
    try:
        TEMPO_KNOB = KNOB_IDS[7]  # Rightmost knob
        ARP_ON_BTN = BUTTON_IDS[9]  # C27, transport button
        ARP_HOLD_BTN = BUTTON_IDS[10]
        ARP_MODE_BTN = BUTTON_IDS[11]
        ARP_RANGE_BTN = BUTTON_IDS[12]
        
        GLOBAL_MIDI_CC_BINDINGS = {
            TEMPO_KNOB: tempo_update,
            # Some buttons send 0 on release, ignore that.
            ARP_ON_BTN: lambda x: arp_on() if x else None,
            ARP_HOLD_BTN: lambda x: arp_hold() if x else None,
            ARP_MODE_BTN: lambda x: arp_mode_next() if x else None,
            ARP_RANGE_BTN: lambda x: arp_rng_next() if x else None,
        }

    except IndexError: # custom midi cc file did not specify buttons or knobs that go this high
        print("Warning: Not enough knobs and buttons defined in midi_cc_file.json to control arp and tempo")
        GLOBAL_MIDI_CC_BINDINGS = {}


WARNED_MISSING_CHANNELS = set()
BANK_MSB_PER_CHANNEL = {}  # channel -> last CC0 bank select MSB

# This lets you set amy.override_send to midi.sysex_amy, for sending AMY messages over sysex to a connected AMYboard
def sysex_amy(m):
    # the 0x00, 0x03, 0x45 is SPSS's "MIDI manufacturer code"
    d = bytes([0xf0,0x00,0x03,0x45])+bytes(m,'ascii')+bytes([0xf7])
    #print("Bytes is %s" % str(d))
    tulip.midi_out(d)

# midi.py's own python midi callback. you can remove this if you don't want it active
def midi_event_cb(midi_message):
    """Callback that takes MIDI events not already trapped by AMY."""
    # Ignore single value messages (clock, etc) for now.
    if len(midi_message) < 2: 
        return

    message = midi_message[0] & 0xF0
    channel = (midi_message[0] & 0x0F) + 1
    control = midi_message[1]
    value = midi_message[2] if len(midi_message) > 2 else None
    #print("MIDI in:", channel, message, control, value)
    if message == 0xb0 and control in GLOBAL_MIDI_CC_BINDINGS:
        # Accept GLOBAL_MIDI_CC_BINDINGS regardless of channel.
        GLOBAL_MIDI_CC_BINDINGS[control](value)
        return  # Early exit
    synth = config.get_synth(channel=channel)
    if synth is None:
        if config.show_warnings and channel not in WARNED_MISSING_CHANNELS:
            print("Warning: No synth configured for MIDI channel %d. message was %s %s" %(channel, hex(midi_message[0]), hex(midi_message[1])))
            WARNED_MISSING_CHANNELS.add(channel)
        return  # Early exit
    # We have a populated channel.
    # Fetch the arpeggiator for this channel, or use synth if there isn't one.
    arp = config.arpeggiator_per_channel.get(channel, None)
    midinote = control
    if arp and arp.active:
        if message == 0x90:  # Note on (or note off, if vel = 0)
            vel = value / 127.
            arp.note_on(midinote, vel)
        elif message == 0x80:  # Note off.
            arp.note_off(midinote)
    if message == 0xb0 and control == 0x00:
        # Bank select MSB: remember it for the next program change (mirrors
        # amy_midi.c's instrument bank handling).
        BANK_MSB_PER_CHANNEL[channel] = value
    if message == 0xc0:  # Program change
        # AMY's C layer has already resolved this PC (bank MSB * 128 + program;
        # an unset bank stays within the current patch's block of 128, so e.g.
        # a drum synth on kit 384+ stays in the kit bank). Mirror that
        # resolution here -- passing the raw 0-127 program would clobber the
        # synth with a Juno patch.
        bank = BANK_MSB_PER_CHANNEL.get(channel)
        if bank is None:
            bank = (synth.patch >> 7) if synth.patch else 0
            if bank == 2:
                bank = 0  # 256-383 have no full PC bank; match amy_midi.c's fallback
        synth.program_change(control + (bank << 7))


MIDI_CALLBACKS = set()
# Callbacks added with with_port=True: called as fn(message, port)
MIDI_PORT_CALLBACKS = set()

# MIDI ports, as passed to with_port callbacks (same values as tulip.MIDI_PORT_*)
TRS = 0    # the TRS MIDI jack (on Tulip Desktop / Web: the selected MIDI input)
USB = 1    # USB MIDI: a USB MIDI device plugged into Tulip CC, or the computer
           # AMYboard is plugged into
LOCAL = 2  # sent by tulip.midi_local()

# Add a midi callback. fn(message) gets every incoming MIDI message (bytes).
# With with_port=True it is called as fn(message, port) instead, port being
# midi.TRS, midi.USB or midi.LOCAL, so you can tell a USB controller apart
# (or a computer) apart from your TRS MIDI network.
def add_callback(fn, with_port=False):
    (MIDI_PORT_CALLBACKS if with_port else MIDI_CALLBACKS).add(fn)

def remove_callback(fn):
    if fn in MIDI_PORT_CALLBACKS:
        MIDI_PORT_CALLBACKS.remove(fn)
    else:
        MIDI_CALLBACKS.remove(fn)

def start_default_callback():
    add_callback(midi_event_cb)

def stop_default_callback():
    remove_callback(midi_event_cb)

# Called as fn(sysex) for every incoming sysex message (bytes, F0 .. F7).
sysex_callback = None
# Called as fn(sysex, port) instead, port being midi.TRS, midi.USB or
# midi.LOCAL. Set it with set_sysex_callback(fn, with_port=True).
sysex_port_callback = None

# Set the sysex callback. With with_port=True, fn is called as fn(sysex, port),
# like add_callback(fn, with_port=True). Replaces any sysex callback already
# set; set_sysex_callback(None) clears it. Assigning midi.sysex_callback
# directly still works for fn(sysex) callbacks.
def set_sysex_callback(fn, with_port=False):
    global sysex_callback, sysex_port_callback
    if with_port:
        sysex_callback, sysex_port_callback = None, fn
    else:
        sysex_callback, sysex_port_callback = fn, None

# The midi callback sent over from C, fires all the other ones if set.
def c_fired_midi_event(is_sysex):
    if(is_sysex):
        if sysex_callback is not None or sysex_port_callback is not None:
            sp = tulip.sysex_in(True)
            if sp is not None:
                s, port = sp
                if sysex_callback is not None:
                    sysex_callback(s)
                if sysex_port_callback is not None:
                    sysex_port_callback(s, port)

    # With tulip.usb_midi_to_synth(False), USB MIDI doesn't drive midi.py's own
    # synth handling (program change, arpeggiator, global CC bindings) either.
    usb_to_synth = tulip.usb_midi_to_synth()
    mp = tulip.midi_in(True)
    while mp is not None and len(mp[0]) > 0:
        m, port = mp
        # call the other callbacks
        for c in MIDI_CALLBACKS:
            if c is midi_event_cb and port == USB and not usb_to_synth:
                continue
            c(m)
        for c in MIDI_PORT_CALLBACKS:
            c(m, port)

        mp = tulip.midi_in(True)

# Resets AMY timebase and plays the bleep
def startup_bleep():
    synth = config.get_synth(channel=16)
    if synth:
        # ticks/ms at AMY's default tempo (108 BPM, 48 PPQ) -- approximate,
        # not tempo-aware, but this always runs right after boot.
        ticks_per_ms = 108 * 48 / 60000.0
        now = amy.sequencer_ticks()
        synth.note_on(57, 1)
        synth.note_on(69, 1, ticks=round(now + 150 * ticks_per_ms))
        synth.note_off(69, ticks=round(now + 300 * ticks_per_ms))


def deferred_midi_config(t):
    # Create the global midi config structure
    global config
    config = MidiConfig(show_warnings=True)
    # Instantiate default synths
    add_default_synths()
    # Wire up the midi control routing
    setup_midi_codes()
    setup_global_midi_cc_bindings()
    tulip.midi_callback(c_fired_midi_event)
    start_default_callback()
    if tulip.board() != "AMYBOARD" and tulip.board() != "AMYBOARD_WEB":
        startup_bleep()



def setup():
    deferred_midi_config(None)

