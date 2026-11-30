# Character LCDs (20x4 / 16x2 over I2C)

AMYboard can drive the common HD44780-style character LCDs that come with a
PCF8574 I2C "backpack" soldered to the back. One example is the Freenove
"I2C IIC LCD 2004" (20 columns x 4 rows), and the same modules are sold as
"LCD2004 I2C", "LCD1602 I2C" and so on. The backpack has four pins (GND, VCC,
SDA, SCL), a blue contrast potentiometer, and a backlight jumper.

## Wiring

Plug the LCD into the **front-panel I2C port** (the Grove jack on the same
side as the 3.5mm jacks), the same port the OLED and encoders use. The back
"Tulip" port is a different bus.

The front port provides **3.3V only**: pin 3 is the board's +3V3 rail, and
the bus has 5.1k pull-ups to 3.3V on the board (AMYboard v1.4/v1.5
schematics, `I2C_HOST`).

### Try a direct connection first

The Freenove 2004 has been tested plugged straight into the front port and
powered from its 3.3V. It works there, but the contrast pot has to be turned
a long way from its factory setting. **A lit backlight with no characters
almost always means the contrast is wrong.** Turn the blue pot on the back
slowly through its whole range (it can take many turns) until the text
appears.

| AMYboard front I2C (Grove) | LCD backpack |
|----------------------------|--------------|
| pin 4: GND                 | GND          |
| pin 3: 3V3                 | VCC          |
| pin 2: SDA                 | SDA          |
| pin 1: SCL                 | SCL          |

**Count the pins from the GND wire, not by colour.** Grove cable colours
differ by maker. On a Seeed-style cable white is SDA, but on an M5Stack-style
cable yellow is SDA. Starting from the black GND wire, the order is GND, 3V3
(red), SDA, then SCL on the outer edge. If `amyboard.scan_i2c()` doesn't list
0x27 or 0x3F while the backlight is on, SDA and SCL are probably swapped.

Powered this way, the backpack's own SDA/SCL pull-ups go to 3.3V, which is
safe for the board.

### If it stays blank: 5V through a level shifter

Some panels can't produce enough contrast at 3.3V. The glass wants about
4.5V, so the screen stays blank at every pot setting. Those panels need 5V,
and AMYboard has no 5V on any connector. The ESP32-S2's I2C pins are **not
5V tolerant**. Powered from 5V, the backpack's pull-ups (often 4.7k) would
pull the shared bus to 5V and could damage the ESP32 and the CV ADC/DAC.
A PCF8574 running at 5V also needs at least 3.5V to see a logic high.

Use a bidirectional I2C level shifter (the BSS138 MOSFET kind, for example
Adafruit #757 or SparkFun BOB-12009) and a separate 5V supply for the LCD
(a USB charger, or the 5V pin of a USB breakout):

| AMYboard front I2C (Grove)  | Level shifter | 5V side              | LCD backpack |
|-----------------------------|---------------|----------------------|--------------|
| GND (pin 4)                 | GND           | GND of the 5V supply | GND          |
| 3V3 (pin 3)                 | LV            | +5V of the 5V supply | VCC          |
| SDA (pin 2)                 | LV1 ↔ HV1     |                      | SDA          |
| SCL (pin 1)                 | LV2 ↔ HV2     |                      | SCL          |

All grounds must be connected together. The backpack's 5V pull-ups then sit
on the shifter's 5V side, where they belong.

**Never** connect the backpack's VCC to 5V while its SDA/SCL go directly to
AMYboard.

### Address

PCF8574 backpacks ship at **0x27**. Modules using the PCF8574A chip ship at
**0x3F**. `amyboard.lcd()` checks both. If the A0-A2 jumpers have been
bridged, the address is 0x20-0x26 (PCF8574) or 0x38-0x3E (PCF8574A). Pass it
in explicitly in that case, but avoid 0x3C/0x3D, where the OLED lives.
`amyboard.scan_i2c()` lists what is on the bus and labels 0x27 and 0x3F as
LCDs.

### Bus speed

AMYboard's I2C bus runs at 400kHz, shared with the CV chips. The PCF8574
datasheet only promises 100kHz, but these modules commonly work at 400kHz.
If characters come out garbled or in the wrong places, check the wiring, the
level shifter (if any) and the cable length first. Don't re-init the bus at a lower
speed from a sketch: that reinstalls the I2C driver while the CV task may be
using it.

## Using it from Python

```python
import amyboard

lcd = amyboard.lcd()             # auto-detect 0x27 / 0x3F, 20x4
# lcd = amyboard.lcd(addr=0x26)  # re-jumpered module
# lcd = amyboard.lcd(cols=16, rows=2)  # 1602 module

lcd.line(0, "Hello AMYboard")    # whole row, padded/clipped to the width
lcd.line(1, "centered", align="center")
lcd.move_to(0, 3)                # column, row
lcd.putstr("x=%d" % 42)          # write at the cursor
lcd.show()                       # send only the characters that changed

lcd.clear(); lcd.show()          # blank the screen
lcd.backlight(False)             # immediate
lcd.init()                       # re-init after unplugging/replugging the module
```

The drawing calls only change an in-memory copy of the screen. `show()`
compares it with what the panel already shows and sends just the changed
characters. On AMYboard these bytes go through the same background I2C queue
the OLED uses, in transactions of about 2.8ms or less, so `show()` returns
right away and the CV input/output chips sharing the bus are never locked out
for long. Calling `show()` from `loop()` a few times a second is cheap. A
screen where nothing changed sends nothing.

If no LCD answers, and always on the web and VCV simulators, `amyboard.lcd()`
prints a note and returns a "virtual" LCD that keeps the text but sends
nothing. Code written for the LCD still runs. `lcd.available` tells you which
kind you have, and `lcd.text()` returns the current rows as strings.

Only plain ASCII is shown. Other characters appear as `?`. These modules'
built-in character ROM shows `\` as ¥ and `~` as →.

## Example sketch: `lcd_status`

The `lcd_status` sketch
([`tulip/amyboardweb/sketches/lcd_status.py`](../../tulip/amyboardweb/sketches/lcd_status.py))
turns a 20x4 LCD into a status screen for live play:

```
001 A11 Brass Set 1      <- channel-1 patch number and name
Cut   200Hz Res 0.70     <- channel-1 filter cutoff / resonance
Note C#4  vel 100        <- last note played on channel 1
CC74=64      Bar 12.3    <- last MIDI CC received, sequencer bar.beat
```

The patch line follows MIDI program changes on channel 1, including bank
select. Its starting value comes from the sketch's knobs (the default patch is
257). The filter values are read back from AMY, so they follow MIDI CCs
(CC74 is cutoff and CC71 is resonance on the default patch) and the AMYboard
Online knobs. The screen updates about 7 times a second. Without an LCD, the
first 16 columns are mirrored to the OLED or the simulator screen.
