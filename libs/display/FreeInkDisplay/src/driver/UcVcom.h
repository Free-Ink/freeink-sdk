#pragma once

#include <cstdint>

#include "../bus/EpdBus.h"

namespace freeink {

// VCOM_DC (0x82 value) for a UC8179/UC8279-family panel. The best value differs
// from panel to panel. The first call measures it with the controller's
// auto-measure (0x80 AMV, read back with 0x81 VV) and stores the result in NVS;
// later calls return the stored value. Call it with the controller initialized
// and powered on. The measurement takes about 10 s. Returns `fallback` when the
// reading is outside the controller's range or NVS is unavailable.
uint8_t ucMeasuredVcomDc(EpdBus& bus, uint8_t fallback);

}  // namespace freeink
