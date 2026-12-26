#include "SquidDriver.h"

#include <BoardConfig.h>

#if FREEINK_DRIVER_SQUID
#include <SquidPanel.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>

#if __has_include(<Logging.h>)
#include <Logging.h>
#else
#define LOG_INF ESP_LOGI
#define LOG_ERR ESP_LOGE
#endif

#include <atomic>
#include <cstring>

#endif

namespace freeink {

#if FREEINK_DRIVER_SQUID
namespace {

constexpr const char* TAG = "squid_drv";

// NVS namespace shared with UcVcom.cpp.
constexpr char kVcomNvsNamespace[] = "freeink_epd";
constexpr char kVcomNvsKey[] = "vcom_mv";
// Automatic calibrations started. Counted before each one, so a crash cannot
// repeat it on every boot.
constexpr char kVcomAutoAttemptsNvsKey[] = "vcom_mv_auto";
constexpr int32_t kVcomAutoAttemptLimit = 3;
// The rails stay up this long after a frame, with VCOM off, so the next frame
// skips the power-up.
constexpr uint32_t kPowerHoldMs = 30 * 1000;
// A stored VCOM outside this range is ignored.
constexpr int kVcomMinMillivolts = 500;
constexpr int kVcomMaxMillivolts = 5000;

// Changes up to 1/kLargeChangeDivisor of the panel use DU.
constexpr uint32_t kLargeChangeDivisor = 4;

struct State {
  bool started = false;
  std::atomic<bool> shuttingDown{false};  // a restart has begun: draw nothing more
  squid_display_t* display = nullptr;
  uint8_t* front = nullptr;  // the next image, 4 bits per pixel
  uint8_t* lsb = nullptr;    // grey overlay selector planes, 1 bit per pixel
  uint8_t* msb = nullptr;
  size_t imageBytes = 0;
  bool pictureTones = false;

  bool resyncPending = false;      // the next frame drives every pixel
  bool glassMatchesFront = false;  // the glass shows the last image put in front
  bool glassDisturbed = false;     // by a VCOM calibration, until the next draw
  bool basePending = false;        // front holds a grey overlay's B/W base, not drawn yet
  RefreshMode baseMode = RefreshMode::Fast;
  bool deepInk = false;  // the last draw drove every pixel

