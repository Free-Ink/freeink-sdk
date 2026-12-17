#pragma once

// FreeInk SDK — the boards this SDK supports.
//
// Included first thing by BoardConfig.h. Adding a board: create its header under
// boards/<vendor>/<model>/include/, include it below, and add a FREEINK_BOARDS row
// for each of its profiles.

// A profile that leaves out a required BoardProfile member (one without a default,
// see BoardConfigTypes.h) fails to compile, in every build, not only with -Wextra.
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wmissing-field-initializers"
#include "boox/picco/include/BooxPiccoProfile.h"
#include "eego/a4/include/EegoA4Profile.h"
#include "lilygo/t5s3/include/LilygoT5S3Profile.h"
#include "m5stack/Paper/include/M5StackPaperProfile.h"
#include "m5stack/PaperColor/include/M5StackPaperColorProfile.h"
#include "m5stack/PaperMono/include/M5StackPaperMonoProfile.h"
#include "m5stack/PaperS3/include/M5StackPaperS3Profile.h"
#include "metalio/eink4/include/MetalioEink4Profile.h"
#include "metalio/eink4plus/include/MetalioEink4PlusProfile.h"
#include "murphy/M3/include/MurphyM3Profile.h"
#include "murphy/M4/include/MurphyM4Profile.h"
#include "oshw/onepagereader/include/OnepageReaderProfile.h"
#include "oshw/silkscreen/include/SilkscreenReaderProfile.h"
#include "seeed/reTerminalE1001/include/SeeedReTerminalE1001Profile.h"
#include "seeed/sticky/include/SeeedStickyProfile.h"
#include "waveshare/epaper_397/include/WaveshareEpaper397Profile.h"
#include "xteink/x3/include/XteinkX3Profile.h"
#include "xteink/x4/include/XteinkX4Profile.h"
#include "xteink/x4classic/include/XteinkX4ClassicProfile.h"
#include "xteink/x4pro/include/XteinkX4ProProfile.h"
#pragma GCC diagnostic pop

// One row per profile: X(device flag, Board enumerator, profile constant).
// BoardConfig.h generates DEFAULT_DEVICE, selectDevice(), MAX_FRAMEBUFFER_BYTES and
// the touch-driver checks from these rows. Row order is the boot-default priority
// when a build selects several devices: the first selected row is DEFAULT_DEVICE.
#define FREEINK_BOARDS(X) \
  X(FREEINK_DEVICE_METALIO_EINK4, MetalioEInk4, METALIO_EINK4)    \
  X(FREEINK_DEVICE_METALIO_EINK4_PLUS, MetalioEInk4Plus, METALIO_EINK4_PLUS) \
  X(FREEINK_DEVICE_E1001, SeeedE1001, SEEED_E1001)                \
  X(FREEINK_DEVICE_WS397, WsEpaper397, WS_EPAPER_397)             \
  X(FREEINK_DEVICE_PICCO, Picco, PICCO)                           \
  X(FREEINK_DEVICE_ONEPAGE, OnePage, ONEPAGE)                     \
  X(FREEINK_DEVICE_PAPERMONO, PaperMono, PAPER_MONO)              \
  X(FREEINK_DEVICE_EEGO_A4, EegoA4, EEGO_A4)                      \
  X(FREEINK_DEVICE_M5, M5StackPaperColor, M5STACK_PAPER_COLOR)    \
  X(FREEINK_DEVICE_MURPHY_M4, MurphyM4, MURPHY_M4)                \
  X(FREEINK_DEVICE_MURPHY, MurphyM3, MURPHY_M3)                   \
  X(FREEINK_DEVICE_SILKSCREEN, Silkscreen, SILKSCREEN)            \
  X(FREEINK_DEVICE_LILYGO, LilyGoT5S3, LILYGO_T5S3)               \
  X(FREEINK_DEVICE_M5PAPER, M5PaperV11, M5PAPER_V11)              \
  X(FREEINK_DEVICE_PAPERS3, M5PaperS3, M5PAPER_S3)                \
  X(FREEINK_DEVICE_STICKY, Sticky, STICKY)                        \
  X(FREEINK_DEVICE_X4PRO, XteinkX4Pro, XTEINK_X4_PRO)             \
  X(FREEINK_DEVICE_X4CLASSIC, XteinkX4Classic, XTEINK_X4_CLASSIC) \
  X(FREEINK_DEVICE_X4, XteinkX4, XTEINK_X4)                       \
  X(FREEINK_DEVICE_X3, XteinkX3, XTEINK_X3)                       \
  X(FREEINK_DEVICE_X3, XteinkX3Uc8279, XTEINK_X3_UC8279)
