#include "EpdiyDriver.h"

#include <BoardConfig.h>

#if FREEINK_DRIVER_EPDIY
#include <MetalioPlusEpdBoard.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

// Use the firmware serial logger when available; IDF logs may use another console.
#if __has_include(<Logging.h>)
#include <Logging.h>
#else
#define LOG_INF ESP_LOGI
#define LOG_ERR ESP_LOGE
#endif

#include <cstring>

extern "C" {
#include <epd_display.h>
#include <epd_highlevel.h>
#include <epdiy.h>
#include <waveforms/my_waveform.h>
// EPDiy's built-in waveform that drives no pixel (epd_internals.h).
extern const EpdWaveform epdiy_NULL;
}
#endif

namespace freeink {

#if FREEINK_DRIVER_EPDIY
namespace {

constexpr const char* TAG = "epdiy_drv";

EpdiyHighlevelState g_hl;
bool g_started = false;
bool g_resyncPending = false;
// The glass still holds whatever was on it before begin() (the sleep cover, or
// the last frame before a restart), and a differential frame never drives the
// pixels that stay white. So the first frame after begin() drives every pixel
// whatever the wake reason; skipInitialResync() does not cancel it.
bool g_firstFrameAllPixels = false;
// False after a failed draw: the glass then differs from the front buffer, so
// an unchanged next frame must still be drawn.
bool g_glassMatchesFront = false;
// True while the glass holds a Du frame's snapped black/white approximation
// of grey targets (the short DU table has no intermediate levels). The next
// 16-level request must then converge instead of skipping as "already shown";
// any successful whole-panel pass clears it, and with it the strict
// g_glassMatchesFront mismatch below.
bool g_grayApprox = false;
// A grayscale base staged by displayGrayscaleBase() and not drawn yet, and the
// refresh mode it asked for.
bool g_basePending = false;
RefreshMode g_baseMode = RefreshMode::Fast;

// The TPS65185 rails stay up this long after a frame, so frames in quick
// succession (typing, list scrolling) skip the ~85 ms power-up. EPDiy advises
// against holding VCOM on the glass, so the hold is kept short.
constexpr uint64_t kPowerHoldUs = 1000 * 1000;
bool g_powered = false;
esp_timer_handle_t g_powerOffTimer = nullptr;
SemaphoreHandle_t g_powerLock = nullptr;

void powerOffLocked() {
  if (g_powerOffTimer) esp_timer_stop(g_powerOffTimer);
  if (g_powered) epd_poweroff();
  g_powered = false;
}

void powerOffTimerFired(void*) {
  // A frame in progress holds the lock and re-arms the timer when it ends.
  if (xSemaphoreTake(g_powerLock, 0) != pdTRUE) return;
  powerOffLocked();
  xSemaphoreGive(g_powerLock);
}

// One 1-bpp byte (MSB = leftmost pixel, set = white) as four 4-bpp bytes.
// EPDiy stores the even pixel in the low nibble.
uint32_t g_expand[256];

void buildExpandTable() {
  for (int b = 0; b < 256; ++b) {
    uint32_t out = 0;
    for (int pair = 0; pair < 4; ++pair) {
      const uint8_t even = (b & (0x80 >> (2 * pair))) ? 0x0F : 0x00;
      const uint8_t odd = (b & (0x40 >> (2 * pair))) ? 0xF0 : 0x00;
      out |= static_cast<uint32_t>(even | odd) << (8 * pair);
    }
    g_expand[b] = out;
  }
}

// Returns how many 8-pixel groups differ from the frame EPDiy last drew. The
// front buffer still holds that frame until it is overwritten here.
uint32_t expandFrame(const uint8_t* fb) {
  const PanelGeometry geom = epdiyDriver().geometry();
  auto* front = reinterpret_cast<uint32_t*>(epd_hl_get_framebuffer(&g_hl));
  const uint32_t total = geom.bufferSize;
  uint32_t changed = 0;
  for (uint32_t i = 0; i < total; ++i) {
    const uint32_t next = g_expand[fb[i]];
    changed += front[i] != next;
    front[i] = next;
  }
  return changed;
}

// Overlay grey levels on EPDiy's 0 (black) .. 15 (white) scale, and the two
// 1-bpp selector planes the facade sends (PSRAM, allocated on first use).
// A flatbed scan of a 16-level ramp drawn with MY_WAVEFORM's GC16 put level 3
// at about 22% of the way from black to the paper, 5 at 40%, 7 at 62% and 10 at
// 86%. With 0x5/0xA the light grey nearly matched the paper and text looked
// aliased. 3 and 5 are slightly bold; 4 and 7 would split the range evenly, but
// the difference needs a magnifier.
constexpr uint8_t kGrayDark = 0x3;
constexpr uint8_t kGrayLight = 0x5;
// Pictures (setOverlayFullTone): their two grays are dithered for a third and
// two thirds of the way from black to the paper, which the scan puts at levels
// 4 and 8. Text's 3 and 5 leave a picture dark, with nothing between 40% and
// the paper.
constexpr uint8_t kPictureDark = 0x4;
constexpr uint8_t kPictureLight = 0x8;
bool g_pictureTones = false;
uint8_t* g_lsb = nullptr;
uint8_t* g_msb = nullptr;

uint8_t* planeBuffer(GrayPlane plane) {
  uint8_t*& buf = plane == GrayPlane::Lsb ? g_lsb : g_msb;
  if (!buf) {
    buf = static_cast<uint8_t*>(heap_caps_calloc(epdiyDriver().geometry().bufferSize, 1, MALLOC_CAP_SPIRAM));
    if (!buf) LOG_ERR(TAG, "grey plane allocation failed");
  }
  return buf;
}

// Paint the planes' grey pixels over the B/W base the last display() left in
// the front buffer. The facade's framebuffer holds the last plane by now, not
// the page (see LgfxEpdDriver's overlayCanvasGray), so it is not used.
// Returns false when the planes select no pixel.
bool overlayGray() {
  if (!g_lsb || !g_msb) return false;
  bool any = false;
  uint8_t* front = epd_hl_get_framebuffer(&g_hl);
  const uint32_t total = epdiyDriver().geometry().bufferSize;
  const uint8_t dark = g_pictureTones ? kPictureDark : kGrayDark;
  const uint8_t light = g_pictureTones ? kPictureLight : kGrayLight;
  for (uint32_t i = 0; i < total; ++i) {
    const uint8_t l = g_lsb[i];
    const uint8_t m = g_msb[i];
    if ((l | m) == 0) continue;
    any = true;
    uint8_t* px = front + i * 4;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      const uint8_t mask = 0x80 >> bit;
      if (((l | m) & mask) == 0) continue;
      const uint8_t level = (m & mask) && !(l & mask) ? light : dark;
      uint8_t& pair = px[bit / 2];
      pair = (bit & 1) ? static_cast<uint8_t>((pair & 0x0F) | (level << 4)) : static_cast<uint8_t>((pair & 0xF0) | level);
    }
  }
  return any;
}

// A 16-level image's ink (0 white .. 15 darkest, even steps) to the waveform
// level that shows it, interpolated from the ramp scan above (levels 3/5/7/10
// at 22/40/62/86% of the way from black to the paper).
constexpr uint8_t kInkLevel[16] = {15, 13, 10, 9, 8, 8, 7, 6, 6, 5, 4, 4, 3, 2, 1, 0};

// Changed 8-pixel groups at or below this fraction of the panel take the DU
// small-change pass; larger changes keep the whole-panel passes, where DU
// left ghosts.
constexpr uint32_t kLargeChangeDivisor = 4;

// A windowed gray16 pass takes the exact Tuned table only when grey bytes are
// more than this ratio of the changed bytes. A mostly black/white edit with a
// handful of grey anti-aliasing bytes (a key flash clearing back to rest)
// keeps the Du: the tuned window would mostly exist to converge the big
// black/white part, which Du converges faster and better, and the few grey
// bytes rest where the next whole-panel pass finds them.
constexpr uint32_t kWindowTunedGrayRatio = 8;

// 16-level images are drawn with the calibration table (setGray16Levels),
// built from these numbers.
bool g_tuned = false;
uint8_t g_tunedPaths[16][3] = {};
// The glass holds ink from an every-pixel pass of the built-in table. It is
// driven deeper than the calibration table's clearing reaches, so the next
// calibrated frame starts from a clear.
bool g_deepInk = false;
// The glass holds a frame of a built-in table (every pixel or changed pixels);
// its ink is deeper than the calibration table's clearing reaches.
bool g_builtinInk = false;

// Map a 16-level image into EPDiy's front buffer (see displayGray16Image),
// counting changed 2-pixel bytes and whether any changed pixel holds a
// non-endpoint level, which a Du pass would snap to black or white.
uint32_t mapGray16Image(const uint8_t* levels, bool& approx) {
  uint8_t* front = epd_hl_get_framebuffer(&g_hl);
  const uint32_t total = epdiyDriver().geometry().bufferSize * 4;
  uint32_t changed = 0;
  approx = false;
  if (g_tuned) {
    // Level 15 - ink with the nibbles swapped is ~byte with the nibbles
    // swapped, four bytes at a time (upstream's bulk path).
    uint32_t* frontWords = reinterpret_cast<uint32_t*>(front);
    for (uint32_t i = 0; i < total / 4; ++i) {
      uint32_t word;
      memcpy(&word, levels + i * 4, 4);
      word = ~word;
      const uint32_t next = ((word >> 4) & 0x0F0F0F0Fu) | ((word << 4) & 0xF0F0F0F0u);
      const uint32_t diff = frontWords[i] ^ next;
      if (diff) {
        for (uint32_t b = 0; b < 4; ++b) {
          if (!((diff >> (b * 8)) & 0xFF)) continue;
          ++changed;  // a changed byte is one pixel pair the DU pass would drive
          const uint8_t n = static_cast<uint8_t>(next >> (b * 8));
          approx = approx || ((n & 0x0F) > 0 && (n & 0x0F) < 15) || ((n >> 4) > 0 && (n >> 4) < 15);
        }
      }
      frontWords[i] = next;
    }
    return changed;
  }
  for (uint32_t i = 0; i < total; ++i) {
    const uint8_t left = levels[i] >> 4, right = levels[i] & 0x0F;
    const uint8_t next = static_cast<uint8_t>(kInkLevel[left] | (kInkLevel[right] << 4));
    if (front[i] != next) {
      changed++;
      approx = approx || (left > 0 && left < 15) || (right > 0 && right < 15);
    }
    front[i] = next;
  }
  return changed;
}

// mapGray16Image for one window: the window's rows are mapped across the full
// line width (the scan's column masking honors the window's x extent), so the
// caller must pass image rows that are current for the whole width of those
// rows. Rows outside the window are left untouched in the front buffer.
uint32_t mapGray16ImageWindow(const uint8_t* levels, const uint16_t winY, const uint16_t winH, bool& approx,
                              uint32_t& grayChanged) {
  uint8_t* front = epd_hl_get_framebuffer(&g_hl);
  const PanelGeometry geo = epdiyDriver().geometry();
  const uint32_t rowBytes = geo.width / 2;  // two 4-bit pixels per byte
  uint32_t changed = 0;
  uint32_t gray = 0;
  approx = false;
  for (uint16_t r = 0; r < winH; ++r) {
    uint8_t* frontRow = front + (static_cast<uint32_t>(winY) + r) * rowBytes;
    const uint8_t* levelsRow = levels + (static_cast<uint32_t>(winY) + r) * rowBytes;
    for (uint32_t i = 0; i < rowBytes; ++i) {
      const uint8_t left = levelsRow[i] >> 4, right = levelsRow[i] & 0x0F;
      const uint8_t next = g_tuned ? static_cast<uint8_t>((15 - left) | ((15 - right) << 4))
                                   : static_cast<uint8_t>(kInkLevel[left] | (kInkLevel[right] << 4));
      if (frontRow[i] != next) {
        changed++;
        const bool grayTarget = (left > 0 && left < 15) || (right > 0 && right < 15);
        approx = approx || grayTarget;
        if (grayTarget) ++gray;
      }
      frontRow[i] = next;
    }
  }
  grayChanged = gray;
  return changed;
}

// How a frame reaches the glass.
enum class Draw : uint8_t {
  Gc16Reinforced,  // trimmed transitions with gentle black/white same-color reinforcement
  Gc16All,      // every pixel, unchanged ones included: each is driven through black and back
  Gc16Clean,    // every pixel to white with the full table, then every pixel from white
  Tuned,        // calibration table: changed pixels cleared to white, then driven to their level
  TunedClean,   // one black/white clear cycle, then every pixel from white with the calibration table
  TunedCleanFromFront,  // one black/white clear cycle, then every pixel from white, except that a pixel
                        // turning white is cleared from its recorded level
  Du,           // changed pixels driven straight to black/white: a few frames, grey lands as its nearest tone
};

// Which pass a B/W request wants. `changed` counts 8-pixel groups of `total`;
// false when the glass already shows the frame and nothing needs driving.
// Full and Half drive every pixel (driving only the changed ones left traces
// of earlier frames); a small Fast change takes DU on the changed pixels.
bool planDraw(const RefreshMode mode, const uint32_t changed, const uint32_t total, Draw& how) {
  how = mode == RefreshMode::Fast ? Draw::Gc16Reinforced : Draw::Gc16All;
  if (g_firstFrameAllPixels || g_resyncPending) {
    how = g_firstFrameAllPixels ? Draw::Gc16Clean : Draw::Gc16All;
    g_resyncPending = false;
    g_firstFrameAllPixels = false;
    return true;
  }
  if (mode != RefreshMode::Fast) return true;
  if (changed == 0 && g_glassMatchesFront) return false;  // nothing to drive
  if (changed <= total / kLargeChangeDivisor) {
    // A keypress or a list move changes a sliver of the screen; DU drives
    // those pixels in a few frames instead of sweeping the whole panel.
    how = Draw::Du;
  }
  return true;
}

// Which pass a 16-level image wants. `changed` counts 2-pixel bytes of
// `total`; false when the glass already shows the image. An approximated Du
// frame does not count: a zero-change request over one falls through to the
// initial whole-panel pass, which redraws the snapped grey edges exactly.
bool planGray16(const bool fast, const uint32_t changed, const uint32_t total, Draw& how) {
  // With the calibration table a clean (not fast) image is drawn from a
  // cleared screen, so its levels are the table's own.
  how = g_tuned ? (fast ? Draw::Tuned : Draw::TunedClean) : (fast ? Draw::Gc16Reinforced : Draw::Gc16All);
  if (g_firstFrameAllPixels) {
    how = g_tuned ? Draw::TunedClean : Draw::Gc16Clean;
    g_resyncPending = false;
    g_firstFrameAllPixels = false;
  } else if (g_resyncPending) {
    how = Draw::Gc16All;
    g_resyncPending = false;
  } else if (g_tuned && g_builtinInk) {
    // Builtin-table ink (an every-pixel or changed-pixels frame) sits deeper
    // than the calibration table's clearing reaches: clear it from the
    // recorded level when the glass matches, else from a cleared screen.
    how = g_glassMatchesFront ? Draw::TunedCleanFromFront : Draw::TunedClean;
  } else if (fast && changed == 0 && g_glassMatchesFront && !g_grayApprox) {
    return false;  // already on the glass
  } else if (fast && changed > 0 && changed <= total / kLargeChangeDivisor) {
    // Same small-change rule as planDraw(): interactive edits take DU on the
    // changed pixels, and grey targets snap to their nearest tone until a
    // whole-panel pass redraws them.
    how = Draw::Du;
  }
  return true;
}

// Deferred refresh (see the member displayStart/displayFinish): wait out a
// pass in flight; queuePass (below) stages the next one for the worker task.
void waitPass();

bool drawFront(Draw how, const bool grayApprox = false, const EpdRect* window = nullptr) {
  xSemaphoreTake(g_powerLock, portMAX_DELAY);
  const int64_t startUs = esp_timer_get_time();
  esp_timer_stop(g_powerOffTimer);
  if (!g_powered) {
    epd_poweron();
    g_powered = true;
  }
  const int64_t poweredUs = esp_timer_get_time();
  if (!metalioplus::panelPowerGood()) {
    LOG_ERR(TAG, "panel power failed; frame not drawn");
    powerOffLocked();
    g_glassMatchesFront = false;
    xSemaphoreGive(g_powerLock);
    return false;
  }
  const int temperature = static_cast<int>(epd_ambient_temperature());
  // The trimmed table reinforces same-color endpoints; cleanup keeps the full erase/redraw table.
  const EpdWaveform* fast = my_waveform_fast();
  // The stock DU mode sweeps 20 phases (~420 ms measured); the short DU table
  // drives the same black/white endpoints in 8, which interactive edits need.
  const EpdWaveform* shortDu = my_waveform_short_du();
  const EpdWaveform* waveform = how == Draw::Du && shortDu
                                     ? shortDu
                                     : how == Draw::Gc16Reinforced && fast ? fast : &MY_WAVEFORM;
#ifdef MY_WAVEFORM_HAS_TUNED
  if ((how == Draw::Tuned || how == Draw::TunedClean || how == Draw::TunedCleanFromFront) && my_waveform_tuned())
    waveform = my_waveform_tuned();
#endif
  epd_hl_waveform(&g_hl, waveform);
  const auto run = [&]() -> enum EpdDrawError {
    switch (how) {
      case Draw::Tuned:
        return window != nullptr ? epd_hl_update_window(&g_hl, MODE_GC16, temperature, *window)
                                 : epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature);
      case Draw::TunedClean: {
        const enum EpdDrawError cleared = epd_clear_once_checked();
        return cleared == EPD_DRAW_SUCCESS ? epd_hl_update_screen_from_white(&g_hl, MODE_GC16, temperature) : cleared;
      }
      case Draw::TunedCleanFromFront: {
        const enum EpdDrawError cleared = epd_clear_once_checked();
        if (cleared != EPD_DRAW_SUCCESS) return cleared;
        // The clear cycle left the glass near white, so a pixel with ink to
        // show is drawn from white; one turning white keeps its recorded level
        // as the start, so old ink gets the table's clearing frames as well.
        const uint8_t* fr = g_hl.front_fb;
        uint8_t* bk = g_hl.back_fb;
        const uint32_t n = static_cast<uint32_t>(epd_width()) * epd_height() / 2;
        for (uint32_t i = 0; i < n; ++i) {
          const uint8_t keepLow = (fr[i] & 0x0F) == 0x0F ? (bk[i] & 0x0F) : 0x0F;
          const uint8_t keepHigh = (fr[i] & 0xF0) == 0xF0 ? (bk[i] & 0xF0) : 0xF0;
          bk[i] = keepHigh | keepLow;
        }
        return epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature);
      }
      case Draw::Du:
        return window != nullptr ? epd_hl_update_window(&g_hl, MODE_DU, temperature, *window)
                                  : epd_hl_update_screen(&g_hl, MODE_DU, temperature);
      case Draw::Gc16Reinforced:
        // Only the trimmed table has gentle diagonals; retain differential fallback on allocation failure.
        return fast ? epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature)
                    : epd_hl_update_screen(&g_hl, MODE_GC16, temperature);
      case Draw::Gc16All:
        return epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature);
      case Draw::Gc16Clean: {
        // Drive every pixel to white with the full GC16 table first, as the
        // boot splash does, then draw the frame from white.
        const uint32_t n = static_cast<uint32_t>(epd_width()) * epd_height() / 2;
        uint8_t* frame = static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM));
        if (frame) {
          memcpy(frame, g_hl.front_fb, n);
          memset(g_hl.front_fb, 0xFF, n);
          const enum EpdDrawError whiteErr = epd_hl_update_screen_from_white(&g_hl, MODE_GC16, temperature);
          memcpy(g_hl.front_fb, frame, n);
          heap_caps_free(frame);
          if (whiteErr != EPD_DRAW_SUCCESS) return whiteErr;
        }
        return epd_hl_update_screen_from_white(&g_hl, MODE_GC16, temperature);
      }
    }
    return EPD_DRAW_SUCCESS;
  };
  enum EpdDrawError err = run();
  const int64_t drawnUs = esp_timer_get_time();
  if (err & EPD_DRAW_EMPTY_LINE_QUEUE) {
    // A line-stream fault aborts the waveform partway, leaving pixels half
    // driven. EPDiy only records a frame as drawn when it succeeds, so running
    // it again drives the same pixels from their recorded level to the target.
    LOG_ERR(TAG, "line stream fault; redrawing frame");
    err = run();
    // Still failing: drive every pixel on the next frame.
    if (err != EPD_DRAW_SUCCESS) g_resyncPending = true;
  }
  // The rails drop kPowerHoldUs after the last frame (see kPowerHoldUs).
  esp_timer_start_once(g_powerOffTimer, kPowerHoldUs);
  static const char* const kDrawNames[] = {"GC16 reinforced", "GC16 all", "GC16 clean", "tuned", "tuned clean",
                                           "tuned clean from front", "DU"};
  const int64_t endUs = esp_timer_get_time();
  const char* waveName = how == Draw::Du ? "short" : how == Draw::Gc16Reinforced && fast ? "trimmed" : "full";
  LOG_INF(TAG, "%s%s frame: %lld ms (power on %lld, waveform %lld) waveform=%s skipped=%d+%d result=0x%x",
          kDrawNames[static_cast<uint8_t>(how)], window != nullptr ? " window" : "",
          static_cast<long long>((endUs - startUs) / 1000),
          static_cast<long long>((poweredUs - startUs) / 1000), static_cast<long long>((drawnUs - poweredUs) / 1000),
          waveName, epd_last_leading_skip(), epd_last_trailing_skip(),
          static_cast<unsigned>(err));
  if (window == nullptr) {
    // Panel-wide bookkeeping: only a full pass speaks for the whole glass.
    // A window pass drove just its rows, so it neither re-establishes a
    // panel-wide match nor clears a panel-wide approximation.
    g_glassMatchesFront = err == EPD_DRAW_SUCCESS;
    // A Du frame that snapped grey targets to their nearest tone left the
    // glass approximating the front buffer; record that (a later unchanged
    // request then converges instead of skipping) and keep the match false.
    if (err == EPD_DRAW_SUCCESS) g_grayApprox = how == Draw::Du && grayApprox;
    if (g_grayApprox) g_glassMatchesFront = false;
    if (err == EPD_DRAW_SUCCESS) {
      g_deepInk = how == Draw::Gc16All || how == Draw::Gc16Clean;
      g_builtinInk = how == Draw::Gc16All || how == Draw::Gc16Clean || how == Draw::Gc16Reinforced;
    }
  } else if (err != EPD_DRAW_SUCCESS) {
    // A failed window pass may have driven its rows only partway, so the
    // glass no longer matches the front buffer there: force the next
    // whole-panel request to redraw instead of skipping a converged match.
    g_resyncPending = true;
  } else if (how == Draw::Du && grayApprox) {
    // A window Du frame snapped grey targets to their nearest tone, so its
    // rows only approximate the front buffer; record that so a later
    // unchanged whole-panel request redraws them instead of skipping.
    g_grayApprox = true;
  }
  if (err != EPD_DRAW_SUCCESS) LOG_ERR(TAG, "EPDiy update failed: 0x%x", static_cast<unsigned>(err));
  xSemaphoreGive(g_powerLock);
  return err == EPD_DRAW_SUCCESS;
}

