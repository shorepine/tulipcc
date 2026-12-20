# AMYboard Accessories

Important: plug accessories into the FRONT-panel I2C jack, the side with the 3.5mm jacks, **not** the back "Tulip" I2C jack. The back jack is a separate I2C bus reserved for connecting AMYboard to a Tulip CC; accessories plugged in there will not be reachable from your code.

AMYboard has a front panel I2C port for plugging in accessories. These connect with a simple cable (GROVE connector) -- no soldering required.

The I2C bus (SCL=18, SDA=17, 400kHz) is available for connecting additional hardware:

```python
import amyboard
i2c = amyboard.get_i2c()

# Scan for connected devices
print(i2c.scan())

# Read/write registers on any I2C device
val = amyboard.read_register(addr, reg)
amyboard.write_register(addr, reg, val)
```

You can add more DACs, ADCs, displays, or sensors to expand AMYboard's capabilities.

**Note:** For the Adafruit units below, you'll need a [GROVE to Stemma QT Adapter Cable](https://www.adafruit.com/product/4528). They can be hard to find in-stock, but you can make one (or two) yourself if you have a soldering iron: Take an existing GROVE cable and an existing Stemma QT cable, cut them both in the middle, then connect the bare ends together. (Note that, for Grove cables, the SDA and SCL colors depend on manufacturer.  The ordering below should be correct, however, i.e. SCL is the "edge" cable).

|Signal|Stemma QT color|Grove color|
|--|--|--|
|GND|Black|Black|
|Vcc|Red|Red|
|SDA|Blue|White (Seeed) or Yellow (M5) or White (Adafruit)|
|SCL|Yellow|Yellow (Seeed) or White (M5) or Green (Adafruit)|


## Known compatible accessories