  TaskHandle_t passTask = nullptr;
  SemaphoreHandle_t passDone = nullptr;
  bool passInFlight = false;
};
State state;

// ---- images ----

// One 1-bpp byte (MSB = leftmost pixel, set = white) as four 4-bpp bytes,
// even pixel in the low nibble, 0 = black, 15 = white.
uint32_t g_expand[256];

void buildExpandTable() {
  for (int byte = 0; byte < 256; ++byte) {
    uint32_t expanded = 0;
    for (int pair = 0; pair < 4; ++pair) {
      const uint8_t even = (byte & (0x80 >> (2 * pair))) ? 0x0F : 0x00;
      const uint8_t odd = (byte & (0x40 >> (2 * pair))) ? 0xF0 : 0x00;
      expanded |= static_cast<uint32_t>(even | odd) << (8 * pair);
    }
    g_expand[byte] = expanded;
  }
}

// Expands the facade's frame into the front image; returns how many 8-pixel
// groups differ from the front image before.
uint32_t expandFrame(const uint8_t* fb, bool inverted = false) {
  auto* front = reinterpret_cast<uint32_t*>(state.front);
  const uint32_t total = static_cast<uint32_t>(state.imageBytes / 4);
  uint32_t changed = 0;
  for (uint32_t group = 0; group < total; ++group) {
    const uint32_t next = g_expand[fb[group] ^ (inverted ? 0xFF : 0)];
    changed += front[group] != next;
    front[group] = next;
  }
  return changed;
}

uint8_t* planeBuffer(GrayPlane plane) {
  uint8_t*& buf = plane == GrayPlane::Lsb ? state.lsb : state.msb;
  if (!buf) {
    buf = static_cast<uint8_t*>(heap_caps_calloc(state.imageBytes / 4, 1, MALLOC_CAP_SPIRAM));
    if (!buf) LOG_ERR(TAG, "grey plane allocation failed");
  }
  return buf;
}

// Paints the planes' grey pixels over the B/W base in the front image.
// Returns false when the planes select no pixel.
bool overlayGray() {
  if (!state.lsb || !state.msb) return false;
  bool any = false;
  const uint32_t total = static_cast<uint32_t>(state.imageBytes / 4);
  const uint8_t dark = state.pictureTones ? SQUID_PANEL.greys.pictureDark : SQUID_PANEL.greys.textDark;
  const uint8_t light = state.pictureTones ? SQUID_PANEL.greys.pictureLight : SQUID_PANEL.greys.textLight;
  for (uint32_t group = 0; group < total; ++group) {
    const uint8_t lsb = state.lsb[group];
    const uint8_t msb = state.msb[group];
    if ((lsb | msb) == 0) continue;
    any = true;
    uint8_t* pixelPairs = state.front + group * 4;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      const uint8_t mask = 0x80 >> bit;
      if (((lsb | msb) & mask) == 0) continue;
      const uint8_t level = (msb & mask) && !(lsb & mask) ? light : dark;
      uint8_t& pair = pixelPairs[bit / 2];
      pair = (bit & 1) ? static_cast<uint8_t>((pair & 0x0F) | (level << 4))
                       : static_cast<uint8_t>((pair & 0xF0) | level);
    }
  }
  return any;
}

// A 16-level image (0 white .. 15 darkest, left pixel in the high nibble) into
// the front image. Returns the number of changed 2-pixel bytes; grayTargets is
// set when a changed byte holds a grey, which DU cannot draw.
uint32_t mapGray16Image(const uint8_t* levels, bool& grayTargets, bool inverted = false) {
  auto* frontWords = reinterpret_cast<uint32_t*>(state.front);
  const uint32_t words = static_cast<uint32_t>(state.imageBytes / 4);
  uint32_t changed = 0;
  grayTargets = false;
  for (uint32_t index = 0; index < words; ++index) {
    uint32_t word;
    memcpy(&word, levels + index * 4, 4);
    if (!inverted) word = ~word;
    const uint32_t next = ((word >> 4) & 0x0F0F0F0Fu) | ((word << 4) & 0xF0F0F0F0u);
    const uint32_t difference = frontWords[index] ^ next;
    for (uint32_t shift = 0; difference && shift < 32; shift += 8) {
      if (!((difference >> shift) & 0xFF)) continue;
      ++changed;
      const uint8_t even = (next >> shift) & 0x0F;
      const uint8_t odd = (next >> (shift + 4)) & 0x0F;
      grayTargets = grayTargets || (even > 0 && even < 15) || (odd > 0 && odd < 15);
    }
    frontWords[index] = next;
  }
  return changed;
}

// ---- passes ----

// Picks the pass for a B/W frame. False: nothing to draw.
bool planDraw(const RefreshMode mode, const uint32_t changed, const uint32_t total, squid_refresh_t& how) {
  how = mode == RefreshMode::Fast ? SQUID_REFRESH_PARTIAL : SQUID_REFRESH_FULL;
  if (state.resyncPending) {
    how = SQUID_REFRESH_FULL;
    state.resyncPending = false;
    return true;
  }
  if (mode != RefreshMode::Fast) return true;
  if (changed == 0 && state.glassMatchesFront) return false;
  if (changed <= total / kLargeChangeDivisor) how = SQUID_REFRESH_FAST;
  return true;
}

// Picks the pass for a 16-level image. False: nothing to draw.
bool planGray16(const bool fast, const uint32_t changed, const uint32_t total, const bool grayTargets,
                squid_refresh_t& how) {
  how = fast ? SQUID_REFRESH_PARTIAL : SQUID_REFRESH_FULL;
  if (state.resyncPending) {
    how = SQUID_REFRESH_FULL;
    state.resyncPending = false;
  } else if (fast && changed == 0 && state.glassMatchesFront) {
    return false;
  } else if (fast && changed > 0 && changed <= total / kLargeChangeDivisor) {
    how = grayTargets ? SQUID_REFRESH_PARTIAL : SQUID_REFRESH_FAST;
  }
  return true;
}

// Shows the front image. SQUID does more than asked when it does not know what
// the glass shows (first frame, after a failure).
bool drawFront(squid_refresh_t how) {
  if (state.shuttingDown) return false;
  squid_display_stats_t stats;
  const squid_err_t result = squid_display_update(state.display, state.front, how, &stats);
  static const char* const kRefreshNames[] = {"fast", "partial", "full", "clear"};
  LOG_INF(TAG, "%s: %lu ms (power on %lu), %d frames, %d rendered (max %ld us), %lu filler, frame %lu us, result %d",
          kRefreshNames[stats.refresh], static_cast<unsigned long>(stats.duration_us / 1000),
          static_cast<unsigned long>(stats.power_on_us / 1000), stats.update.frames_scanned,
          stats.update.frames_rendered, static_cast<long>(stats.update.render_max_us),
          static_cast<unsigned long>(stats.filler_frames), static_cast<unsigned long>(stats.average_frame_us),
          static_cast<int>(result));
  state.glassMatchesFront = result == SQUID_OK;
  if (result == SQUID_OK) {
    state.deepInk = stats.refresh >= SQUID_REFRESH_FULL;
    state.glassDisturbed = false;
  }
  return result == SQUID_OK;
}

// Passes run on a worker task, one at a time.
constexpr int kPassStackSize = 6144;
constexpr int kPassTimeoutMs = 10000;
squid_refresh_t g_queuedDraw = SQUID_REFRESH_FULL;

void passTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    drawFront(g_queuedDraw);
    xSemaphoreGive(state.passDone);
  }
}