// One pass in flight at a time: the displayStart()/displayGray16ImageStart()
// entries stage the frame into EPDiy's front buffer inline and hand the
// waveform to this pinned worker, so the UI loop keeps polling input while the
// panel scans; displayFinish() drains the flight. The facade serializes
// display calls, so this task's queue has a single producer.
// The rails' hold/drop is the driver's power-off timer's job (see kPowerHoldUs).
constexpr int kPassStackSize = 4096;
constexpr int kPassTimeoutMs = 10000;
TaskHandle_t g_passTask = nullptr;
SemaphoreHandle_t g_passDone = nullptr;
volatile bool g_passInFlight = false;
Draw g_queuedDraw = Draw::Gc16All;
bool g_queuedGrayApprox = false;
EpdRect g_queuedWindow = {0, 0, 0, 0};
bool g_queuedWindowed = false;

void epdiyPassTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    drawFront(g_queuedDraw, g_queuedGrayApprox, g_queuedWindowed ? &g_queuedWindow : nullptr);
    g_passInFlight = false;  // before the give, so the next queue waits on the semaphore
    xSemaphoreGive(g_passDone);
  }
}

bool ensurePassTask() {
  if (g_passTask) return true;
  g_passDone = xSemaphoreCreateBinary();
  if (!g_passDone) return false;
  if (xTaskCreatePinnedToCore(epdiyPassTask, "epdiy_pass", kPassStackSize, nullptr, 2, &g_passTask, 0) != pdPASS) {
    vSemaphoreDelete(g_passDone);
    g_passDone = nullptr;
    return false;
  }
  return true;
}

