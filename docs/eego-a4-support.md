# EEGO A4 board support

Status: **implemented; hardware validation remains incomplete.** The SDK includes
an EEGO A4 board profile, display driver, touch backend, and frontlight backend.
The original pin map and controller details came from stock-firmware analysis
(see [Provenance](#provenance)); outstanding checks are listed below.

## Device identity

- Product: **EEGO Reader A4** (`eego_a4`, board tag `EA04`). Chinese-market e-reader.
- Firmware examined: `EEGOREAD_A4_130.bin` (5,816,736 bytes), app label
  `EegoRead-ESP32-1.3.0`, built with PlatformIO / Arduino-ESP32, ESP-IDF v5.5.4,
  compiled 2026-06-02.
- **Lineage: this is a CrossPoint fork.** The stock firmware is a rebrand of the
  CrossPoint reader from a snapshot around **May–early June 2026**, *before*
  CrossPoint moved onto the FreeInk SDK — so the shipped binary rides the older
  community-sdk, not this SDK. Proof: identical source-tree paths
  (`src/activities/reader/KOReaderSyncActivity.cpp`, the `EpubReaderActivity`
  sub-menus), the `Hal*` / `ActivityManager` / `GfxRenderer` architecture, and a
  byte-for-byte match of the `appendSegmentPatternBreaks(...)` hyphenator symbol
  to CrossPoint `lib/Epub/Epub/hyphenation/Hyphenator.cpp`. The CrossPoint name is
  stripped from the strings, so grep-by-name does not find it — compare
  architecture and symbols instead. OEM additions on top: a Tencent tcloudbase
  cloud push (`CloudPushActivity`), a WeChat-QR pairing + `/eego/upload*` local
  transfer server (`LocalTransferServer`), an `EEFONT`/`FONT_PACK` font protocol,
  and the A4 panel/touch drivers.

## Hardware

| Item | Value |
|------|-------|
| SoC | ESP32-S3 **N16R8** (16 MB DIO flash, 8 MB OPI PSRAM) |
| Panel | **UC8279C**, **768 × 552** (2 bpp), BUSY active-low |
| Panel RAM | 768 × **600**; host FB is 768×552 sent **bottom-up**, then 48 white rows |
| Framebuffer | 52,992 bytes (768/8 × 552); grayscale planes 52,992 B each, lazy from PSRAM |
| Display SPI | SCLK 42, MOSI 45, CS 21, DC 14, RST 13, BUSY 41 · **20 MHz** |
| MicroSD | dedicated **HSPI** bus: SCLK 39, MISO 40, MOSI 38, CS 47 · 20 MHz; power enable GPIO6 (active-low) on units with the CW2015 gauge, otherwise GPIO6 is left HIGH |
| Buttons | UP 5 and DOWN 7 active-low; POWER 8 active-high with INPUT_PULLDOWN |
| Battery | **CW2015** fuel gauge at I²C 0x62 on SDA 2 / SCL 1 (shared with touch and RTC), probed at runtime; ADC GPIO 10 (divider ×1.559) when the gauge does not answer. Charge status GPIO 11 |
| Touch | **GSLX680** — SDA 2, SCL 1, RST 3, addr 0x40. Firmware blob uploaded at boot (`gsl/EegoA4GslFirmware.h`, extracted + hash-verified); backend in InputManager, with a multi-touch snapshot mirroring the GT911 contract (track IDs from each record's high nibble, up to 4 stored / 5 reported contacts). |
| Touch mapping | `pollGslx680` maps the digitizer (raw ~0..920 x 0..680) linearly to panel-native X 0..767 / Y 0..551; the profile range 12..779 / 28..553, fitted from hardware taps, trims it; profile swap/flip disabled |
| Screen key | GSL sentinel `rawX=0x03a0, rawY=0x1020`; short press = Back, 700 ms hold = Home |
| RTC | **PCF8563** at 0x51, on the **shared touch I2C bus** (SDA 2 / SCL 1), 400 kHz |
| Power latch | GPIO 4 (held to stay powered) |
| Deep sleep | send controller `0xE0 = 0x88`, float SDA/SCL, hold GPIO 3 (touch RST) low |
| Frontlight | Optional LM3630A at I²C 0x36 on SDA 2 / SCL 1, enable GPIO 12; runtime-probed by `FrontlightManager` through `BoardProfile::i2cFrontlight`. |
| UI scale | 1.2 |

### Refresh behaviour

B/W refresh cadence is controlled by the caller. FAST requests remain fast,
including after grayscale; HALF and FULL select the full waveform. The first
B/W paint after initialization uses the full waveform to clear unknown glass state.
After a four-gray image, the next B/W paint seeds the old plane with the inverse
of the target so every pixel is driven with the requested waveform. A FAST paint
straight after a Gray3 page seeds it with that page as the panel shows it, each
gray pixel as the inverse of its target: gray pixels and pixels that change are
driven, white that stays white is not. HALF and FULL
paints instead seed the old plane with the target itself: in the full waveform
the same-state records (white to white, black to black) flash the pixel through
both states while the changing records drive one way only, so every pixel takes
a flashing record and the previous screen does not carry into the new one. Each B/W paint then
copies the displayed frame into the old plane for the next differential update.
On the first book page (`setReaderRefresh(true)`) painted B/W after a paint that
was not a book page, a FAST paint drives pixels turning black for 48 frames
instead of 36.
On a dark (inverted) page, a FAST paint drives black that stays black for
`A4_UC8279C_FAST_DARK_HELD_BLACK_FRAMES` instead of the stock 36, and a pixel
turning black gets `A4_UC8279C_FAST_DARK_END_WHITE_FRAMES` of white drive after
its black frames.
Anti-aliased (overlay) pages use stock V1.0.3's reader "Gray3" path. The B/W
base is stashed undisplayed; with its gray mask it becomes one frame, sent
as a per-pixel transition from the previous Gray3 frame in a single refresh:
unchanged white and gray pixels hold, black is re-driven, a pixel turning
white is cleared, and a new gray pixel takes the gray record. A page has
white, one gray and black: the dark overlay level (both masks set) is drawn
black. The gray record is not stock's. It is the black record's 18 frames
followed by `A4_UC8279C_GRAY3_GRAY_WHITE_FRAMES` of white drive, so a gray
pixel is drawn black with the rest of the ink and lightened in the same
refresh, from any previous level; more frames are lighter. With
`setOverlayFullTone(true)` both overlay levels are gray: the gray record draws
every new gray pixel at the darker level, and a short second refresh drives
the lighter level's pixels white for
`A4_UC8279C_GRAY3_LIGHT_EXTRA_WHITE_FRAMES` more. A cleanup request
(non-FAST base) shows the page with black and white swapped, then the page
itself. After a B/W screen or four-gray image there is no Gray3 history: a
stashed base is shown first with a full B/W refresh, which clears the previous
screen (after a fast one it showed in the black areas of the gray pages that
followed), and the Gray3 refresh follows from that base.

Full images (absolute/direct planes) follow the stock V1.0.3 lockscreen
sequence. First a pre-clear in the B/W session: black to DTM2, no DTM1 write,
and two refreshes with the GC waveform at half its frame counts. Then the
stock four-gray waveform (five 42-byte records) with planes MSB to DTM1 and
LSB to DTM2, so black/dark/light/white are 00/01/10/11. The white record
(0x21) has its last two white pulses lengthened to 6 frames (stock 0x81,
0x82 become 0x86, 0x86). DTM1 is seeded white again before power-off.

B/W and Gray3 refreshes leave the panel powered, as stock V1.0.3 does: it
boots with panel power hold on, skips POWER_OFF after every refresh while the
hold is set, and clears the hold only around its lockscreen paint. The panel is
powered off before a controller reset, after a four-gray image, and before
deep sleep. Gray3 can reuse a powered controller directly after a confirmed
B/W page refresh. It writes both planes, the interval and all five waveform
records. Returning to B/W and switching into or out of four-gray still require
a reset. Builds that powered off after every refresh showed static screens
fuzzing while idle. Leaving the panel powered into a four-gray paint without
that reset showed earlier screens as ghosts.

`controllerIdle()` ends the hold between frames, as stock V1.0.3 does: 500 ms
after a refresh, with nothing further pending, stock sends POWER_OFF (logged
"EPD reader idle POF") and enters light sleep; the next refresh powers the
panel on again. `controllerIdle()` sends that POWER_OFF once 500 ms have passed
since the last refresh (it returns without acting before that, so a host can
call it on every idle loop), and the controller keeps its registers and RAM,
so the next paint is a normal differential update. A
panel left powered on a static screen fuzzed and showed earlier screens.
Whether a static image stays clean once powered off this way needs hardware
validation.

Sessions use stock V1.0.3 power (PWR 03 00 72 72) and the median of three
saved VCOM readings, falling back to 0x32 until the history is full. Manual
calibration replaces the history only after three valid measurements.
CrossPoint can update the rolling history one reading at a time on USB sleep.

If BUSY stays high, allow 150 ms for power transitions and 1.2 s per
refresh so a new command cannot immediately interrupt the previous waveform.
Manual calibration then waits 11 s per sample before reading register 0x81.
All three values must be in 0x28–0x46. USB sleep discards measurements with
no BUSY pulse. A stuck-low input or an observed run outside 8–11 s fails
calibration and leaves the saved history intact.

B/W previously used stronger rails
(PWR 43 00 78 78 17); with those, static screens fuzzed while idle at every B/W
VCOM_DC tried (0x24, 0x26, 0x32) on different units. The stock rails need
physical idle validation, plus a check that fast refreshes still clear and for
the B/W-to-gray cut-outs and ghosting previously seen at 0x32.
Controller initialization sets gate/source to 00 00 00 00 and seeds DTM1
white before power-on.
Full refresh uses the stock GC waveform (0x50 = 0x97); fast refresh
uses the stock production "DU-factory-previous" waveform (0x50 = 0xd7), both
49-byte records. Fast B/W reader turns re-drive unchanged black pixels.
Fast UI and progress updates match the VCOM timing to the 36-frame transition
(37 with the dark mode tail) instead of waiting all 50 frames. They hold
unchanged black and white pixels.
On a full-screen fast UI update, a changed byte in a horizontal run of
0x55 or 0xaa gets an inverted old byte so retained dots in gray highlights
get the same drive as new ones. Adjacent white lines remain differential.
Driving those lines too left a dark outline of the Loading popup on an older
A4. This adds a RAM write when needed, with no extra refresh. Unchanged bytes
and windowed progress updates skip that step.
Identical UI frames are skipped when the saved B/W frame matches the panel.
Startup, gray recovery and explicit cleanup still run.
The planes are
lazily allocated, PSRAM first; if allocation fails the driver leaves the
existing B/W image up.

## SDK integration

Build with `-DFREEINK_DEVICE_EEGO_A4=1`; see the `eego_a4` environment in
[platformio.sample.ini](../platformio.sample.ini).

- `BoardConfig::EEGO_A4` selects the UC8279C driver, digital buttons, GSLX680
  touch, PCF8563 RTC, dedicated HSPI SD bus, and GPIO4 power latch.
- `Uc8279cA4Driver` uses the shared `PanelDriver` / `EpdBus` interfaces with
  external Full/Fast/Gray LUTs, bottom-up scan, and padding to 600 panel RAM rows.
- `InputManager` uploads the GSLX680 firmware and maps samples linearly to
  panel-native coordinates in `pollGslx680`; the profile's raw range trims the result.
- `BatteryMonitor` probes the CW2015 once on legacy boards. On switched boards,
  it retries a missed probe on the next battery check after five seconds. When it answers, a sleeping gauge is
  woken and the 64-byte BATINFO battery profile is compared with the stock
  3.7 V 2000 mAh profile; an empty or different profile is uploaded (profile
  bytes, CONFIG update flag, MODE power-on reset) and read back. Voltage is
  VCELL × 305 µV; the percentage is the gauge SOC rounded, plus one, capped at
  100, matching the stock battery icon. Samples outside 2500–4500 mV or above
  100% are rejected. Only legacy units fall back to the GPIO10 battery ADC.
  Charging comes from GPIO 11; the gauge cannot observe it.
  GPIO6 depends on the unit. On units whose CW2015 answers, it is the SD
  card's active-low power enable, as stock V1.0.3 drives it; held HIGH, the
  card does not answer. On a tested unlit unit without the gauge, the GPIO10
  ADC reads the battery only with GPIO6 HIGH (a 40-minute trace showed about
  4.12 to 4.08 V). Before mounting the card, `SDCardManager` probes 0x62 up
  to five times, 2 ms apart. A response selects active-low SD power. If the
  gauge is silent, the SDK honors stock V1.1.7's saved NVS byte
  `a4_hardware/power_profile` (2 keeps active-low SD power and disables ADC
  fallback, 1 selects legacy GPIO6 HIGH). Missing or unknown values use the
  legacy default. The SDK leaves this key untouched. The three buttons use
  digital GPIO5, GPIO7 and GPIO8 on both profiles.
- `FrontlightManager` probes the optional LM3630A through
  `BoardProfile::i2cFrontlight`. The profile's PWM frontlight field is `NO_FRONTLIGHT`.
  The controller is fitted on some unlit units too, so a unit the stock
  firmware lists as unlit (by device UID, the low 24 bits of the factory MAC)
  reports no frontlight even when the controller answers.

## Open items (need a physical unit)

- Confirm 768×552 on real glass (ghosting, gray levels). The UC8279C bring-up now
  does the full power/booster/VCOM/PLL setup and uploads external Full/Fast/Gray
  LUTs (hash-verified), so refreshes actually run — validate quality on a unit.
- Check ghosting during long FAST-only menu navigation and AA page turns without
  automatic full cleanup after grayscale.
- Validate the LM3630A frontlight init sequence and brightness curve on a frontlit
  unit, and runtime absence handling on a unit without the chip.
- Re-verify the whole pin map on hardware: a frontlit-unit dump did NOT contain the
  `20 MHz` display clock or the `eego_a4` name the scaffold assumed (both units are
  pre-freeink community-sdk builds), so the borrowed pin values are provisional.
- Confirm navigation GPIOs 5/7 and battery divider ×1.559. The current profile
  sets POWER GPIO8 active-high with `INPUT_PULLDOWN`; an internal pull-up caused
  phantom presses. Charge-status GPIO11 is active-high in the profile.
- Validate GSLX680 touch on hardware: the firmware blob is byte-verified (SHA-256
  `076ac8…`) and the init/read sequence is RE-derived, but the
  panel-native calibration needs a corner-tap check. Multi-finger frames (track
  IDs, counts up to 5) are host-model-tested only — validate 2-/3-finger
  reports on real glass.
- Standby current with the GPIO4 latch + GPIO3-low sequence.
- CW2015 on hardware: the stock profile and register sequence are recovered
  from stock V1.0.3 and match a live unit's resident profile byte for byte, but
  the SDK's upload path has only run against a host model. ADC fallback has
  been tested on an unlit unit with GPIO6 HIGH; other revisions need checking.

## Provenance

The initial hardware map came from reverse-engineering the stock OEM firmware
`EEGOREAD_A4_130.bin`: the CrossPoint lineage, ESP32-S3, board tag `EA04`, the
UC8279C controller, 768×552 resolution, pin map, and touch/RTC calibration. Later corrections are reflected in the
current board profile. See
[Open items](#open-items-need-a-physical-unit) for the remaining hardware checks.