### Displays

 - ![Adafruit 1.5" 128x128 OLED](img/accessory_adafruit_oled.jpg)  
   [**Adafruit Grayscale 1.5" 128x128 OLED Display (STEMMA QT)**](https://www.adafruit.com/product/4741) -- A high-contrast 128x128 grayscale OLED with 16 shades of gray. AMYboard has built-in support for this display, including waveform visualization. Connects directly via the STEMMA QT cable.

   The AMYboard front panel has a sized cutout for this display, with four M2-sized nut/bolt holes that will easily attach through the bolt holes on the display as well.  We strongly recommend using spacers to make sure the screen glass doesn't press against the front panel, else it can crack (and die) when you tighten the nuts.

 - **20x4 / 16x2 character LCDs with a PCF8574 I2C backpack** (e.g. the Freenove "I2C IIC LCD 2004") -- Use `amyboard.lcd()`. The Freenove 2004 works plugged straight into the 3.3V front port once its contrast pot is turned up. See [Character LCDs](lcd.md) for the pin order (count from the GND wire, not by colour) and for what to do with panels that need 5V. The `lcd_status` sketch shows the patch name, filter and last note on one.

 - [**Generic SH1107 128x128 OLED displays (I2C)**](https://www.amazon.com/HiLetgo-SH1107-128x128-Display-Module/dp/B0CFF17DGH/) -- Many available generic displays based on the SH1107 or SSD1327 will work out of the box on AMYboard. If one goes dark when you add encoders or other I2C accessories, [see the FAQ](faq.md#my-generic-sh1107-oled-stops-working-when-i-add-encoders-or-other-i2c-accessories): the common `GME128128-01-IIC` board needs two resistors shorted.
   
```python
import amyboard

# Initialize the display (auto-detects SSD1327 or SH1107)
amyboard.init_display()

# Draw text (x, y, color 0-255)
amyboard.display.text("Hello!", 0, 0, 255)
amyboard.display.text("AMYboard", 0, 16, 128)
amyboard.display_refresh()

# Draw shapes
amyboard.display.fill_rect(10, 40, 50, 20, 200)
amyboard.display.hline(0, 70, 128, 255)   # horizontal line: x, y, width, color
amyboard.display.vline(64, 0, 128, 255)   # vertical line: x, y, height, color
amyboard.display_refresh()

# Rotate the OLED (sh1107 only).  One of 0, 90, 180, 270 degrees.
amyboard.set_display_rotation(90)

# Show a live waveform visualization
amyboard.draw_waveform()
```

### Rotary encoders

AMYboard supports four different rotary-encoder accessories (described below). They
have different encoder counts, LED layouts, and I2C protocols, so the easiest way to
use any of them — and to write a sketch that runs unchanged on whichever one you have
(or in the web simulator) — is the unified `amyboard.encoder()` API. It autodetects
the connected device and gives you one consistent interface:

```python
import amyboard

enc = amyboard.encoder()   # autodetect everything that's connected
print(enc.type)            # "adafruit_single", "adafruit_quad", "adafruit_ano",
                           # "m5stack", "web", "multi" (mixed types), or None
print(enc.devices)         # each attached device as (type, i2c_address)
print(enc.encoders)        # total number of encoders across all attached devices
print(enc.buttons)         # total number of buttons (>= enc.encoders)
print(enc.leds)            # total number of addressable LEDs

for i in range(enc.encoders):
    pos = enc.read(i)          # cumulative position, starts at 0
    pressed = enc.button(i)    # True while the push button is held
    if i < enc.leds:
        enc.led(i, 0, 64, 0)   # light LED i dim green (r, g, b, each 0..255)

enc.reset()                # zero every encoder back to 0 (or enc.reset(i) for just one)
enc.switch()               # M5Stack toggle-switch state (False on other devices)
```

**Multiple encoder boards on one bus.** The Adafruit breakouts have address
jumpers (single: up to 8 boards at 0x36–0x3D, quad: up to 8 at 0x49–0x50, ANO: up
to 16 at 0x49–0x58), and
`amyboard.encoder()` finds *every* attached device and presents them as one
`Encoder` with a flat index space. Indices run across devices in a fixed order —
M5Stack first, then quads, ANOs, singles, each by ascending I2C address — so two
single encoders at 0x36 and 0x37 give `enc.encoders == 2`, with the 0x36 board as
encoder 0. To bind exactly one specific board instead, pass its address (and
optionally the type):

```python
enc_a = amyboard.encoder(addr=0x36)   # just the board at 0x36
enc_b = amyboard.encoder(addr=0x37)   # just the board at 0x37
```

**Inverted encoders.** Some encoder hardware revisions count the "wrong" way
(clockwise decrements). Pass `invert=True` to flip the direction every `read()`
reports, or set it per encoder:

```python
enc = amyboard.encoder(invert=True)   # flip every encoder
enc.invert(True, 2)                   # ...or flip just encoder 2
enc.invert(False)                     # back to the hardware's native direction
```

**More buttons than encoders.** Most boards have one push button per encoder, so
`enc.button(i)` pairs with `enc.read(i)`. The ANO navigation encoder is the
exception — one encoder, five switches — so its buttons occupy five slots in the
flat index space and `enc.buttons` is larger than `enc.encoders`.

**Boards that share an address.** The ANO adapter and the quad breakout both
answer at 0x49 out of the box, so autodetection identifies each seesaw board by
the product ID its firmware reports rather than by address alone. If an accessory
isn't picked up, or is picked up as the wrong board, ask what's on the bus:

```python
>>> amyboard.scan_i2c()
0x3c  -                OLED display
0x49  adafruit_ano     seesaw board, firmware product 5740
0x58  -                GP8413 CV output DAC (on-board, not probed)
```

If some *other* seesaw board on your bus is being picked up as an encoder, leave
its address out of the scan:

```python
enc = amyboard.encoder(exclude=(0x49,))
```

**Teaching AMYboard a new seesaw board.** For a seesaw accessory this firmware
doesn't know about yet, register it from your sketch — no firmware rebuild:

```python
amyboard.register_seesaw_device("my_board", product_id=1234,
                                addrs=range(0x49, 0x51),
                                encoders=2, button_pins=(1, 2))
enc = amyboard.encoder()      # now finds it, and reports type "my_board"
```

`product_id` is the number the board's seesaw firmware reports — Adafruit's
product number, which their `simpletest` examples print. `button_pins` and
`neopixel_pin` are seesaw pin numbers, as in Adafruit's own example code.

If no encoder is attached `enc.encoders` is 0 and every method returns a safe default,
so sketches still run. The per-device functions documented below still work for
advanced use, but new code should prefer `amyboard.encoder()`.

 - ![Adafruit STEMMA QT Rotary Encoder](img/accessory_adafruit_encoder.jpg)  
   [**Adafruit I2C STEMMA QT Rotary Encoder Breakout**](https://www.adafruit.com/product/5880) -- A single rotary encoder with push button and NeoPixel LED, running seesaw firmware over I2C. Supports up to 8 on one I2C bus via address jumpers. AMYboard has built-in Python support for reading encoder position and button state.

```python
import amyboard

# Read encoder position (0-3)
pos = amyboard.read_encoder(encoder=0)

# Initialize and read encoder push buttons
amyboard.init_buttons()
buttons = amyboard.read_buttons()
# Returns tuple of 4 booleans (True = pressed)

# Drive the single on-board NeoPixel. The defaults target the Quad
# breakout, so pass the 5880's seesaw address (0x36) and NeoPixel pin (6).
amyboard.init_neopixels(num=1, pin=6, seesaw_dev=0x36)
amyboard.set_neopixel(0, 0, 64, 0, seesaw_dev=0x36)  # dim green
amyboard.show_neopixels(seesaw_dev=0x36)

# Monitor all encoders on the OLED display
amyboard.monitor_encoders()
```

 - ![Adafruit QT Quad Rotary Encoder](img/accessory_adafruit_quad_encoder.jpg)  
   [**Adafruit I2C QT Quad Rotary Encoder Breakout**](https://www.adafruit.com/product/5752) -- Four rotary encoders with built-in push buttons and one RGB NeoPixel per encoder on a single I2C breakout, running seesaw firmware. AMYboard has built-in support via `read_encoder()`, `init_buttons()`, `read_buttons()`, and `init_neopixels()`/`set_neopixel()`/`show_neopixels()`.

```python
import amyboard

# Read any of the 4 encoders (0-3)
pos = amyboard.read_encoder(encoder=0)

# Initialize and read all 4 push buttons
amyboard.init_buttons()
buttons = amyboard.read_buttons()
# Returns list of 4 booleans (True = pressed)

# Drive the 4 on-board NeoPixels (one per encoder).
# Defaults match this breakout (num=4, pin=18, seesaw_dev=0x49).
amyboard.init_neopixels()
amyboard.set_neopixel(0, 64, 0, 0)   # encoder 0 -> dim red
amyboard.set_neopixel(1, 0, 64, 0)   # encoder 1 -> dim green
amyboard.set_neopixel(2, 0, 0, 64)   # encoder 2 -> dim blue
amyboard.set_neopixel(3, 32, 32, 0)  # encoder 3 -> dim yellow
amyboard.show_neopixels()            # latch staged colors to the LEDs
```

 - [**Adafruit ANO Rotary Navigation Encoder to I2C Adapter**](https://www.adafruit.com/product/5740) -- A scroll-wheel rotary encoder ringed by a five-way navigation switch (select, up, left, down, right), running seesaw firmware. No LEDs. It ships at 0x49 — the same address as the quad breakout — and four address jumpers take it up to 0x58, so up to 16 can share the bus. Use `amyboard.encoder()`; its five switches are buttons 0–4 of that device:

```python
import amyboard

enc = amyboard.encoder()               # or amyboard.encoder(type="adafruit_ano")
pos = enc.read(0)                      # scroll-wheel position
if enc.button(amyboard.ANO_SELECT):    # ANO_SELECT/UP/LEFT/DOWN/RIGHT == 0..4
    print("center pressed")
```

 - ![M5Stack 8-Encoder Unit](img/accessory_m5_8encoder.jpg)  
   [**M5Stack 8-Encoder Unit (STM32F030)**](https://shop.m5stack.com/products/8-encoder-unit-stm32f030) -- Eight rotary encoders with RGB LEDs and a toggle switch, all on one I2C unit. Great for controlling multiple synth parameters at once. Use `amyboard.encoder()` (above) for portable code, or the lower-level `m5_8encoder` module directly:

```python
import m5_8encoder

# Cumulative position of each encoder (-2**31 to +2**31)
positions = m5_8encoder.read_all_counters()

# Push-button state for each encoder. The register is active-low:
# 0 = pressed, 1 = up. (amyboard.encoder().button(i) normalizes this to
# True == pressed.)
buttons = m5_8encoder.read_all_buttons()

# Toggle switch on the side (0 or 1)
switch = m5_8encoder.read_switch()

# Light up encoder 0's LED red
m5_8encoder.set_led(0, bytes([255, 0, 0]))
```

### Knobs and joysticks

 - ![M5Stack 8-Angle Unit](img/accessory_m5_8angle.jpg)  
   [**M5Stack 8-Angle Unit**](https://shop.m5stack.com/products/8-angle-unit-with-potentiometer) -- Eight potentiometer knobs on one I2C unit. Each knob reads as a float 0.0--1.0.

```python
import m58angle

# Read knob 0 (range 0.0 to 1.0)
val = m58angle.get(0)

# Map all 8 knobs to AMY synth parameters
import amy
for ch in range(8):
    amy.send(osc=ch, amp=m58angle.get(ch))
```

 - [**Adafruit NeoSlider I2C QT Slide Potentiometer with 4 NeoPixels**](https://www.adafruit.com/product/5295) -- A 75mm slide potentiometer with four NeoPixels under it, running seesaw firmware. It runs at 3.3V, so it plugs straight into the front port with a Grove-to-STEMMA-QT cable. Use `amyboard.slider()`, which finds it at its default address 0x30 (or anywhere up to 0x3B) by its seesaw product ID. A board jumpered to 0x3C-0x3F, or a second slider, needs `addr=`. NeoSliders are never mistaken for rotary encoders by `amyboard.encoder()`.

```python
import amyboard, amy

s = amyboard.slider()        # s.available is False if none was found
s.value()                    # 0.0 .. 1.0   (amyboard.slider(invert=True) flips it)
s.cc()                       # 0 .. 127
s.fill(0, 0, 40)             # all four NeoPixels, applied now
s.pixel(0, 255, 0, 0); s.show()

# In a sketch: the slider sweeps channel 1's filter cutoff, 100 Hz .. 6.4 kHz
def loop(tick):
    if tick % (amyboard.TICKS_PER_STEP * 4) == 0:   # every 8th note
        amy.send(synth=1, osc=0, filter_freq=100 * 64 ** s.value())
```

 - ![M5Stack I2C Joystick](img/accessory_m5_joystick.jpg)  
   [**M5Stack I2C Joystick**](https://shop.m5stack.com/products/i2c-joystick-unit-v1-1-mega8a) -- Two-axis analog stick with a push-button.

```python
import m5joy

# Returns (x, y, button) -- x and y are 0.0..1.0, button is 0/1
x, y, btn = m5joy.get()
```

### Analog I/O (DAC, ADC, CV)

These units pair well with AMYboard's CV outputs for driving modular gear, or for reading sensors. See [Modular Synth Setup](modular.md) for more on CV.

 - ![Mabee DAC GP8413](img/accessory_mabee_dac.jpg)  
   [**Mabee DAC (GP8413, dual channel up to 10V)**](https://www.makerfabs.com/mabee-dac-gp8413.html) -- Two CV outputs per unit. Several units share the bus once each has its own address.

```python
import mabeedac

# Set channel 0 to 5.0 V
mabeedac.set(5.0, channel=0)
mabeedac.set(2.5, channel=1)
```

   **More than one DAC.** Channels 0 and 1 are the first unit, 2 and 3 the second, and so on. On AMYboard the units are expected at these addresses, in this order:

   | Channels | Address | A0 | A1 | A2 |
   |----------|---------|----|----|----|
   | 0, 1     | 0x59 (as shipped) | high | low | low |
   | 2, 3     | 0x5A | low  | high | low |
   | 4, 5     | 0x5B | high | high | low |
   | 6, 7     | 0x5C | low  | low  | high |

   0x5D, 0x5E and 0x5F follow the same pattern (address = 0x58 + A0 + 2×A1 + 4×A2), for up to seven units. To use other addresses, list them yourself: `mabeedac.addrs = (0x59, 0x5B, 0x5D, 0x5F)` needs only solder bridges added, with nothing removed.

   **Never set an external DAC to 0x58 on an AMYboard.** That is the address of AMYboard's own CV output DAC, which is the same chip, so the two would answer together. `mabeedac` leaves 0x58 out on AMYboard for that reason.

   The address is set by solder straps on the back of the board. On the Mabee DAC V1.1 [schematic](https://github.com/Makerfabs/Mabee/tree/main/Mabee_DAC_GP8413/hardware), A0 is held high by R3 (fitted), with an empty R4 footprint to ground; A1 and A2 are held low by R11 and R13, with empty R5 and R12 footprints to the supply pin. Bridge R5 to set A1 high, or R12 to set A2 high; for A0 low, remove R3 and bridge R4. Check the result with `amyboard.scan_i2c()`, which lists each DAC it finds. Connect accessories with the AMYboard powered off.

 - ![M5Stack DAC2 Unit](img/accessory_m5_dac2.jpg)  
   [**M5Stack DAC2 Unit (GP8413, dual channel up to 10V)**](https://shop.m5stack.com/products/dac-2-i2c-unit-gp8413) -- Same chip as the Mabee DAC, in an M5 enclosure. Channels and addresses work as for the Mabee DAC above, including keeping it off 0x58.

```python
import m5dac2

m5dac2.set(7.5, channel=0)
m5dac2.set(0.0, channel=1)
```

 - ![M5Stack DAC Unit](img/accessory_m5_dac.jpg)  
   [**M5Stack DAC Unit (single channel, up to 3.3V)**](https://shop.m5stack.com/products/dac-unit) -- One 12-bit output, 0--3.3V.

```python
import m5dac

m5dac.set(1.65)  # half-scale
```

 - ![M5Stack ADC Unit](img/accessory_m5_adc.jpg)  
   [**M5Stack ADC Unit (ADS1100, up to 12V)**](https://shop.m5stack.com/products/adc-i2c-unit-v1-1-ads1100?variant=44321440399617) -- Read external voltages (e.g. a CV input) up to 12V.

```python
import m5adc

volts = m5adc.get()
print(volts)
```

### General-purpose I/O

 - ![M5Stack Extend I/O Unit](img/accessory_m5_extend.jpg)  
   [**M5Stack Extend I/O Unit (PCA9554PW)**](https://shop.m5stack.com/products/official-extend-serial-i-o-unit) -- 8 GPIO pins over I2C, each configurable as input or output.

```python
import m5extend

# Configure pin 0 as output, drive it high
m5extend.set_pin_mode(0, False)   # False = output
m5extend.write_pin(0, True)

# Configure pin 1 as input, read it
m5extend.set_pin_mode(1, True)    # True = input
state = m5extend.read_pin(1)
```

### Clocks

 - ![M5Stack 7-Segment Digi-Clock Unit](img/accessory_m5_digiclock.jpg)  
   [**M5Stack 7-Segment Digi-Clock Unit**](https://shop.m5stack.com/products/red-7-segment-digit-clock-unit) -- Four red 7-segment digits over I2C. Pass a 4-character string.

```python
import m5digiclock

m5digiclock.set("1234")
m5digiclock.set("AMY ")
```

## Connecting accessories

All accessories plug into the front panel I2C port. You can daisy-chain multiple I2C devices together.

```python
import amyboard

# Scan the I2C bus to see connected accessories
i2c = amyboard.get_i2c()
print(i2c.scan())
```




See [Using Python](python.md) and [Modular Synth Setup](modular.md) for more on using I2C devices with AMYboard.

[Back to Getting Started](README.md)