// Block until an in-flight pass finishes. The worker gives a token after
// every pass, waited or not; the loop drains a stale one so a completed
// pass can't satisfy the wait for a live one. On timeout the flight stays
// pending (later waits retry) and a resync is forced once the hardware
// recovers, rather than corrupting a scan that may still be running.
void waitPass() {
  while (g_passInFlight) {
    if (xSemaphoreTake(g_passDone, pdMS_TO_TICKS(kPassTimeoutMs)) != pdTRUE) {
      LOG_ERR(TAG, "deferred pass timed out; forcing a resync");
      g_resyncPending = true;
      g_glassMatchesFront = false;
      return;
    }
  }
}

// Hand a planned pass to the worker. False (and nothing drawn) when the task
// could not be created; callers then fall back to the blocking path.
bool queuePass(Draw how, bool grayApprox, const EpdRect* window = nullptr) {
  waitPass();
  if (!ensurePassTask()) return false;
  g_queuedDraw = how;
  g_queuedGrayApprox = grayApprox;
  g_queuedWindowed = window != nullptr;
  if (window != nullptr) g_queuedWindow = *window;
  g_passInFlight = true;
  xTaskNotifyGive(g_passTask);
  return true;
}

}  // namespace

PanelGeometry EpdiyDriver::geometry() const {
  const uint16_t w = BoardConfig::ACTIVE.displayWidth;
  const uint16_t h = BoardConfig::ACTIVE.displayHeight;
  const uint16_t wb = w / 8;
  return {w, h, wb, static_cast<uint32_t>(wb) * h};
}

