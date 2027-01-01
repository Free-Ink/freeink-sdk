#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#if defined(BOARD_HAS_PSRAM)
#include <esp_heap_caps.h>
#endif

namespace freeink {

// Which pixels a one-pass text page holds (codes 10 = hold, no drive).
//   Normal:    white that stays white, unless the charge map marks it hot.
//   HoldBlack: as Normal, and black that stays black.
//   Periodic:  white that stays white, hot or not; black is driven.
//   Clean:     nothing holds.
enum class TextPass : uint8_t { Normal, HoldBlack, Periodic, Clean };

// Which one-pass waveform the next text page uses, as stock firmware
// 26120701 picks it: the clean pass when a full refresh was asked for with
// the page known, the first-page waveform after an OTP GC, the periodic one
// every fourth page and after a clean pass, otherwise the normal one.
class TextPagePolicy {
 public:
  enum class Page : uint8_t { Normal, First, Periodic, Clean };
  Page next() const {
    if (_cleanNext) return Page::Clean;
    if (_afterGc) return Page::First;
    if (_afterClean || _pages >= 3) return Page::Periodic;
    return Page::Normal;
  }
  void requestClean() { _cleanNext = true; }
  void gcDone() { _afterGc = true; }
  void shown(Page page) {
    _pages = page == Page::Normal ? static_cast<uint8_t>(_pages < 0xff ? _pages + 1 : 0xff) : 0;
    _afterClean = page == Page::Clean;
    _cleanNext = _afterGc = false;
  }
  void reset() { *this = TextPagePolicy(); }
  static TextPass pass(Page page) {
    return page == Page::Clean ? TextPass::Clean : page == Page::Periodic ? TextPass::Periodic : TextPass::HoldBlack;
  }
  // First and clean pages run at the default VCOM_DC, the others lower.
  static bool defaultVcom(Page page) { return page == Page::First || page == Page::Clean; }
  // The lower VCOM_DC for the other pages, from the default one, as stock
  // firmware 26120701 derives it (0x14 gives 0x04).
  static uint8_t textVcom(uint8_t vcom) {
    return vcom >= 0x29 ? static_cast<uint8_t>(vcom - 0x20) : vcom > 0x10 ? static_cast<uint8_t>(vcom - 0x10) : 0;
  }

 private:
  uint8_t _pages = 0;
  bool _cleanNext = false, _afterClean = false, _afterGc = false;
};

// Charge-map doses (black, gray, hold, white) of a 245-byte one-pass profile,
// computed as stock firmware 26120701 does: for each row, the first phase of
// every group, frames x repeat x AB repeat, black positive.
inline void textProfileDoses(const uint8_t* profile, int doses[4]) {
  for (unsigned code = 0; code < 4; ++code) {
    const uint8_t* row = profile + 49 * (4 - code);  // rows 0x21..0x24 = white, hold, gray, black
    int dose = 0;
    for (unsigned g = 0; g < 7; ++g, row += 7) {
      const int frames = row[5] * (row[1] & 0x3f);
      const unsigned level = row[1] >> 6;
      dose += row[0] * (level == 1 ? frames : level == 2 ? -frames : 0);
    }
    doses[code] = dose;  // code 0 = black (row 0x24) ... 3 = white (row 0x21)
  }
}

// Full-target text path: black, one AA gray, and charge-aware white.
class X4ProTextAa {
public:
  // Base, low, high, ink, eight planes of charge and the hot mask.
  // Only composePass() needs the shown page's extra white and black planes.
  // Keep the default layout zero so static helpers can stay in BSS.
  enum class Layout : uint8_t { AllPasses, NormalOnly };

  ~X4ProTextAa() { free(_storage); }
  constexpr explicit X4ProTextAa(Layout layout = Layout::AllPasses) : _layout(layout) {}
  X4ProTextAa(const X4ProTextAa &) = delete;
  X4ProTextAa &operator=(const X4ProTextAa &) = delete;