bool ensurePassTask() {
  if (state.passTask) return true;
  state.passDone = xSemaphoreCreateBinary();
  if (!state.passDone) return false;
  if (xTaskCreatePinnedToCore(passTask, "squid_pass", kPassStackSize, nullptr, 2, &state.passTask, 0) != pdPASS) {
    vSemaphoreDelete(state.passDone);
    state.passDone = nullptr;
    return false;
  }
  return true;
}

void waitPass() {
  if (!state.passInFlight) return;
  while (xSemaphoreTake(state.passDone, pdMS_TO_TICKS(kPassTimeoutMs)) != pdTRUE) {
    LOG_ERR(TAG, "waiting for deferred pass");
  }
  state.passInFlight = false;
}

bool queuePass(squid_refresh_t how) {
  if (!ensurePassTask()) return false;
  g_queuedDraw = how;
  state.passInFlight = true;
  xTaskNotifyGive(state.passTask);
  return true;
}

// ---- VCOM ----

// The stored VCOM in mV, or 0 when there is none or it is out of range.
int loadStoredVcom() {
  nvs_handle_t nvs;
  if (nvs_open(kVcomNvsNamespace, NVS_READONLY, &nvs) != ESP_OK) return 0;
  int32_t millivolts = 0;
  const esp_err_t status = nvs_get_i32(nvs, kVcomNvsKey, &millivolts);
  nvs_close(nvs);
  if (status != ESP_OK || millivolts < kVcomMinMillivolts || millivolts > kVcomMaxMillivolts) return 0;
  return static_cast<int>(millivolts);
}

bool storeNvsInt(const char* key, int32_t value) {
  nvs_handle_t nvs;
  if (nvs_open(kVcomNvsNamespace, NVS_READWRITE, &nvs) != ESP_OK) return false;
  const bool stored = nvs_set_i32(nvs, key, value) == ESP_OK && nvs_commit(nvs) == ESP_OK;
  nvs_close(nvs);
  return stored;
}

int32_t autoCalibrationAttempts() {
  nvs_handle_t nvs;
  if (nvs_open(kVcomNvsNamespace, NVS_READONLY, &nvs) != ESP_OK) return 0;
  int32_t attempts = 0;
  const bool found = nvs_get_i32(nvs, kVcomAutoAttemptsNvsKey, &attempts) == ESP_OK;
  nvs_close(nvs);
  return found ? attempts : 0;
}

// Counts one more automatic calibration. False when the limit is reached or the
// count cannot be stored.
bool claimAutoCalibration() {
  const int32_t attempt = autoCalibrationAttempts() + 1;
  if (attempt > kVcomAutoAttemptLimit) {
    LOG_ERR(TAG, "no stored VCOM after %ld automatic calibrations; calibrateVcom() can still run",
            static_cast<long>(kVcomAutoAttemptLimit));
    return false;
  }
  if (!storeNvsInt(kVcomAutoAttemptsNvsKey, attempt)) {
    LOG_ERR(TAG, "no stored VCOM, and NVS is not writable: automatic calibration skipped");
    return false;
  }
  LOG_INF(TAG, "no stored VCOM: automatic calibration %ld of %ld", static_cast<long>(attempt),
          static_cast<long>(kVcomAutoAttemptLimit));
  return true;
}

