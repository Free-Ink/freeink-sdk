#pragma once

// FreeInk SDK — M5Stack Paper Mono board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_PAPERMONO=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_PAPERMONO
#define FREEINK_DEVICE_PAPERMONO 0
#endif
#if FREEINK_DEVICE_PAPERMONO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_PAPER_MONO 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_FT5X06 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_MIC 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_BUZZER 1
#define FREEINK_BOARD_LED 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_FB_PSRAM 1
#endif

namespace BoardConfig {

// --- M5Stack Paper Mono / PaperS3 — ESP32-S3, 800x480 SSD1677 --------------
// EPD power/reset and the microSD rail are switched by the on-board M5IOE1;
// their direct GPIO fields stay unassigned and the consumer board-support
// library supplies the corresponding hooks (see M5Ioe1.h for the pin map).

// Passive beeper switched by an NMOS from the 3V3_L2 core rail, gate on ESP
// GPIO42 — a plain LEDC tone pin for the Buzzer lib, no codec on board.
constexpr AudioConfig PAPER_MONO_AUDIO = {AudioOutput::None,
                                          PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,
                                          true,
                                          PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,
                                          0,
                                          42};

// Frontlight: AW9967 boost LED driver whose CTRL input is the M5PM1's GPIO3
// routed to its PWM0 engine (5 kHz, 12-bit) — no ESP pin involved. The AW9967
// runs from the EPD rail, so it only lights while EPD power is on.
constexpr FrontlightConfig PAPER_MONO_FRONTLIGHT = {PIN_UNASSIGNED, 5000, 12, true, PIN_UNASSIGNED, true};

// One discrete RGB LED: red on the PM1's LED output, green/blue on IOE1
// IO8/IO9. LedManager's paperMonoDiscrete path drives it; colorOrder unused.
constexpr LedConfig PAPER_MONO_LEDS = {PIN_UNASSIGNED, 1, LedColorOrder::RGB, false, true};

// PDM MEMS mic on CLK=GPIO45 / DATA=GPIO46. Its power rail is IOE1 IO12, not
// an ESP GPIO — the consumer's board bring-up raises it (m5ioe1::PIN_MIC_POWER)
// before capture; `enable` stays unassigned.
constexpr MicConfig PAPER_MONO_MIC = {MicInput::Pdm, 45, 46, PIN_UNASSIGNED, true};

constexpr BoardProfile PAPER_MONO = {
    Board::PaperMono,
    "m5stack_paper_mono",
    InputStyle::DigitalTwoButton,
    DisplayController::SSD1677,
    800,
    480,
    {15, 14, 16, 17, PIN_UNASSIGNED, 18, PIN_UNASSIGNED},
    20000000,
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, false, 0},
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 2, 3, PIN_UNASSIGNED, false},
    PIN_UNASSIGNED,
    PIN_UNASSIGNED,
    2.0f,
    PIN_UNASSIGNED,
    // FT6336 is register-compatible with the FT5x06 family. It reports a
    // portrait 480x800 frame, so swap it into the panel-native 800x480 frame.
    // Paper Mono's EPD source is rotated 180 degrees by the board profile;
    // flip the post-swap Y axis so touch follows the displayed framebuffer.
    {TouchController::Ft5x06, 47, 48, 4, PIN_UNASSIGNED, 0x38, 0, 799, 0, 479, false, 0, true, false, PIN_UNASSIGNED,
     true, false, true},
    PAPER_MONO_FRONTLIGHT,
    PAPER_MONO_AUDIO,
    PAPER_MONO_LEDS,
    ROTATE_180,
    {13, 12, 11, 10, 9, 8, 4},
    NO_GAUGE,
    PAPER_MONO_MIC,
    // RX8130CE RTC at 0x32 and BMI270 IMU at 0x68 share the internal bus with
    // the PM1, IOE1 and touch. The BMI270 sits rotated 180° against the
    // X3-frame convention, so both tilt axes are flipped. Its INT1 reaches the
    // PM1's GPIO4, not an ESP pin; it is not used here.
    {47, 48, 100000, 0x32, 0, 0x68, 0, RtcType::Rx8130, ImuType::Bmi270, false, true, true},
    1.0f,  // uiScale: unchanged (was the struct default)
    {},    // power: none
    0,     // displayControllerVariant
    // Bezel overlap: the recessed panel swallows an edge-hugging scroll
    // indicator on the sides. 7px sides as a starting value (mirroring the
    // X4 Pro's tuned inset) — adjust after on-device measurement.
    {9, 7, 3, 7}};

}  // namespace BoardConfig