  void allocate(bool enabled, uint16_t widthBytes, uint16_t height) {
    const uint32_t size = static_cast<uint32_t>(widthBytes) * height;
    if (size != _size) {
      free(_storage);
      _storage = nullptr;
    }
    _wb = widthBytes;
    _h = height;
    _size = size;
    _enabled = enabled && size != 0;
#if defined(BOARD_HAS_PSRAM)
    if (_enabled && !_storage)
      _storage = static_cast<uint8_t *>(
          heap_caps_malloc(size * (_layout == Layout::AllPasses ? 15u : 13u), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
    _shownBase = _storage;
    invalidate();
  }

  // After allocate(), a driver can lend its own full-size B/W history plane
  // until the next allocate(). Staging a page then leaves that history intact.
  void setShownBase(uint8_t* plane) { _shownBase = plane ? plane : _storage; }

  bool ready() const { return _enabled && _storage != nullptr; }
  // EEGO-style page turns: a pixel that stays gray holds like one that stays
  // white, and no charge history is kept (every unchanged white and gray pixel
  // holds). The previous page's gray mask then lives in the charge planes.
  void setHoldGray(bool on) {
    _holdGray = on;
    invalidate();
  }
  bool holdsGray() const { return _holdGray; }
  // HoldBlack passes also hold a pixel that stays gray.
  void setPassHoldsGray(bool on) { _passHoldsGray = on; }
  bool active() const { return _active; }
  bool onPanel() const { return _onPanel; }
  bool windowActive() const { return _active && _window.endRow != 0; }
  const uint8_t *base() const { return _storage; }
  const uint8_t *low() const { return _storage + _size; }
  const uint8_t *high() const { return _storage + _size * 2; }
  // Ink is the complement of the shown B/W page while onPanel() && !active().
  // begin() and stage() keep it; beginWindow() changes it before its upload.
  const uint8_t *ink() const { return _storage + _size * 3; }
  // With no text history, this plane can hold other display data. Staging
  // and composing a new page preserve it until finish() records the new ink.
  // allocate() also ends the loan.
  uint8_t* borrowIdleInk() {
    return ready() && !_active && !_onPanel ? _storage + _size * 3 : nullptr;
  }
  void invalidate() {
    _active = _onPanel = _chargeValid = _paged = _pageValid = false;
    _window = {};
    _median = 0;
    _rows[0] = _rows[1] = 0;
    _failed = false;
  }
  void begin(const uint8_t *bw) {
    _window = {};
    _active = ready() && bw;
    _rows[0] = _rows[1] = 0;
    _failed = false;
    if (_active)
      memcpy(_storage, bw, _size);
  }
  void stage(unsigned plane, const uint8_t *data, uint16_t y, uint16_t rows) {
    if (!ready() || plane > 1)
      return;
    if (!_active && plane == 0 && y == 0) {
      _rows[0] = _rows[1] = 0;
      _failed = false;
    }
    if (!data || !rows || y != _rows[plane] || y >= _h || rows > _h - y) {
      _failed = true;
      return;
    }
    memcpy(_storage + _size * (plane + 1) + static_cast<uint32_t>(y) * _wb, data,
           static_cast<uint32_t>(rows) * _wb);
    _rows[plane] += rows;
  }
  bool planeComplete(unsigned plane) const {
    return !_failed && _rows[plane] == _h;
  }
  bool canUpdateWindow() const { return _onPanel && !_active; }

  bool beginWindow(const uint8_t* bw, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    if (!canUpdateWindow() || !bw) return false;
    const uint16_t lastPixel = x + w - 1;
    _window = {y,
               static_cast<uint16_t>(y + h),
               static_cast<uint16_t>(x / 8),
               static_cast<uint16_t>(lastPixel / 8),
               static_cast<uint8_t>(0xff >> (x % 8)),
               static_cast<uint8_t>(0xff << (7 - lastPixel % 8))};
    _active = true;
    auto* lo = _storage + _size;
    auto* hi = _storage + _size * 2;
    auto* ink = _storage + _size * 3;
    // High/low = 10 holds pixels that are outside the window or already match.
    memset(lo, 0, _size);
    memset(hi, 0xff, _size);
    forEachWindowByte([&](uint32_t i, uint8_t mask) {
      const uint8_t white = bw[i] & mask;
      const uint8_t toBlack = mask & ~white & _shownBase[i];
      lo[i] = white & ink[i];
      hi[i] = ~toBlack;
      _shownBase[i] = (_shownBase[i] & ~mask) | white;
      ink[i] = (ink[i] & ~mask) | (~white & mask);
      if (_holdGray) _storage[_size * 4 + i] &= static_cast<uint8_t>(~mask);  // a window is B/W only
    });
    return true;
  }

  void writeGrayMask(uint8_t* output) const {
    if (_window.endRow != 0) {
      // A window contains only B/W; the previous gray mask elsewhere stays valid.
      forEachWindowByte([&](uint32_t i, uint8_t mask) { output[i] &= ~mask; });
      return;
    }
    const auto* lo = low();
    const auto* hi = high();
    uint32_t i = 0;
    for (; i + 4 <= _size; i += 4) storeWord(output + i, loadWord(lo + i) & ~loadWord(hi + i));
    for (; i < _size; ++i) output[i] = static_cast<uint8_t>(lo[i] & ~hi[i]);
  }

  bool compose(TextPass pass = TextPass::Normal) {
    if (_window.endRow != 0) return _active;
    if (!_active || _failed || _rows[0] != _h || _rows[1] != _h)
      return false;
    _paged = false;
    if (pass != TextPass::Normal && !_holdGray)
      return _layout == Layout::AllPasses && composePass(pass);
    auto *lo = _storage + _size;
    auto *hi = _storage + _size * 2;
    const auto *ink = _storage + _size * 3;
    const auto *hot = _storage + _size * 12;
    const auto *wasGray = _storage + _size * 4;
    auto *nowGray = _storage + _size * 5;
    const bool onPanel = _onPanel;
    const bool holdGray = _holdGray;
    const bool useHot = !holdGray && _chargeValid;
    uint32_t i = 0;
    for (; i + 4 <= _size; i += 4) {
      const uint32_t gray = loadWord(lo + i) | loadWord(hi + i);
      const uint32_t white = loadWord(_storage + i) & ~gray;
      uint32_t hold = onPanel ? (white & ~loadWord(ink + i)) : 0u;
      uint32_t grayHold = 0u;
      if (holdGray) {
        if (onPanel) grayHold = gray & loadWord(wasGray + i);
        storeWord(nowGray + i, gray);
      } else if (useHot) {
        hold &= ~loadWord(hot + i);
      }
      // Codes (high, low): 00 black, 01 gray, 10 hold, 11 white.
      storeWord(lo + i, (gray & ~grayHold) | (white & ~hold));
      storeWord(hi + i, white | grayHold);
    }
    for (; i < _size; ++i) {
      const uint8_t gray = lo[i] | hi[i];
      const uint8_t white = _storage[i] & ~gray;
      uint8_t hold = onPanel ? static_cast<uint8_t>(white & ~ink[i]) : 0;
      uint8_t grayHold = 0;
      if (holdGray) {
        if (onPanel) grayHold = static_cast<uint8_t>(gray & wasGray[i]);
        nowGray[i] = gray;
      } else if (useHot) {
        hold &= static_cast<uint8_t>(~hot[i]);
      }
      // Codes (high, low): 00 black, 01 gray, 10 hold, 11 white.
      lo[i] = static_cast<uint8_t>((gray & ~grayHold) | (white & ~hold));
      hi[i] = static_cast<uint8_t>(white | grayHold);
    }
    return true;
  }

  void finish(int blackDose, int grayDose, int holdDose, int whiteDose) {
    auto* ink = _storage + _size * 3;
    auto* whitePlane = _storage + _size * 2;
    if (_holdGray) {
      finishHoldGray(ink, whitePlane);
      return;
    }
    auto* charge = reinterpret_cast<int8_t*>(_storage + _size * 4);
    const int doses[4] = {blackDose, grayDose, holdDose, whiteDose};
    uint32_t histogram[256] = {};
    // -Os otherwise outlines this lambda on Xtensa, adding a call per pixel.
    const auto nextCharge = [&](int previous, unsigned code) __attribute__((always_inline)) {
      int v = 0;
      if (_chargeValid) {
        // Rounds to nearest, as firmware 26110201 does (0x421877f6: +512, >>10).
        v = ((previous - _median) * 998 + 512) >> 10;
      }
      v += doses[code];
      return v < -127 ? -127 : v > 127 ? 127 : v;
    };
    for (uint32_t i = 0; i < _size; ++i) {
      const auto lo = low()[i], hi = high()[i];
      if (_window.endRow == 0) {
        if (_paged) {
          // Held black is coded like held white: take the page from compose().
          ink[i] = static_cast<uint8_t>(~_storage[_size * 13 + i]);
          _shownBase[i] = static_cast<uint8_t>(~_storage[_size * 14 + i]);
        } else {
          ink[i] = ~hi;
          // The B/W baseline treats gray as white, while ink includes gray.
          // Together they distinguish gray from both solid colors in later windows.
          _shownBase[i] = hi | lo;
        }
      } else {
        whitePlane[i] = ~ink[i];  // B/W cleanup needs the whole shown baseline.
      }
      // Blank paper and solid strokes commonly have eight equal transitions
      // and charges. Update those pixels together, including their histogram
      // weight. memcpy keeps this safe on unaligned PSRAM addresses.
      if ((lo == 0 || lo == 0xff) && (hi == 0 || hi == 0xff)) {
        constexpr uint64_t repeatByte = UINT64_C(0x0101010101010101);
        uint64_t previous = 0;
        if (_chargeValid) memcpy(&previous, charge + i * 8, sizeof(previous));
        const uint8_t first = static_cast<uint8_t>(previous);
        if (!_chargeValid || previous == repeatByte * first) {
          const unsigned code = (hi & 2) | (lo & 1);
          const int v = nextCharge(static_cast<int8_t>(first), code);
          const uint64_t repeated = repeatByte * static_cast<uint8_t>(v);
          memcpy(charge + i * 8, &repeated, sizeof(repeated));
          histogram[v + 128] += 8;
          continue;
        }
      }
      for (unsigned bit = 0; bit < 8; ++bit) {
        const unsigned shift = 7 - bit;
        const unsigned code = ((hi >> shift) & 1) * 2 + ((lo >> shift) & 1);
        const int v = nextCharge(_chargeValid ? charge[i * 8 + bit] : 0, code);
        charge[i * 8 + bit] = static_cast<int8_t>(v);
        ++histogram[v + 128];
      }
    }
    uint32_t count = 0;
    for (int i = 0; i < 256; ++i) {
      count += histogram[i];
      if (count > _size * 4 - 1) {
        _median = i - 128;
        break;
      }
    }
    // Precompute which pixels are too charged to hold, as stock does after its
    // charge update, so the next compose() reads one bit per pixel.
    auto* hot = _storage + _size * 12;
    const int threshold = _median + 11;  // ceil(10 * 1024 / 998), stock threshold mask.
    for (uint32_t i = 0; i < _size; ++i) {
      constexpr uint64_t repeatByte = UINT64_C(0x0101010101010101);
      uint64_t eight = 0;
      memcpy(&eight, charge + i * 8, sizeof(eight));
      const int8_t first = static_cast<int8_t>(charge[i * 8]);
      if (eight == repeatByte * static_cast<uint8_t>(first)) {
        hot[i] = first > threshold ? 0xff : 0;
        continue;
      }
      uint8_t mask = 0;
      for (unsigned bit = 0; bit < 8; ++bit)
        if (charge[i * 8 + bit] > threshold) mask |= static_cast<uint8_t>(0x80 >> bit);
      hot[i] = mask;
    }
    _active = false;
    _chargeValid = _onPanel = true;
    // A window changes the page without updating the pass planes.
    _pageValid = _paged && _window.endRow == 0;
  }

private:
  // Strict-aliasing-safe 32-bit helpers for word-wide plane operations over PSRAM.
  static uint32_t loadWord(const uint8_t* p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
  }
  static void storeWord(uint8_t* p, uint32_t v) { memcpy(p, &v, sizeof(v)); }

  // compose() for the non-Normal passes. Codes (high, low): 00 black,
  // 01 gray, 10 hold, 11 white.
  bool composePass(TextPass pass) {
    auto* lo = _storage + _size;
    auto* hi = _storage + _size * 2;
    const auto* ink = _storage + _size * 3;
    const auto* hot = _storage + _size * 12;
    auto* pageWhite = _storage + _size * 13;
    auto* pageBlack = _storage + _size * 14;
    const bool holdWhite = _onPanel && pass != TextPass::Clean;
    const bool holdBlack = _onPanel && _pageValid && pass == TextPass::HoldBlack;
    const bool useHot = _chargeValid && pass == TextPass::HoldBlack;
    const bool holdGray = holdBlack && _passHoldsGray;
    uint32_t i = 0;
    for (; i + 4 <= _size; i += 4) {
      const uint32_t baseW = loadWord(_storage + i);
      const uint32_t gray = loadWord(lo + i) | loadWord(hi + i);
      const uint32_t white = baseW & ~gray;
      const uint32_t black = ~(baseW | gray);
      uint32_t hold = holdWhite ? (white & ~loadWord(ink + i)) : 0u;
      if (useHot) hold &= ~loadWord(hot + i);
      const uint32_t blackHold = holdBlack ? (black & loadWord(pageBlack + i)) : 0u;
      // The shown page's gray is what was neither white nor black.
      const uint32_t grayHold = holdGray ? (gray & ~(loadWord(pageWhite + i) | loadWord(pageBlack + i))) : 0u;
      storeWord(lo + i, (gray & ~grayHold) | (white & ~hold));
      storeWord(hi + i, white | blackHold | grayHold);
      storeWord(pageWhite + i, white);
      storeWord(pageBlack + i, black);
    }
    for (; i < _size; ++i) {
      const uint8_t gray = lo[i] | hi[i];
      const uint8_t white = static_cast<uint8_t>(_storage[i] & ~gray);
      const uint8_t black = static_cast<uint8_t>(~(_storage[i] | gray));
      uint8_t hold = holdWhite ? static_cast<uint8_t>(white & ~ink[i]) : 0;
      if (useHot) hold &= static_cast<uint8_t>(~hot[i]);
      const uint8_t blackHold = holdBlack ? static_cast<uint8_t>(black & pageBlack[i]) : 0;
      // The shown page's gray is what was neither white nor black.
      const uint8_t grayHold = holdGray ? static_cast<uint8_t>(gray & ~(pageWhite[i] | pageBlack[i])) : 0;
      lo[i] = static_cast<uint8_t>((gray & ~grayHold) | (white & ~hold));
      hi[i] = static_cast<uint8_t>(white | blackHold | grayHold);
      pageWhite[i] = white;
      pageBlack[i] = black;
    }
    _paged = true;
    return true;
  }

  // finish() for setHoldGray(true): record the page now on the panel; no charge.
  void finishHoldGray(uint8_t* ink, uint8_t* whitePlane) {
    if (_window.endRow != 0) {
      uint32_t i = 0;
      for (; i + 4 <= _size; i += 4) storeWord(whitePlane + i, ~loadWord(ink + i));
      for (; i < _size; ++i) whitePlane[i] = static_cast<uint8_t>(~ink[i]);
    } else {
      auto* wasGray = _storage + _size * 4;
      const auto* nowGray = _storage + _size * 5;
      uint32_t i = 0;
      for (; i + 4 <= _size; i += 4) {
        const uint32_t gray = loadWord(nowGray + i);
        const uint32_t white = loadWord(whitePlane + i) & ~gray;
        storeWord(ink + i, ~white);
        storeWord(_shownBase + i, white | gray);  // the B/W baseline treats gray as white
        storeWord(wasGray + i, gray);
        // The planes are already sent: high() goes back to the shown page's white
        // mask, which a later B/W refresh restores as its old plane.
        storeWord(whitePlane + i, white);
      }
      for (; i < _size; ++i) {
        const uint8_t gray = nowGray[i];
        const uint8_t white = static_cast<uint8_t>(whitePlane[i] & ~gray);
        ink[i] = static_cast<uint8_t>(~white);
        _shownBase[i] = static_cast<uint8_t>(white | gray);  // the B/W baseline treats gray as white
        wasGray[i] = gray;
        whitePlane[i] = white;
      }
    }
    _active = false;
    _onPanel = true;
  }

 struct Window {
   uint16_t firstRow = 0, endRow = 0;
   uint16_t firstByte = 0, lastByte = 0;
   uint8_t headMask = 0, tailMask = 0;
 } _window;

 template <typename Visit>
 void forEachWindowByte(Visit visit) const {
   for (uint16_t row = _window.firstRow; row < _window.endRow; ++row) {
     for (uint16_t byte = _window.firstByte; byte <= _window.lastByte; ++byte) {
       uint8_t mask = 0xff;
       if (byte == _window.firstByte) mask &= _window.headMask;
       if (byte == _window.lastByte) mask &= _window.tailMask;
       visit(static_cast<uint32_t>(row) * _wb + byte, mask);
     }
   }
 }

  const Layout _layout;
  bool _enabled = false;
  uint8_t *_storage = nullptr;
  uint8_t* _shownBase = nullptr;
  uint32_t _size = 0;
  uint16_t _wb = 0, _h = 0;
  uint16_t _rows[2] = {};
  int _median = 0;
  bool _active = false, _onPanel = false,
       _chargeValid = false, _failed = false, _holdGray = false,
       _paged = false, _pageValid = false, _passHoldsGray = false;
};
} // namespace freeink
