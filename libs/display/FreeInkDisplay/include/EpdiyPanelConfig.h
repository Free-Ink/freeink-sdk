#pragma once

// Board side of EpdiyDriver: the EPDiy board and panel definitions, and the
// power hooks EPDiy's own board interface has no place for. Geometry comes from
// the active BoardProfile, like all drivers.

extern "C" {
#include <epdiy.h>
}

namespace freeink {

// VCOM measured by the PMIC at every boot, with the rails up: start() floats the
// VCOM pin, read() returns mV (0 while it runs), stop() drives VCOM again.
struct EpdiyVcomKickback {
  int defaultMv;  // used until a measurement succeeds
  bool (*start)();
  int (*read)();
  void (*stop)();
};

struct EpdiyPanelConfig {
  const EpdBoardDefinition* board;
  const EpdDisplay_t* display;
  enum EpdInitOptions options;
  // True after the last epd_poweron() brought the rails up.
  bool (*powerGood)();
  // Switches VCOM with the rails up; false when the line state is unknown.
  bool (*setVcomActive)(bool on);
  // Null when the board sets VCOM itself: the driver then never measures or
  // writes it.
  const EpdiyVcomKickback* kickback;
};

}  // namespace freeink