// TPS65185 kick-back measurement: frames with EPDiy's NULL waveform scan the
// gates without driving any pixel while the chip samples the VCOM pin. Readings
// outside the range count as failures (0).
int measureVcomMv() {
  constexpr int kMinMv = 500;
  constexpr int kMaxMv = 3500;
  constexpr int kMaxFrames = 60;
  int mv = 0;
  epd_hl_waveform(&g_hl, &epdiy_NULL);
  epd_poweron();
  if (metalioplus::panelPowerGood() && metalioplus::vcomKickbackStart()) {
    uint8_t* fb = epd_hl_get_framebuffer(&g_hl);
    const size_t n = static_cast<size_t>(epd_width()) * epd_height() / 2;
    for (int i = 0; i < kMaxFrames && mv == 0; ++i) {
      memset(fb, (i & 1) ? 0xFF : 0x00, n);
      epd_hl_update_screen(&g_hl, MODE_DU, 25);
      mv = metalioplus::vcomKickbackRead();
    }
    metalioplus::vcomKickbackStop();
  }
  epd_poweroff();
  epd_hl_waveform(&g_hl, &MY_WAVEFORM);
  LOG_INF(TAG, "VCOM kick-back read %d mV", mv);
  return mv >= kMinMv && mv <= kMaxMv ? mv : 0;
}