// No update may be running. Returns the new VCOM in mV, or 0 on failure. A value
// that cannot be stored is applied until the next boot but counts as a failure.
int calibrateAndStoreVcom() {
  state.glassMatchesFront = false;
  state.glassDisturbed = true;
  int millivolts = 0;
  const squid_err_t result = squid_display_calibrate_vcom(state.display, &millivolts);
  if (result != SQUID_OK) {
    LOG_ERR(TAG, "VCOM calibration failed (result %d); VCOM unchanged", static_cast<int>(result));
    return 0;
  }
  LOG_INF(TAG, "VCOM calibrated: -%d mV", millivolts);
  if (!storeNvsInt(kVcomNvsKey, millivolts)) {
    LOG_ERR(TAG, "VCOM calibration: could not store %d mV; it is lost at the next boot", millivolts);
    return 0;
  }
  return millivolts;
}

// The facade draws in the profile's size and applies no mount transform.
bool panelMatchesProfile() {
  const auto& profile = BoardConfig::ACTIVE;
  const squid_panel_timing_t& panel = *SQUID_PANEL.board.panel;
  if (panel.width != profile.displayWidth || panel.height != profile.displayHeight) {
    LOG_ERR(TAG, "panel is %dx%d, but the board profile says %dx%d", panel.width, panel.height, profile.displayWidth,
            profile.displayHeight);
    return false;
  }
  if (profile.orientation.mirrorX || profile.orientation.mirrorY) {
    LOG_ERR(TAG, "mirrored panel mounts are not supported");
    return false;
  }
  return true;
}

}  // namespace

PanelGeometry SquidDriver::geometry() const {
  const uint16_t w = BoardConfig::ACTIVE.displayWidth;
  const uint16_t h = BoardConfig::ACTIVE.displayHeight;
  const uint16_t wb = w / 8;
  return {w, h, wb, static_cast<uint32_t>(wb) * h};
}

void SquidDriver::begin(EpdBus& bus) {
  (void)bus;
  if (state.started || !panelMatchesProfile()) return;
  buildExpandTable();
  state.imageBytes = static_cast<size_t>(geometry().bufferSize) * 4;
  if (!state.front) {
    state.front = static_cast<uint8_t*>(heap_caps_aligned_alloc(16, state.imageBytes, MALLOC_CAP_SPIRAM));
  }
  if (!state.front) {
    LOG_ERR(TAG, "image allocation failed");
    return;
  }
  memset(state.front, 0xFF, state.imageBytes);
  const int storedVcom = loadStoredVcom();
  squid_display_config_t config = {};
  config.board = &SQUID_PANEL.board;
  config.vcom_millivolts = storedVcom;
  config.power_hold_ms = kPowerHoldMs;
  const squid_err_t result = squid_display_create(&config, &state.display);
  if (result != SQUID_OK) {
    LOG_ERR(TAG, "display creation failed (result %d)", static_cast<int>(result));
    return;
  }
  LOG_INF(TAG, "SQUID ready: frame %lu us, VCOM %d mV (0: board default)",
          static_cast<unsigned long>(squid_display_timing(state.display)->frame_us), storedVcom);
  // The hold timer does not run across a restart.
  const esp_err_t handlerStatus = esp_register_shutdown_handler([] {
    state.shuttingDown = true;
    squid_display_power_off(state.display);
  });
  if (handlerStatus != ESP_OK) {
    LOG_ERR(TAG, "no shutdown handler (error %d): a restart can leave the panel on", static_cast<int>(handlerStatus));
  }
  state.started = true;
  // Before the first frame, since it disturbs the image.
  if (!storedVcom && claimAutoCalibration()) calibrateAndStoreVcom();
  if (!ensurePassTask()) LOG_ERR(TAG, "pass task unavailable; refreshes stay blocking");
}

void SquidDriver::requestResync(uint8_t settlePasses) {
  (void)settlePasses;
  waitPass();
  state.resyncPending = true;
}

void SquidDriver::skipInitialResync() {
  waitPass();
  state.resyncPending = false;
}

void SquidDriver::setGlassFrame(EpdBus& bus, const uint8_t* bw, bool inverted) {
  (void)bus;
  waitPass();
  if (!state.started || !bw) return;
  if (state.glassDisturbed) return;  // it no longer shows bw: the next draw clears it
  expandFrame(bw, inverted);
  squid_display_set_glass(state.display, state.front);
  state.resyncPending = true;
  state.glassMatchesFront = true;
}

void SquidDriver::deepSleep(EpdBus& bus) {
  (void)bus;
  waitPass();
  if (state.started && state.glassMatchesFront && !state.deepInk) drawFront(SQUID_REFRESH_FULL);
  if (!state.started) return;
  if (squid_display_power_off(state.display) != SQUID_OK) LOG_ERR(TAG, "sleeping with the panel still powered");
}

