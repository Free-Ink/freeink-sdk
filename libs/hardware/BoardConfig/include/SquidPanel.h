#pragma once

// A board's panel, as SquidDriver needs it: SQUID's own board description plus
// the grey levels to draw with.
//
// To add a board: describe it in its own header, select that header at the end
// of this file, and enable FREEINK_DRIVER_SQUID for it in BoardConfig.h.

extern "C" {
#include <squid/squid_display.h>
}

namespace freeink {

// Levels the grey overlay is drawn with, 0 (black) .. 15 (white).
struct SquidGreyLevels {
  uint8_t textDark;  // anti-aliased text
  uint8_t textLight;
  uint8_t pictureDark;  // pictures
  uint8_t pictureLight;
};

struct SquidPanel {
  squid_board_t board;  // the panel size must match the profile's displayWidth/Height
  SquidGreyLevels greys;
};

}  // namespace freeink

// The selected board's description: freeink::SQUID_PANEL.
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include "MetalioEInk4PlusSquidPanel.h"
namespace freeink {
inline constexpr const SquidPanel& SQUID_PANEL = metalioplus::squidpanel::PANEL;
}  // namespace freeink
#else
#error "FREEINK_DRIVER_SQUID is set, but this board has no SquidPanel description"
#endif