void EpdiyDriver::begin(EpdBus& bus) {
  (void)bus;
  if (g_started) return;
  g_started = true;
  buildExpandTable();
  g_powerLock = xSemaphoreCreateMutex();
  const esp_timer_create_args_t timerArgs = {.callback = powerOffTimerFired, .name = "epd_power_off"};
  esp_timer_create(&timerArgs, &g_powerOffTimer);
  // EPD_LUT_64K selects the S31 pixel-pair lookup; the 1K lookup underruns the
  // LCD stream on this panel (see libs/display/Epdiy/NOTICE.md).
  epd_init(&metalioplus::epdBoard(), &E0470A14_AF, EPD_LUT_64K);
  epd_set_vcom(metalioplus::DEFAULT_VCOM_MV);
  epd_set_rotation(EPD_ROT_LANDSCAPE);
  my_waveform_init();
  g_hl = epd_hl_init(&MY_WAVEFORM);
  // Measured on every boot, before phase skipping is on: the
  // measurement needs every (empty) phase clocked through the panel.
  const int vcomMv = measureVcomMv();
  if (vcomMv > 0) epd_set_vcom(vcomMv);
  LOG_INF(TAG, "VCOM -%d mV%s", vcomMv > 0 ? vcomMv : metalioplus::DEFAULT_VCOM_MV, vcomMv > 0 ? " (measured)" : "");
  // Skip leading phases only when none of the selected transitions drive a pixel.
  epd_set_leading_skip(true);
  // The glass is not cleared here: the first frame starts with a clear cycle
  // (see g_firstFrameAllPixels), since the glass may still show the image
  // from before the boot.
  epd_hl_set_all_white(&g_hl);
  if (!ensurePassTask()) LOG_ERR(TAG, "pass task unavailable; refreshes stay blocking");
  g_firstFrameAllPixels = true;
}

