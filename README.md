# Sendspin node (ESPHome)

[`sendspin-node.yaml`](sendspin-node.yaml) is a [Sendspin](https://esphome.io/components/sendspin/) player for
Music Assistant: a 38-pin ESP32-WROVER devkit on the ESP32 HA Proto carrier board (v3), with an I2S DAC module
wired to it. The I2S pins are the ones the 2022 audio art boards used
([audio-art-esp32-mesh](https://github.com/somebox/audio-art-esp32-mesh), `src/main.cpp`), three adjacent pins on
the devkit's header. The carrier isn't published; without it, wire the DAC straight to the devkit's pins, and
give the LED and the WS2812 output their own MOSFET and 3.3 V to 5 V buffer.

Two nodes are built, on the same base firmware:

| Node                   | ESP32                                                           | DAC                   | Extra                     |
| ---------------------- | --------------------------------------------------------------- | --------------------- | ------------------------- |
| `sendspin-node-dfce28` | WROVER devkit, ESP32-D0WD rev 1.0, 8 MB PSRAM                   | PCM5102               | [clock](#clock), [LED strip and 12 V light](#led-strip-and-12-v-light) |
| `sendspin-node-206ad8` | WROVER-IE devkit, ESP32-D0WD-V3 rev 3.0, 8 MB flash, 8 MB PSRAM | CJMCU-1334 (UDA1334A) | [LED matrix](#led-matrix) |

Each config is the base, `sendspin-node.yaml`, plus packages from [`packages/`](packages). A package's
substitutions (pins, the number of LEDs, their colour order, names) can be set in the config that includes it.

| Config                                                               | Adds to the base                                         | Runs on |
| -------------------------------------------------------------------- | -------------------------------------------------------- | ------- |
| [`sendspin-node.yaml`](sendspin-node.yaml)                           | nothing                                                  |         |
| [`sendspin-node-clock.yaml`](sendspin-node-clock.yaml)               | `clock`                                                  |         |
| [`sendspin-node-led-strip.yaml`](sendspin-node-led-strip.yaml)       | `led-strip`, with the 4×4 matrix's layout                | 206ad8  |
| [`sendspin-node-clock-strip.yaml`](sendspin-node-clock-strip.yaml)   | `clock`, `led-strip` (30 LEDs) and `pwm-light`           | dfce28  |
| [`sendspin-node-syslog.yaml`](sendspin-node-syslog.yaml)             | its log over UDP syslog ([Reading a node's log](#reading-a-nodes-log)) | for debugging |

## Wiring

Both DACs take the same five wires from the carrier: 5V, GND, and GPIO27 (bit clock), GPIO26 (word select) and
GPIO25 (data). Their pins are in a different order and their control pins work differently, so wire each by its
own table.

### PCM5102

| PCM5102 pin   | To                     | Why                                                               |
| ------------- | ---------------------- | ----------------------------------------------------------------- |
| VIN           | 5V                     | the module's own regulators make 3.3 V for the DAC                |
| GND           | GND                    |                                                                   |
| BCK           | GPIO27                 | bit clock                                                         |
| LRCK          | GPIO26                 | word select                                                       |
| DIN           | GPIO25                 | data                                                              |
| SCK           | GND                    | no master clock: the PCM5102 derives it from BCK                  |
| H1L (FLT)     | L                      | normal-latency filter                                             |
| H2L (DEMP)    | L                      | de-emphasis off                                                   |
| H3L (XSMT)    | **H**                  | soft mute off. Left open or low, the DAC stays silent             |
| H4L (FMT)     | L                      | I2S format                                                        |

The H1L–H4L solder jumpers are on the back of the module; on many of these modules they come open.

### CJMCU-1334 (UDA1334A)

A clone of Adafruit's UDA1334A breakout, with a 3.5 mm line-out jack.

| CJMCU-1334 pin                      | To      | Why                                                          |
| ----------------------------------- | ------- | ------------------------------------------------------------ |
| VIN                                 | 5V      | the module's regulator makes 3.3 V                           |
| GND                                 | GND     |                                                              |
| BCLK                                | GPIO27  | bit clock                                                    |
| WSEL                                | GPIO26  | word select                                                  |
| DIN                                 | GPIO25  | data                                                         |
| 3VO                                 | nothing | the regulator's 3.3 V output                                 |
| SCLK, PLL, SF0, SF1, DEEM, **MUTE** | **GND** | audio mode, I2S format, no de-emphasis, not muted            |

On the long row the labels alternate above and below the pins. From the VIN end the order is VIN, 3VO, GND,
WSEL, DIN, BCLK, Lout, AGND, Rout. The short row, from the jack end, is DEEM, PLL, SF0, MUTE, SF1, SCLK.

What went wrong on the first build (2026-11-07):

- **SCLK is not the bit clock.** It is the system-clock input for the chip's video mode. The bit clock goes to
  BCLK on the long row. With word select on SCLK and WSEL left open, the DAC was silent.
- **MUTE high mutes**, the opposite of the PCM5102's XSMT.
- **Ground all six control pins.** Adafruit's board pulls them low with resistors. On this clone, with them left
  open, the DAC played white noise; with all six on GND it played cleanly.

## Carrier pins

| Function              | GPIO           | On the HA Proto                     | In this firmware                     |
| --------------------- | -------------- | ----------------------------------- | ------------------------------------ |
| I2S to the DAC        | 27, 26, 25     | devkit header / test pads           | speaker, 48 kHz 16-bit stereo        |
| PWM D                 | 33             | J8 bridged, MOSFET to HVCC          | `Red LED`, lit while playing, on 206ad8; the 12 V `Light` on dfce28; PWM at 40 kHz |
| Status LED            | 32             | test pad                            | dfce28's yellow `Status LED`, lit while playing |
| Button                | 0              | SW1 (also the devkit's BOOT)        | play/pause                           |
| PWM C / WS2812 out    | 5              | J7 / J11 (both bridged now)         | `LED Strip`: a 4×4 matrix on 206ad8 ([LED matrix](#led-matrix)), 30 LEDs on dfce28 |
| I2C                   | SDA 21, SCL 22 | 3.3 V and 5 V headers, 4.7 kΩ pull-ups | the clock on dfce28 ([Clock](#clock)); free on 206ad8 |
| SPI                   | CLK 18, MOSI 23, MISO 19, CS 5 | H6 via the 74HCT125, J1–J4 | free                                 |
| PWM A / PWM B         | 16 / 17        | J5 / J6                             | **unusable on a WROVER** (PSRAM)     |

Notes from the carrier's netlist:

- **GPIO16 and GPIO17 are the WROVER's PSRAM lines**, so PWM A and B can't use them. With J5 and J6 bridged the
  PSRAM still came up (8 MB, first boot on 2026-11-06), so this devkit probably leaves those header pins
  unconnected, as Espressif's WROVER devkits do. Either way PWM A and B do nothing useful. To use them, open J5/J6
  and wire the jumper's IN pad to a free GPIO (4, 13, 14 or 32).
- **The SPI header can't read.** The 74HCT125 drives all four lines toward the header, MISO included, so a
  device's MISO fights the buffer. For an SD card, wire MISO straight to GPIO19 and leave J4 open, or use the
  GPIO test pads directly.
- **GPIO5 feeds PWM C, the WS2812 output and SPI CS.** Bridge only one of J7, J11, J1.
- Spare outputs: 2, 4, 13, 14, 15, 32 (dfce28's status LED). Avoid 6–11 (flash), 1/3 (USB serial), 12
  (flash-voltage strap) and 34–39 (input only).

## Flashing

```bash
uv tool install esphome
esphome run sendspin-node.yaml --device /dev/cu.usbserial-XXXX
```

The first flash has to go over USB; after that, `--device sendspin-node-XXXXXX.local` (or its IP address, if the
Mac doesn't resolve the name) flashes it over Wi-Fi.
There are no secrets in the config. Give it Wi-Fi with Improv Serial at
[web.esphome.io](https://web.esphome.io) ("Connect to Wi-Fi"), or join its `sendspin-node-XXXXXX` hotspot (no
password; the suffix is the end of its MAC address) and use the captive portal. Home Assistant then finds it and sets its API key when you adopt it.

**USB.** Plug the devkit straight into the Mac. Through a USB 3.2 hub, dfce28's port showed up but carried no
data: esptool got "No serial data received" even with the chip held in its bootloader. On the Mac's own port it
connected and reset the chip at once. macOS has the drivers built in; no Silicon Labs or WCH download is needed,
and installing one next to Apple's can make them fight over the chip. Checked on macOS 27.2:

| USB chip                      | Found on                                  | USB ID      | macOS driver                    |
| ----------------------------- | ----------------------------------------- | ----------- | ------------------------------- |
| CP2102, CP2102N, CP2104       | ESP32-DevKitC and most WROVER devkits     | `10c4:ea60` | AppleUSBSLCOM                   |
| CP2105                        | a few boards                              | `10c4:ea70` | AppleUSBSLCOM                   |
| CH340, CH341                  | cheap clones                              | `1a86:7523` | AppleUSBCHCOM                   |
| CH9102F                       | newer clones                              | `1a86:55d4` | AppleUSBCHCOM                   |
| CH343P                        | some newer boards                         | `1a86:55d3` | not in AppleUSBCHCOM's list; may need WCH's driver |
| FTDI FT232 and relatives      | older boards, USB-serial adapters         | `0403:6001` | AppleUSBFTDI                    |
| the chip's own USB (S2/S3/C3/C6) | boards without a USB-serial chip       | `303a:1001` | AppleUSBCDC                     |

A USB flash keeps the node's settings: ESPHome's image covers the first 1.4 MB (bootloader, partition table,
boot slot and the first app slot), and the settings partition (Wi-Fi, Home Assistant's API key, the Sendspin
pairing) is at 0x390000. Flashed that way on 2026-11-15, dfce28 rejoined Wi-Fi, Home Assistant and Music Assistant
without being set up again.

## Music Assistant

Sendspin players show up in Music Assistant on their own once they are on the network (Music Assistant 2.11 or
newer). The ESP32 needs TCP port 8928 reachable and mDNS not blocked.

**AirPlay** comes from Music Assistant, not the ESP32: add the **AirPlay Receiver** plugin (Settings → Plugins)
and add this player under "Connected players". The plugin advertises one AirPlay receiver per connected player,
so a player that isn't in that list doesn't show up; once added it appears on iPhones and Macs as "Sendspin Node
XXXXXX | Music Assistant". Music Assistant converts the AirPlay stream, and the node receives it as 48 kHz FLAC,
the same as anything else Music Assistant plays. Expect a few seconds' delay on play and pause.

**Several rooms:** group the speakers in Music Assistant (this player's companion speakers, or a group player)
and send AirPlay to this one receiver. Picking several "| Music Assistant" AirPlay targets on the Mac at once
plays, but out of sync: each receiver is its own stream in Music Assistant. A Music Assistant group plays in sync.

**Radio and other live sources:** on 2.4 GHz Wi-Fi, radio skips now and then while a local file does not skip at
all. Measured on a node on 2026-12-11: both reach the node 5 to 8 seconds ahead of play time, but radio arrives at
times in lumps of up to a second, and nearly every skip follows such a lump. The speaker's `buffer_duration`
is 500 ms for that reason: at 100 ms the nodes skipped about once a minute on radio; at 500 ms, twice in 47
minutes that evening and once in 40 minutes on 2026-12-13. Asking Music Assistant to send further ahead
(`min_buffer_ms` 2000 in place of the library's 500) made no difference and is not in the config. The
measurements are under 2026-12-11 and 2026-12-13 in [LED strip and 12 V light](#led-strip-and-12-v-light).

Tested 2026-11-07 with Home Assistant 2026.11.0 and Music Assistant 2.11.0b8: playback from Music Assistant and
AirPlay from a Mac, with track changes and grouping, for about 30 minutes without a crash or a dropped connection.

## LED matrix

`sendspin-node-206ad8` drives a 4×4 WS2812 matrix: data from GPIO5 through a separate 3.3 V to 5 V level shifter,
VCC on 5 V, and a 470 µF capacitor at the LED output. Its first LED, the one the data reaches first, is bottom
left; the chain snakes up row by row and ends top left. (It drove a 34-LED strip before; with that strip's VCC on
3.3 V and the data wired straight to GPIO5 it stayed dark.) The carrier's WS2812 output (CN9, GPIO5 through J11
and its own 3.3 V to 5 V buffer) would do the level shifter's job.
[`sendspin-node-led-strip.yaml`](sendspin-node-led-strip.yaml) is `sendspin-node.yaml` plus
[`packages/led-strip.yaml`](packages/led-strip.yaml) (the light and its effects) and the matrix's bands and layout.
It needs ESPHome 2026.11 for the light's current limit:

```bash
esphome run sendspin-node-led-strip.yaml --device sendspin-node-206ad8.local
```

Open J7, or PWM C's MOSFET switches with the data. The matrix is the `LED Strip` light in Home Assistant, with
four effects that follow the music, two tests and a rainbow:

| Effect         | Shows                                                                                              |
| -------------- | -------------------------------------------------------------------------------------------------- |
| Music Spectrum | four bars from the bottom row, bass (red) on the left to treble (blue), with a falling peak dot     |
| Music Ripple   | the music's colour (bass red, mids green, treble blue) appears in the middle and moves out          |
| Music Energy   | red, green and blue reach out from the middle as far as the bass, mids and treble are loud          |
| Music Beat     | a flash from the middle on each kick or onset, in the music's colour at that moment                 |
| Matrix Test    | red, green, blue and white rows from the top; a dark dot reads along each row, top row first        |
| Wiring Test    | the LEDs in data order: first red, second green, last blue, and a white dot stepping along the chain |

**How the effects follow the music.** They follow the practice of WLED's sound-reactive effects and of
scottlawsonbc's audio-reactive-led-strip (reviewed 2026-11-15; Ripple and Energy are the latter's Scroll and
Energy). All bands share one gain: each is shown within a 24 dB window whose top follows the loudest band, rising
at once and falling 2.5 dB a second, so the spectrum keeps its shape and a quiet band looks quiet. `band_tilt`
adds a fixed amount to each band first (9, 3, 0 and 3 dB): Music Assistant's spectrum is A-weighted, which puts
the bass far below the mids, and WLED evens its bands out the same way. Bands under −50 dB are gated off. Music
Assistant already smooths each band on the way up (over about 65 ms); the node adds a 120 ms fall. The bands are
60 Hz to 8 kHz on a log scale (60, 204, 693, 2355 and 8000 Hz): on 15 minutes of recorded 1940s big band, the
spectrum below 85 Hz and above 11 kHz sat at Music Assistant's −60 dB floor nearly all the time. With these
settings every column used its whole height on that recording. Music with more bass may want less tilt.

Before 2026-11-15 the effects scaled each band to its own recent peak, which made a near-silent band look as busy
as a loud one; Music Level's soft rings were too fine for 16 LEDs; Music Beat lit the whole grid in one hue; and
the brightness cap (below) left the effects one brightness step.

**Matrix layout.** The `matrix:` settings of `sendspin_visualizer` map the grid to the LED order: its size, the
corner of the first LED (`first_pixel`), whether the second LED is beside it (`order: rows`) or above or below it
(`columns`), and whether each row runs the other way from the one before (`serpentine`). Wiring Test shows the
order the data takes through the LEDs, whatever the settings say; Matrix Test then shows whether the settings
match: its dot should move left to right, row after row from the top. On 206ad8 (2026-11-16) Wiring Test showed
the first LED bottom left, the second beside it, and the rows snaking up to the last LED top left:
`first_pixel: bottom_left`, `order: rows`, `serpentine: true`. The config had assumed the first LED top right
with every row starting at the right, and every effect came out shifted and reversed by row. Without `matrix:`
the effects draw along a strip, from the middle outwards.

**Colour order.** This matrix takes its colour bytes as blue, green, red (`channel_colors: BGR`). With the usual
GRB, red showed as green and green as blue.

**White flashes in the effects (open).** Plain colours were steady, but the old effects showed bright white
flashes, Music Spectrum most. Redrawing at most every 16 ms and `rmt_symbols: 512` didn't stop them; ESPHome's
Rainbow, which redraws as often, was steady. Every 10 seconds the log reports the frames drawn, the brightest
byte written and the frames with a pixel in all three colours (white).

The music data comes from Music Assistant, not from the node: Sendspin's visualizer role. Music Assistant analyses
the audio it streams and sends loudness, a spectrum and onsets (an A-weighted energy jump of 1.6 times its
average) about 30 times a second, and beats once its audio analysis has the track, each stamped with the time it
plays. The node shows each value at that time, so the LEDs stay in step with the speakers and with the other
players in a group.

**Beats need Smart Fades.** Music Assistant sends beats only when its Smart Fades audio-analysis provider is
installed (Settings → Providers; it isn't built in) and has analysed the track, which takes it 5 to 10 seconds
with a neural beat tracker. Without it Music Beat flashes on kicks, the lowest band jumping 4 dB above its average
of the last 0.4 s (at most every 250 ms), and on Music Assistant's onsets, brighter the stronger they are; at most
one flash every 100 ms.

[`components/sendspin_visualizer`](components/sendspin_visualizer) receives the data and draws the effects.
ESPHome 2026.11 can ask for the visualizer role but never adds it to the Sendspin client, so there the component
reaches into the hub to add the role itself (see the top of `sendspin_visualizer.cpp`). From 2026.12 the hub
registers the role ([esphome/esphome#19276](https://github.com/esphome/esphome/pull/19276), merged 2026-11-23), and
the component hands it its settings with `set_visualizer()` and takes the data through sendspin-cpp 0.10's
callbacks. The code picks its path from the ESPHome version it is built with (`SENDSPIN_VISUALIZER_HUB_ROLE` in
`sendspin_visualizer.h`); the 2026.11 path can go once no node is built with 2026.11.

**2026-12-05: 206ad8 on ESPHome 2026.11.2** (config hash 1707d1f9), flashed over Wi-Fi with its log also sent as
syslog to 192.168.1.50, as its 2026.11.0b4 build was. The node came back to Home Assistant and Music Assistant with
its pairing and its volume. In the first 3.5 minutes of a playlist at volume 14 the log had no error and no "Lost
sync"; the visualizer got a median of 250 loudness and 197 spectrum frames per 10 s, with beats, and the matrix
drew 50 frames a second. Not reported yet: how it looked and sounded at the node.

**Current limit.** `power_estimation: max_current_ma: 80` on the light scales down any frame that would draw more
than 80 mA (20 mA per colour per LED at full, 1 mA per LED idle), after gamma, as WLED's brightness limiter does;
the brightness set in Home Assistant still applies before gamma, as for any light. It replaces `Strip Brightness
Limit`, a cap in `color_correct` that ESPHome applied *before* its gamma (2.8): at 25% with the light at 58%, the
brightest byte the LEDs got was 1 of 255 (the log said so), so the effects showed one brightness step.

**The bare matrix is too bright to look at.** With the current limit in place the effects were "super bright" and
were only comfortable with the light below 30%, where the log showed the brightest byte at 4 of 255. At that
level each colour has only four steps above off, so the effects' fades and part-lit LEDs collapse to the same few
values; no setting adds steps. The usual fix is a diffuser (frosted acrylic, or paper a few millimetres above the
LEDs), which spreads each LED so that a much higher brightness is comfortable and the effects get their
gradations back.

**206ad8 hung when the LEDs drew more than a little.** With the 34-LED strip at full brightness (red, then with a
50% cap: about 0.1 A from the 5 V) the board hung several times on 2026-11-08: its log stopped, with no reboot,
and only a power cycle brought it back. Red at 34% brightness, a few mA, ran steadily, and so did full red and
full white with the 25% cap (about 20 mA), three minutes each. LEDs should draw 0.1 A without trouble, so 206ad8's
5 V supply or its wiring is weak, which may also be the cause of its stutters
([below](#open-206ad8-stutters), item 4). The 470 µF capacitor went in afterwards; the 80 mA limit stays below the
current it hung at. Still to check: the 5 V at the board with the LEDs lit, and the LEDs' 5 V and ground wired
straight to the supply rather than through the devkit. It also hung once on 2026-11-15, after 4 minutes of a debug
build logging 30 lines a second, with the LEDs at a few mA.

The WS2812's own PWM runs at a fixed rate in the audio band (about 0.4 to 2 kHz, depending on the version), and
can't be moved like the red LED's. If the LEDs are heard in the speakers, the same fixes apply: their own 5 V
supply, or at least their own ground wire back to the supply, and the capacitor at the LEDs.

## Clock

`sendspin-node-dfce28` has a 4-digit clock on the carrier's I2C header: a 0.56" 7-segment display with a colon,
on an HT16K33 board marked MRA213, at I2C address 0x70. [`packages/clock.yaml`](packages/clock.yaml) has the clock;
[`sendspin-node-clock.yaml`](sendspin-node-clock.yaml) is `sendspin-node.yaml` plus the clock, and dfce28 has run
[`sendspin-node-clock-strip.yaml`](sendspin-node-clock-strip.yaml), with the LED strip and the 12 V light too, since
2026-11-16 ([LED strip and 12 V light](#led-strip-and-12-v-light)):

```bash
esphome run sendspin-node-clock-strip.yaml --device sendspin-node-dfce28.local
```

**It needs ESPHome 2026.11.0**, the first version with the `ht16k33_char` display platform. On 2026.10.2 the
config stops with "Your ESPHome version is too old". The platform can't be borrowed as an external component
either: its code calls `status_comm_result` and `assign_bits`, which 2026.10.2's core doesn't have. To build with
a version other than the installed one, a beta for instance, `uvx --from esphome==2026.12.0b1 esphome run ...`
runs it for that one build and leaves the installed ESPHome as it is.

The display shows the time as HH:MM, 24-hour, and `--:--` until the node has the time. The time comes from Home
Assistant, in the time zone of the machine that built the firmware. `Clock Brightness` (a setting on the device in
Home Assistant, 0 to 15, 8 by default) is the HT16K33's dimming step; 0 is the dimmest and still lit.

| MRA213 hole | To             | Why                                                              |
| ----------- | -------------- | ---------------------------------------------------------------- |
| SDA         | GPIO21         | I2C data                                                         |
| SCL         | GPIO22         | I2C clock                                                        |
| 3V          | 3.3 V, not 5 V | powers the chip and the LEDs; Adafruit's board runs from 3 V too |
| GND         | GND            |                                                                  |

**Finding the four holes.** The board is a clone of Adafruit's 7-segment FeatherWing and has no pin names on the
chip side. Its two rows of holes are a Feather's: 12 along one edge, 16 along the other. With the chip facing you
and "MRA213" upright, the 12-hole row is at the top. SDA and SCL are that row's first and second holes from the
left; 3V and GND are the second and the fourth holes from the right of the 16-hole row. These positions come
from the Feather's pin layout, not from a label, so check them with a continuity tester against the HT16K33's
pins before the first power-up. Pin 1 is beside the dot, bottom left; the pins count along the bottom and back
along the top, so pin 28 is top left. GND is pin 1, SCL pin 26, SDA pin 27 and 3V pin 28.

The A0, A1 and A2 solder pads are open, which gives address 0x70; a bridged pad adds 1, 2 or 4
(`clock_address` in the config).

Flashed to dfce28 over USB on 2026-11-15, built with 2026.11.0b4. The boot log's I2C scan found 0x70, the
display driver set up without failing, the time came from Home Assistant ("Synchronized time"), and the
once-a-second writes raised no warning, so the chip takes every command. Home Assistant and Music Assistant
reconnected as before. The display shows the time.

## LED strip and 12 V light

Rewired on 2026-11-16, `sendspin-node-dfce28` has a 30-LED WS2812 strip with its data on GPIO5, a 12 V light on
PWM D (GPIO33, terminal U6, its positive side on HVCC), and its yellow status LED on GPIO32 instead of PWM D.
[`sendspin-node-clock-strip.yaml`](sendspin-node-clock-strip.yaml) is its config: the base, the clock,
[`packages/led-strip.yaml`](packages/led-strip.yaml) and [`packages/pwm-light.yaml`](packages/pwm-light.yaml).

**The strip** is the `LED Strip` light, with the same effects as 206ad8's matrix ([LED matrix](#led-matrix)), drawn
along the strip: Ripple, Energy and Beat from the middle outwards, and Music Spectrum as six blocks of five LEDs,
bass (red) at the first LED to treble (blue) at the last, each as bright as its band is loud. The six bands are
100 Hz to 8 kHz on a log scale (100, 208, 431, 894, 1857, 3854 and 8000 Hz), with `band_tilt` 11, 3, 0, 1, 5 and
11 dB. Both came from replaying the 15-minute recording 206ad8's settings came from: with ten bands, or with six
from 60 Hz, the lowest band sat under the −50 dB gate about half the time and stayed dark; these six were each dark
in at most a quarter of the frames. The colour order is taken to be the usual GRB; Wiring Test checks it (first
LED red, second green, last blue), and `strip_channel_colors` changes it. The current limit is 80 mA, as on 206ad8.

A 30-LED frame doesn't fit in the ESP32's RMT memory (512 symbols, 21 LEDs), so the driver sends it half the memory
at a time, refilling each half from an interrupt; the interrupt has 320 µs for each refill. If the strip shows
random wrong colours or flicker, a late refill is the first thing to suspect.

**The light** is `Light`, a plain dimmable light, not tied to the music, back as it was after a restart (off the
first time). Its PWM runs at 40 kHz, above hearing, like the status LED's: ledc channels share a timer in pairs, and
these two share one, so they must run at the same frequency (or `channel:` parts them). PWM D's MOSFET is an
AO3402 with a 100 Ω gate resistor, driven from 3.3 V, on a 0.5 mm drain trace: comfortable up to about 1.5 A,
and the light draws less than that.

**The status LED** is `Status LED` on dfce28 (`status_led_pin` and `status_led_name` in the base; 206ad8 keeps
`Red LED` on PWM D). GPIO32 drives it directly; it should light for 300 ms at boot and while playing.

Flashed over Wi-Fi on 2026-11-16 (config hash 909df639). Home Assistant shows `Light`, `Status LED` and `LED Strip`
with its seven effects. Tried on the node that night, the strip, the light and the status LED all worked as
expected. Not reported yet: whether the light's switching is heard in the speakers while it is dimmed.

**2026-12-05: ESPHome 2026.11.2, then 2026.12.0b1.** Flashed over Wi-Fi three times, each build with its log also
sent as syslog, and played a Music Assistant playlist at volume 50 with a music effect on the strip.

- **2026.11.2** (config hash 05e887ce): played, and the visualizer got its data, before and after the component's
  change for 2026.12 ([LED matrix](#led-matrix)).
- **2026.12.0b1** (ESP-IDF 6.1.1, sendspin-cpp 0.10.0, config hash 6a0a39df): the node came back to Home Assistant
  and Music Assistant with its pairing and its volume, and the hub registered the visualizer role. In 21 minutes of
  playback, with six track changes, the log had no restart, no error and no "Lost sync"; free internal RAM stayed
  at 135 KB. Heard and seen at the node: the audio solid, the strip responsive with a good frame rate, better than
  before.
- **A glitch a minute after every boot**, on both versions: when safe mode records the boot as good (60 s in), the
  speaker logs "Event without matching write record, resyncing DMA lockstep" and the stream loses sync once, by
  about 90 ms.
- **Fewer loudness frames on 2026.12.0b1**: on the same track the node got a median of 221 per 10 s against 264 on
  2026.11.2, of the 300 Music Assistant sends; the spectrum's were the same (211 and 218). Not looked into.

dfce28 was left on the 2026.12.0b1 build, still sending its log to 192.168.1.50, until 2026-12-07 (next).

**2026-12-07: 2026.12.0b1 skips audio; both nodes are back on 2026.11.2.** dfce28, on 2026.12.0b1, stuttered a lot
in a Music Assistant group (2.11.0b14, then 2.11.0rc3) while 206ad8, on 2026.11.2, played well in the same group.
Counted from both nodes' syslog, in 90 s of playback:

| Node   | ESPHome     | "Lost sync" in 90 s            | Loudness frames per 10 s, of 300 |
| ------ | ----------- | ------------------------------ | -------------------------------- |
| dfce28 | 2026.12.0b1 | 72 to 234, every one late      | 30 to 130                        |
| 206ad8 | 2026.11.2   | 0 to 7                         | 150 to 270                       |
| 206ad8 | 2026.12.0b1 | 42, every one late             | 77 to 114                        |
| dfce28 | 2026.11.2   | 4, none late                   | 170 to 245                       |

- **What it does.** On 2026.12.0b1 the node has no audio to play one to three times a second, and drops the late
  start of the next chunk to get back in time: 5 to 110 ms each, about 27 ms in the middle, up to 9% of the audio.
- **It is the firmware.** 206ad8 went to 2026.12.0b1 (config hash 2a25f34f) and did the same as dfce28; back on
  2026.11.2 (1707d1f9) it stopped. dfce28 on 2026.11.2 (4d96319c) stopped too (3 more in the next 180 s, 206ad8
  none), and was heard to play well and in sync with 206ad8 over a couple of tracks.
- **Not the cause:** the group (dfce28 skipped as much playing alone), the WLED Sync light player, the stream's own
  load, Music Assistant 2.11.0rc3.
- **The Wi-Fi was slow all along**, on both versions. Pings from a wired Mac to both nodes and to three WLEDs on the
  same access point (2.4 GHz, channel 6) averaged 60 to 300 ms, and all of them stalled at the same instants for 300
  to 400 ms, with nothing playing too. 2026.11.2 plays through this. The same 2026.12.0b1 build had no "Lost sync"
  in 21 minutes on 2026-12-05, so these stalls are the likely trigger; that has not been shown.
- **What differs in 2026.12.0b1:** ESP-IDF 6.1.1 for 5.5.6, and sendspin-cpp 0.10.0 for 0.9.3, which changes how the
  client recovers when it runs out of audio and how it times its clock messages. Which of these it is has not been
  looked into, and it has not been reported.

Both nodes run 2026.11.2 since, each with its log still sent as syslog to 192.168.1.50.

**2026-12-10 and 2026-12-11: radio skips and local files don't; the skips follow lumps in how radio arrives.**
dfce28, on 2026.11.2 and playing a radio station alone, was heard to glitch now and then (Music Assistant
2.11.0rc5). Counted from the nodes' syslog as before.

- **2026-12-10, on the radio:** dfce28 logged 15 "Lost sync" per 90 s at 10:04 and 2 per 90 s at 11:29, while the
  access point's retry rate to it went from 29% to 14%. Most were late by 6 to 28 ms, a few early by 47 to 85 ms.
  Turning the strip off, or `LED Shows Playback` off, made no difference, and 206ad8 skipped too when it joined.
- **2026-12-11, by source,** both nodes in one group from 00:15 to 00:35, the retry rate to dfce28 at 11 to 14%
  throughout:

  | Source                      | Counted | dfce28 | 206ad8 |
  | --------------------------- | ------- | ------ | ------ |
  | Local FLAC file             | 285 s   | 0      | 0      |
  | Radio Meuh (128 kbit/s MP3) | 285 s   | 14     | 7      |
  | Local FLAC file             | 165 s   | 0      | 0      |
  | Apple Music track           | 166 s   | 1      | 0      |
  | Radio Meuh                  | 165 s   | 15     | 10     |

  The station's own stream, read on a wired Mac during both radio blocks, came in at a steady 128 kbit/s with no
  gap over 0.35 s.
- **`min_buffer_ms` raised to 2000, without effect.** By its code, Music Assistant's Sendspin provider sends tracks
  up to 30 seconds ahead of play time and live sources (radio, line-in, plugin sources) only as far ahead as the
  player's `min_buffer_ms` (its README, "Sending ahead", and `_LIVE_MEDIA_TYPES` in `playback.py`). sendspin-cpp
  0.9.3 asks for 500 ms, and ESPHome's `sendspin:` has no option for it. A header included from
  `sendspin-node.yaml` set it at boot, through an explicit template instantiation that names the hub's protected
  `player_config_`: on 206ad8 at 04:35 (config hash 653143d4) and on dfce28 at 12:29 (e6197cc9), both still
  2026.11.2 with syslog. Radio to both in one group, "Lost sync" per node:

  | Start | Counted | dfce28         | 206ad8         |
  | ----- | ------- | -------------- | -------------- |
  | 00:20 | 285 s   | 14, at 500 ms  | 7, at 500 ms   |
  | 00:32 | 165 s   | 15, at 500 ms  | 10, at 500 ms  |
  | 04:38 | 285 s   | 7, at 500 ms   | 0, at 2000 ms  |
  | 04:43 | 225 s   | 5, at 500 ms   | 1, at 2000 ms  |
  | 04:47 | 285 s   | 5, at 500 ms   | 1, at 2000 ms  |
  | 12:31 | 286 s   | 1, at 2000 ms  | 3, at 2000 ms  |
  | 12:42 | 286 s   | 4, at 2000 ms  | 8, at 2000 ms  |
  | 12:48 | 285 s   | 8, at 2000 ms  | 5, at 2000 ms  |

  At 04:40 206ad8 skipped far less than dfce28, which looked like the buffer working. At midday, with both at
  2000 ms, both skipped 1.4 to 1.7 times per 90 s, about what dfce28 did at 500 ms at 04:40 (1.9). In the 12:42
  block all four of dfce28's skips came within 0.3 s of one on 206ad8. The measurement below shows radio is not
  short of lead, so there was nothing for the setting to fix. The header and its `on_boot` call were taken out
  again after the evening's tests and were never committed.
- **Lead measured on 206ad8, 19:49 to 20:07.** A build against a patched copy of sendspin-cpp 0.9.3 (flashed
  19:47, config hash 53e48b47) logs once a second, for the audio chunks its sync task took: how far ahead of play
  time they arrived, the longest gap between arrivals, how much audio was buffered after the sync task, and the
  clock offset in use. With each "Lost sync" it logs the same for that chunk. Both nodes in one group:

  | Source          | Start | Counted | dfce28 skips | 206ad8 skips | Lead at arrival | Longest gap between arrivals | Seconds with a gap over 0.5 s |
  | --------------- | ----- | ------- | ------------ | ------------ | --------------- | ---------------------------- | ----------------------------- |
  | Radio Meuh      | 19:49 | 285 s   | 4            | 8            | 4.9 to 8.9 s    | 1.3 s                        | 39                            |
  | Local FLAC file | 19:55 | 225 s   | 0            | 0            | 5.3 to 7.7 s    | 0.29 s                       | 0                             |
  | Radio Meuh      | 19:59 | 405 s   | 3            | 2            | 6.3 to 8.5 s    | 1.2 s                        | 31                            |

  - Radio is not short of audio: it reaches the node as far ahead as a file does. On radio the first chunks
    arrived 2.0 s ahead, which matches the 2000 ms setting, and the lead passed 7 s within ten seconds.
  - The clock offset moved by at most 4 ms over a block and 0.6 ms within one second.
  - A file arrives evenly; radio arrives at times in lumps, with 0.5 to 1.3 s between arrivals. 16 of the 17
    skips, on either node, came within 2 s after a gap over 0.5 s seen on 206ad8, and such moments are 13% of the
    radio time. The other skip followed a gap of 0.49 s. Most lumps pass without a skip: 70 seconds had one, and
    206ad8 skipped 10 times.
  - At each of 206ad8's 10 skips the chunk had been in the node's buffer for 5 to 8 s, and the audio buffered
    after the sync task was down to 66 to 97 ms. It is usually 130 to 150 ms, about what the speaker's 100 ms
    `buffer_duration` and the I2S driver's 50 ms hold.
  - Where the lumps come from was not measured. The station's stream, read on a wired Mac during the 19:59 block,
    had no gap over 0.35 s. Pings to dfce28 stayed under 0.22 s. Music Assistant logged one slow send, 639 ms at
    the 19:49 start.
- **Speaker buffer raised to 500 ms on 206ad8, 20:33 to 20:55.** `buffer_duration` in `sendspin-node.yaml` was
  100 ms; ESPHome's default is 500 ms. 206ad8 was flashed at 20:31 with 500 ms (config hash 8bbb944b, still the
  lead-logging build) and dfce28 stayed at 100 ms. Radio Meuh to both in one group, one stream:

  | Start | Counted | dfce28 skips, at 100 ms | 206ad8 skips, at 500 ms | Seconds with a gap over 0.3 s |
  | ----- | ------- | ----------------------- | ----------------------- | ----------------------------- |
  | 20:33 | 406 s   | 11                      | 0                       | 110                           |
  | 20:40 | 405 s   | 6                       | 1                       | 157                           |
  | 20:48 | 405 s   | 9                       | 0                       | 124                           |

  - 206ad8 skipped once in 20 minutes (0.07 per 90 s). At 100 ms, in the 19:49 and 19:59 blocks, it skipped 10
    times in 11.5 minutes (1.3 per 90 s). dfce28 beside it skipped 26 times (1.9 per 90 s).
  - The audio buffered after the sync task was 540 ms, and 495 ms at its lowest in the once-a-second log.
  - The one skip, early by 86 ms, came with 461 ms buffered and no arrival gap over 0.2 s before it. Its cause is
    not known.
  - The larger buffer takes 77 kB of PSRAM (1.91 MB left free); free internal RAM is unchanged.
  - Over the five radio blocks of the evening, 41 of the 42 skips on a node with the 100 ms buffer came within 2 s
    after an arrival gap over 0.3 s; such moments are 49% of the time, and the file had no gap that long.
- **500 ms made the setting in `sendspin-node.yaml`, and dfce28 flashed with it at 20:59** (config hash da59a02d,
  2026.11.2 with syslog and the stock sendspin-cpp). Its strip, switch, clock brightness and volume came back as
  they were. Radio Meuh to both in one group, one stream, both at 500 ms:

  | Start | Counted | dfce28 skips | 206ad8 skips | Seconds with a gap over 0.3 s |
  | ----- | ------- | ------------ | ------------ | ----------------------------- |
  | 21:01 | 405 s   | 0            | 0            | 128                           |
  | 21:08 | 405 s   | 0            | 1            | 136                           |

  - The evening's totals on radio: at 100 ms, 43 skips in 43 minutes of node time; at 500 ms, 2 in 47 minutes.
    dfce28 went from 26 skips in 20 minutes to none in 13.5.
  - Both skips at 500 ms were on 206ad8 and of one kind: early by 86 ms, with 426 and 461 ms buffered. A chunk is
    dropped as too late and its 90 ms filled with silence. The larger buffer does not prevent these, and their
    cause is not known. 206ad8 runs the lead-logging build, dfce28 the stock library.
  - Not checked: other times of day (the 04:40 result above did not repeat at midday), and by ear.
- **Still open:** the early skips that remain; what in the node gives way when a lump of audio lands; and whether
  Music Assistant or the network makes the lumps. Also whether the 2026-12-07 counts were on radio, which that
  table doesn't say. Another time of day was checked on 2026-12-13 (next).

Both nodes run 2026.11.2 with the 500 ms speaker buffer since, each still with its syslog. Their firmware still
sets `min_buffer_ms` 2000, which the config no longer does, until their next flash. 206ad8 is on the
lead-logging build, which is not in this repo.

**2026-12-13: the 500 ms buffer holds on a Sunday afternoon, on radio, files, Spotify and Apple Music.** Both
nodes as left on 2026-12-11, Music Assistant 2.11.0rc5. Played to its sync group "Basement Zone": the two nodes
and the WLED Sync light player. The group's WiiM Bar did not play; Music Assistant dropped it at playback ("it
can not be grouped with Sendspin Node Workshop"). Six blocks of 400 s from 14:19 to 15:00, each replacing the one
before, with stations and tracks picked at random, at volume 8 and 5. "Lost sync" counted from the nodes' syslog
over the whole of each block; arrival gaps and lead from 206ad8's lead log:

| Source                          | Start | dfce28 skips | 206ad8 skips | Seconds with a gap over 0.3 s | Longest gap | Lead at arrival |
| ------------------------------- | ----- | ------------ | ------------ | ----------------------------- | ----------- | --------------- |
| King Dub Radio (192 kbit/s MP3) | 14:19 | 0            | 0            | 80 of 361                     | 2.19 s      | 3.6 to 9.9 s    |
| Local files, 2 tracks (MP3)     | 14:26 | 0            | 0            | 0 of 347                      | 0.24 s      | 5.1 to 9.6 s    |
| Spotify, 3 tracks               | 14:33 | 0            | 0            | 0 of 313                      | 0.25 s      | 5.0 to 11.9 s   |
| Apple Music, 2 tracks           | 14:40 | 0            | 0            | 2 of 327                      | 0.33 s      | 1.4 to 12.3 s   |
| KNTU Jazz (92 kbit/s AAC)       | 14:47 | 0            | 1            | 186 of 360                    | 1.00 s      | 4.2 to 6.2 s    |
| Radio Meuh (128 kbit/s MP3)     | 14:53 | 0            | 0            | 160 of 361                    | 1.26 s      | 4.4 to 8.3 s    |

- dfce28 logged no "Lost sync" in its 40 minutes of log, and 206ad8 one: late by 10 ms at 14:52:00, with 472 ms
  buffered after the sync task. Its cause is not known. That covers the four track changes inside the blocks and
  the five changes of source between them. On radio alone it is one skip in 40 minutes of node time (three
  blocks, two nodes).
- Radio still arrived in lumps: 426 of the 1082 radio seconds in the lead log had an arrival gap over 0.3 s. The
  audio buffered after the sync task stayed near 541 ms; 477 ms was the lowest in the once-a-second log.
- Every source reached the nodes as FLAC, 48 kHz, 16 bit.
- The access point's retry rate to the nodes was 10 to 14% throughout. In the Apple Music block 6 of 563 pings to
  dfce28 were lost and 52 took over 100 ms, without a skip.
- Not checked: by ear, and whether the two nodes sound in time with each other.

## Open: 206ad8 stutters

Installed with its LED and external antenna, `sendspin-node-206ad8` (the CJMCU-1334 node) plays with short
interruptions and stutters, while `sendspin-node-dfce28` sounds clean on the same stream. Not solved yet. What is
known (2026-11-07):

- **The audio leaves the ESP32 intact.** On the debug build ([Reading a node's log](#reading-a-nodes-log)) it
  played for 20 minutes, 12:00 to 12:20, and stuttered, but the node logged no "Lost sync", no underflow and no
  dropped data. The Sendspin client times itself against the I2S speaker's reports of when audio finished
  playing, and logs "Lost sync" when the output is more than 5 ms from where it should be, so the I2S output had
  no gaps. The fault is somewhere between the I2S pins and the speaker: the wiring, the DAC module or its supply.
- **Not Wi-Fi.** With the external antenna it is at −46 to −61 dBm (dfce28: −42). Before the antenna was fitted
  it was at −82 to −89 dBm, and Music Assistant logged stalled sends and late chunks to it; it has logged none
  since.
- **Not roaming.** ESPHome scans for a better access point every 5 minutes while the signal is below −49 dBm, so
  206ad8 scans and dfce28 doesn't. Sendspin holds the scans off during playback: the first one came as the stream
  ended.

To check next, in this order:

1. The three I2S wires (BCLK, WSEL, DIN), for a loose contact.
2. The six control-pin ground wires, MUTE and PLL above all. A floating MUTE mutes the DAC; a floating PLL takes
   away its clock.
3. The LED, whose PWM on GPIO33 runs at 50% during playback. Turn off `LED Shows Playback` and the light, and
   listen. Its PWM ran at ESPHome's default 1 kHz, and a dimmed LED was heard as a whine in the speakers; it runs
   at 40 kHz since 2026-11-08.
4. The 5 V supply.

## Reading a node's log

Home Assistant sets the API encryption key when it adopts a node, so `esphome logs` from another machine can't
connect to an adopted node. [`sendspin-node-syslog.yaml`](sendspin-node-syslog.yaml) is the same firmware with
its log also sent as UDP syslog to `log_host` (set it to the listening machine's address). Flash it over Wi-Fi,
listen on UDP port 5514, and flash `sendspin-node.yaml` back when done:

```bash
esphome run sendspin-node-syslog.yaml --device sendspin-node-XXXXXX.local
python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("", 5514))
while True:
    print(s.recv(4096).decode(errors="replace"), flush=True)
'
esphome run sendspin-node.yaml --device sendspin-node-XXXXXX.local
```

The node restarts on each flash. If it was leading a Music Assistant group, the group's stream stops; pause and
play the group to start it again. `nc -ul 5514` also receives the log, but runs the lines together.

## Memory

**Use an ESP32 with a WROVER module (PSRAM).** The config sets `psram: ignore_not_found: false`, so on a WROOM
module (no PSRAM) the firmware stops at boot rather than playing badly. On the WROVER devkit (MAC
`4c:11:ae:df:ce:28`, ESP32-D0WD rev 1.0, 8 MB PSRAM) Sendspin gets its full 1.24 MB buffer and 200 KB of internal
heap stays free, 156 KB during playback.

**Keep Sendspin's task stacks in internal RAM** (`task_stack_in_psram: false`). This devkit's ESP32 is a
revision 1 chip, whose PSRAM cache bug can lose a write; ESP-IDF's workaround (`SPIRAM_CACHE_WORKAROUND`) only
covers code compiled with it. With the stacks in PSRAM, the board crashed three times in ten minutes of playback
(a null ring-buffer handle in the HTTP server task, then a null event group in the sync task), and Sendspin
dropped the connection about every 12 seconds on a failed decryption ("Noise AEAD failure in transport mode"),
17 times in all. With the stacks in internal RAM there were none (2026-11-07). The WROOM, without PSRAM, never
failed a decryption. A revision 3 ESP32 (ESP32-D0WD-V3, on WROVER-E modules, like the second node's) doesn't have the bug.

Below is what happened on a WROOM first.

The first ESP32 flashed with this (MAC `7c:9e:bd:06:72:cc`, the installation's controller node 6429) is an
ESP32-D0WDQ6 rev 1.0 on a WROOM module: 4 MB flash, no PSRAM. The ESP32 plugs into its carrier board, so the
chip ID names the ESP32, not the carrier.

**Sendspin plays on a WROOM, but it can't keep sync.** What it took to get that far, in the order the problems
showed up:

1. **Stream buffer.** Sendspin's default 1 MB buffer needs PSRAM. Without it, the library allocates its receive
   buffer as one block of about 2.3 × `buffer_size` + 8 KB. A 64 KB buffer needed 158 KB and failed, so the
   config sets `buffer_size: 32000`: one 80 KB block, allocated at boot.
2. **Network buffers.** The speaker and Sendspin components turn on ESPHome's streaming network settings (64 KB
   TCP window, 16 static and 64 dynamic Wi-Fi RX buffers). When the first stream opened, free heap fell from
   128 KB to 52 KB, and the I2S speaker and then the Opus decoder failed to allocate. The config turns off
   `network: enable_high_performance` and puts the Wi-Fi buffers back to the IDF defaults.
3. **Opus.** micro-opus takes a 60–120 KB scratch area per decoding thread. The largest free block was 48 KB,
   so the allocation failed and the decoder crashed the board (StoreProhibited in `celt/celt_decoder.c`). The
   config allows only FLAC and PCM.
4. **Sync.** FLAC plays, but 32 KB holds only about 0.2 s of FLAC. The log shows "Lost sync (96000us off)",
   one 96 ms FLAC block late, 189 times in a minute. Free heap during playback is 38 KB, with the lowest point at
   16 KB, so there is no room for a bigger buffer.

Those workarounds are gone from the config now that it targets PSRAM: Sendspin's 1 MB buffer, the Opus scratch
area, and ESPHome's streaming Wi-Fi and TCP buffers all go in PSRAM.

## Flashing notes

The board's CP2102 is unreliable at 921600 baud: esptool fails with "Invalid head of packet". At 230400 it
works, including the factory image:

```bash
esptool --port /dev/cu.usbserial-0001 --baud 230400 write-flash 0x0 \
  .esphome/build/sendspin-node/build/firmware.factory.bin
```

The firmware that was on the controller ESP32 before is saved, uncommitted, in
`backup/controller-6429-artnet.bin`. To restore it, write it at 0x0 the same way.