void SquidDriver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)bus;
  (void)prev;
  (void)turnOff;  // the timer drops the rails after the hold window
  waitPass();
  if (!state.started || !fb) return;
  const uint32_t changed = expandFrame(fb);
  state.basePending = false;
  squid_refresh_t how;
  if (!planDraw(mode, changed, geometry().bufferSize, how)) return;
  drawFront(how);
}

bool SquidDriver::supportsAsyncDisplay() const { return state.passTask != nullptr; }

bool SquidDriver::displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode,
                                 bool turnOff) {
  if (turnOff) {
    display(bus, fb, prev, mode, turnOff);
    return false;
  }
  waitPass();
  if (!state.started || !fb) return false;
  const uint32_t changed = expandFrame(fb);
  state.basePending = false;
  squid_refresh_t how;
  if (!planDraw(mode, changed, geometry().bufferSize, how)) return false;
  if (queuePass(how)) return true;
  drawFront(how);
  return false;
}

void SquidDriver::displayFinish(EpdBus& bus, const uint8_t* fb) {
  (void)bus;
  (void)fb;
  waitPass();
}

void SquidDriver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  (void)bus;
  uint8_t* dst = planeBuffer(GrayPlane::Lsb);
  if (dst && lsb) memcpy(dst, lsb, geometry().bufferSize);
}

void SquidDriver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  (void)bus;
  uint8_t* dst = planeBuffer(GrayPlane::Msb);
  if (dst && msb) memcpy(dst, msb, geometry().bufferSize);
}

void SquidDriver::writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                             uint16_t numRows) {
  (void)bus;
  uint8_t* dst = planeBuffer(plane);
  if (!dst || !rows) return;
  const PanelGeometry geom = geometry();
  memcpy(dst + static_cast<uint32_t>(yStart) * geom.widthBytes, rows, static_cast<size_t>(numRows) * geom.widthBytes);
}

void SquidDriver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                                bool factoryMode) {
  (void)bus;
  (void)fb;
  (void)turnOff;
  (void)lut;
  (void)factoryMode;
  waitPass();
  if (!state.started) return;
  const bool grey = overlayGray();
  if (!grey && !state.basePending) return;
  squid_refresh_t how = SQUID_REFRESH_PARTIAL;
  if (state.basePending) {
    if (state.baseMode != RefreshMode::Fast || state.resyncPending) how = SQUID_REFRESH_FULL;
    state.resyncPending = false;
    state.basePending = false;
  }
  drawFront(how);
}

void SquidDriver::setOverlayFullTone(bool fullTone) { state.pictureTones = fullTone; }

void SquidDriver::displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) {
  (void)bus;
  (void)turnOff;
  waitPass();
  if (!state.started || !fb) return;
  expandFrame(fb);
  state.basePending = true;
  state.baseMode = fallback;
  state.glassMatchesFront = false;
}

bool SquidDriver::displayGray16Image(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast, bool inverted) {
  (void)bus;
  (void)turnOff;
  waitPass();
  if (!state.started || !levels) return false;
  bool grayTargets = false;
  const uint32_t changed = mapGray16Image(levels, grayTargets, inverted);
  state.basePending = false;
  squid_refresh_t how;
  if (!planGray16(fast, changed, geometry().bufferSize * 4, grayTargets, how)) return true;
  return drawFront(how);
}

bool SquidDriver::displayGray16ImageStart(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast,
                                            bool* consumed) {
  (void)bus;
  (void)turnOff;
  waitPass();
  if (!state.started || !levels) {
    if (consumed) *consumed = false;
    return false;
  }
  bool grayTargets = false;
  const uint32_t changed = mapGray16Image(levels, grayTargets);
  state.basePending = false;
  squid_refresh_t how;
  if (!planGray16(fast, changed, geometry().bufferSize * 4, grayTargets, how)) {
    if (consumed) *consumed = true;
    return false;
  }
  if (queuePass(how)) {
    if (consumed) *consumed = true;
    return true;
  }
  const bool shown = drawFront(how);
  if (consumed) *consumed = shown;
  return false;
}

#if FREEINK_CAP_VCOM_CALIBRATION
int SquidDriver::calibrateVcom(EpdBus& bus) {
  (void)bus;
  waitPass();
  return state.started ? calibrateAndStoreVcom() : 0;
}
#endif

PanelDriver& squidDriver() {
  static SquidDriver instance;
  return instance;
}

#endif  // FREEINK_DRIVER_SQUID

}  // namespace freeink