void EpdiyDriver::requestResync(uint8_t settlePasses) {
  // One full GC16 pass already drives every pixel to its target here.
  (void)settlePasses;
  g_resyncPending = true;
}

void EpdiyDriver::skipInitialResync() { g_resyncPending = false; }

void EpdiyDriver::setGlassFrame(EpdBus& bus, const uint8_t* bw) {
  (void)bus;
  waitPass();
  if (!g_started || !bw) return;
  expandFrame(bw);
  memcpy(g_hl.back_fb, epd_hl_get_framebuffer(&g_hl), static_cast<size_t>(geometry().bufferSize) * 4);
  g_firstFrameAllPixels = false;
  g_resyncPending = true;
  g_glassMatchesFront = true;
}

void EpdiyDriver::deepSleep(EpdBus& bus) {
  (void)bus;
  // Redraw the completed sleep image on every pixel, unless it already was.
  waitPass();
  if (g_started && g_glassMatchesFront && !g_deepInk) drawFront(Draw::Gc16All);
  if (!g_started) return;
  xSemaphoreTake(g_powerLock, portMAX_DELAY);
  powerOffLocked();
  xSemaphoreGive(g_powerLock);
}

void EpdiyDriver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)bus;
  (void)prev;
  (void)turnOff;  // the timer drops the rails after the hold window
  waitPass();
  if (!g_started || !fb) return;
  const uint32_t changed = expandFrame(fb);
  g_basePending = false;  // a plain frame replaces any staged grayscale base
  Draw how;
  if (!planDraw(mode, changed, geometry().bufferSize, how)) return;
  drawFront(how);
}

