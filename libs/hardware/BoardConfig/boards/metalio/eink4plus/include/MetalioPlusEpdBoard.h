#pragma once

// Metalio E-Ink4-Plus panel board for the EPDiy core.
//
// The panel has no controller: the S31 LCD peripheral clocks the source data,
// and a TPS65185 makes the panel rails. The TPS65185 control lines and the
// screen rail hang off the board's TCA9555 (MetalioEInk4PlusBoard.h), so every
// rail change is an I2C write. Pins follow the vendor's rev 1.3/1.4 `config.h`
// (XSTL on GPIO4, MODE on GPIO19).

#include <MetalioEInk4PlusBoard.h>
#include <stdint.h>

extern "C" {
#include <epd_board.h>
}

namespace freeink {
namespace metalioplus {

constexpr uint8_t TPS65185_ADDR = 0x68;
constexpr int DEFAULT_VCOM_MV = 1200;

// EPDiy board definition. Pass it to epd_init() with the E0470A14_AF display.
const EpdBoardDefinition& epdBoard();

// True after the last epd_poweron() brought the TPS65185 rails up.
bool panelPowerGood();

// With the rails up, switches VCOM (the VCOM_CTRL line and ENABLE's VCOM_EN
// bit). Switching on checks PWR_GOOD and waits 2 ms for VCOM to settle; a call
// that matches the current state does nothing. On false the line state is
// unknown: power the panel off.
bool setVcomActive(bool on);

// Kick-back measurement, with the rails up: start() floats the VCOM pin and
// starts an acquisition; the caller clocks frames that drive no pixel until
// read() returns the voltage in mV (0 while it runs); stop() drives VCOM again.
bool vcomKickbackStart();
int vcomKickbackRead();
void vcomKickbackStop();

}  // namespace metalioplus
}  // namespace freeink