bool EpdiyDriver::supportsAsyncDisplay() const { return g_passTask != nullptr; }

bool EpdiyDriver::displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)prev;
  // A turnOff caller expects the frame complete when the call returns, so it
  // stays on the blocking path.
  if (turnOff) {
    display(bus, fb, prev, mode, turnOff);
    return false;
  }
  waitPass();
  if (!g_started || !fb) return false;
  const uint32_t changed = expandFrame(fb);
  g_basePending = false;  // a plain frame replaces any staged grayscale base
  Draw how;
  if (!planDraw(mode, changed, geometry().bufferSize, how)) return false;
  if (queuePass(how, /*grayApprox=*/false)) return true;
  drawFront(how);  // no worker: complete inline, as a false return promises
  return false;
}

void EpdiyDriver::displayFinish(EpdBus& bus, const uint8_t* fb) {
  (void)bus;
  (void)fb;  // EPDiy keeps its own front buffer; the host frame is not re-read
  waitPass();
}

void EpdiyDriver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  (void)bus;
  uint8_t* dst = planeBuffer(GrayPlane::Lsb);
  if (dst && lsb) memcpy(dst, lsb, geometry().bufferSize);
}

void EpdiyDriver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  (void)bus;
  uint8_t* dst = planeBuffer(GrayPlane::Msb);
  if (dst && msb) memcpy(dst, msb, geometry().bufferSize);
}

void EpdiyDriver::writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                           uint16_t numRows) {
  (void)bus;
  uint8_t* dst = planeBuffer(plane);
  if (!dst || !rows) return;
  const PanelGeometry geom = geometry();
  memcpy(dst + static_cast<uint32_t>(yStart) * geom.widthBytes, rows, static_cast<size_t>(numRows) * geom.widthBytes);
}

void EpdiyDriver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                              bool factoryMode) {
  (void)bus;
  (void)fb;
  (void)turnOff;
  (void)lut;
  (void)factoryMode;
  waitPass();
  if (!g_started) return;
  const bool grey = overlayGray();
  if (!grey && !g_basePending) return;
  // One waveform for the staged base and grey pixels, using the base refresh mode.
  Draw how = Draw::Gc16Reinforced;
  if (g_basePending) {
    if (g_baseMode != RefreshMode::Fast || g_resyncPending) how = Draw::Gc16All;
    if (g_firstFrameAllPixels) how = Draw::Gc16Clean;
    g_resyncPending = false;
    g_firstFrameAllPixels = false;
    g_basePending = false;
  }
  drawFront(how);
}

void EpdiyDriver::setOverlayFullTone(bool fullTone) { g_pictureTones = fullTone; }

void EpdiyDriver::displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) {
  (void)bus;
  (void)turnOff;
  waitPass();
  if (!g_started || !fb) return;
  expandFrame(fb);
  g_basePending = true;
  g_baseMode = fallback;
  // Until displayGray() draws it, the glass no longer matches the front buffer.
  g_glassMatchesFront = false;
}

bool EpdiyDriver::setGray16Levels(EpdBus& bus, const uint8_t (*paths)[3]) {
  (void)bus;
#ifdef MY_WAVEFORM_HAS_TUNED
  if (!g_started) return false;
  waitPass();  // never rebuild a table a queued pass may read
  if (!paths) {
    g_tuned = false;
    return true;
  }
  // The image's level l is EPDiy level 15 - l.
  my_tuned_level_t levels[16];
  for (int ink = 0; ink < 16; ++ink) levels[15 - ink] = {paths[ink][0], paths[ink][1], paths[ink][2]};
  if (my_waveform_tuned_set(levels) == 0) return false;
  memcpy(g_tunedPaths, paths, sizeof(g_tunedPaths));
  g_tuned = true;
  return true;
#else
  (void)paths;
  return false;
#endif
}

bool EpdiyDriver::getGray16Levels(uint8_t (*paths)[3]) const {
#ifdef MY_WAVEFORM_HAS_TUNED
  if (!g_started || !paths) return false;
  if (!g_tuned) {
    my_tuned_level_t levels[16];
    my_waveform_tuned_defaults(levels);
    for (int ink = 0; ink < 16; ++ink) {
      paths[ink][0] = levels[15 - ink].black;
      paths[ink][1] = levels[15 - ink].pull;
      paths[ink][2] = levels[15 - ink].clear;
    }
    return true;
  }
  memcpy(paths, g_tunedPaths, sizeof(g_tunedPaths));
  return true;
#else
  (void)paths;
  return false;
#endif
}

bool EpdiyDriver::displayGray16Image(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast) {
  (void)bus;
  (void)turnOff;  // the rails are always dropped after a frame
  waitPass();
  if (!g_started || !levels) return false;
  bool approx = false;
  const uint32_t changed = mapGray16Image(levels, approx);
  g_basePending = false;  // the image replaces any staged grayscale base
  Draw how;
  if (!planGray16(fast, changed, geometry().bufferSize * 4, how)) return true;
  const bool duApprox = how == Draw::Du && approx;
  // The renderer falls back to its B/W frame on false, which would draw over a
  // gray image the glass already shows exactly or as an accepted approximation.
  const bool shown = drawFront(how, duApprox);
  return shown && (g_glassMatchesFront || duApprox);
}

bool EpdiyDriver::displayGray16ImageStart(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast, bool* consumed) {
  (void)bus;
  // The power-off timer drops the rails after every frame (see the blocking
  // variant), so turnOff needs no caller-side sequencing and never blocks
  // deferral.
  (void)turnOff;
  waitPass();
  if (!g_started || !levels) {
    if (consumed) *consumed = false;
    return false;
  }
  bool approx = false;
  const uint32_t changed = mapGray16Image(levels, approx);
  g_basePending = false;  // the image replaces any staged grayscale base
  Draw how;
  if (!planGray16(fast, changed, geometry().bufferSize * 4, how)) {
    if (consumed) *consumed = true;  // the glass already shows it
    return false;
  }
  const bool duApprox = how == Draw::Du && approx;
  if (queuePass(how, duApprox)) {
    if (consumed) *consumed = true;
    return true;
  }
  const bool shown = drawFront(how, duApprox);  // no worker: complete inline, as a false return promises
  if (consumed) *consumed = shown && (g_glassMatchesFront || duApprox);
  return false;
}

bool EpdiyDriver::supportsGray16ImageWindow() const {
  return g_started;
}

bool EpdiyDriver::displayGray16ImageWindowStart(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast,
                                                uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool* consumed) {
  (void)bus;
  (void)turnOff;  // the timer drops the rails after the hold window
  (void)fast;     // a window request is by construction a fast interactive edit
  waitPass();
  const PanelGeometry geo = geometry();
  if (x >= geo.width || y >= geo.height || w == 0 || h == 0) {
    if (consumed) *consumed = false;
    return false;
  }
  if (x + w > geo.width) w = geo.width - x;
  if (y + h > geo.height) h = geo.height - y;
  if (!g_started || !levels || g_resyncPending || g_firstFrameAllPixels || (g_tuned && g_builtinInk)) {
    // A pending resync, first frame, or built-in-table ink (deeper than the
    // calibration table's clearing reaches) wants a whole-panel pass; let the
    // caller take the full path that handles it.
    if (consumed) *consumed = false;
    return false;
  }
  bool approx = false;
  uint32_t grayChanged = 0;
  const uint32_t changed = mapGray16ImageWindow(levels, y, h, approx, grayChanged);
  g_basePending = false;  // the image replaces any staged grayscale base
  if (changed == 0 && g_glassMatchesFront && !g_grayApprox) {
    if (consumed) *consumed = true;  // the glass already shows the window
    return false;
  }
  const EpdRect window = {x, y, w, h};
  // Du has only black/white endpoints, so it snaps the window's true grey
  // chrome to black/white and leaves it there — no whole-panel pass runs
  // mid-typing to converge the approximation — so grey-heavy window diffs
  // (see kWindowTunedGrayRatio) drive the exact Tuned pass on their rows.
  const Draw how = g_tuned && approx && grayChanged * kWindowTunedGrayRatio > changed ? Draw::Tuned : Draw::Du;
  const bool duApprox = how == Draw::Du && approx;
  if (queuePass(how, duApprox, &window)) {
    if (consumed) *consumed = true;
    return true;
  }
  const bool shown = drawFront(how, duApprox, &window);
  // The inline draw already put the window on the glass; the panel-wide
  // match flag may legitimately still be false (an earlier approximation), so
  // success here speaks only for the window.
  if (consumed) *consumed = shown;
  return false;
}

PanelDriver& epdiyDriver() {
  static EpdiyDriver instance;
  return instance;
}

#endif  // FREEINK_DRIVER_EPDIY

}  // namespace freeink
