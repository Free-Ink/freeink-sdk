#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>

#if defined(BOARD_HAS_PSRAM)
#include <esp_heap_caps.h>
#endif

namespace freeink {

class RestTextAa {
 public:
  ~RestTextAa() { free(_storage); }
  RestTextAa() = default;
  RestTextAa(const RestTextAa&) = delete;
  RestTextAa& operator=(const RestTextAa&) = delete;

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
      _storage = static_cast<uint8_t*>(heap_caps_malloc(size * PLANES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
    if (_storage) {
      _pageGray = plane(3);
      _glassBw = plane(4);
      _glassGray = plane(5);
    } else {
      _pageGray = _glassBw = _glassGray = nullptr;
    }
    invalidate();
  }

  bool ready() const { return _enabled && _storage != nullptr; }
  bool holdsGray() const { return false; }  // gray is always driven; see compose()
  bool active() const { return _active; }
  bool onPanel() const { return _onPanel; }
  const uint8_t* base() const { return _storage; }
  const uint8_t* low() const { return plane(1); }
  const uint8_t* high() const { return plane(2); }

  void invalidate() {
    _active = _onPanel = _history = false;
    _rows[0] = _rows[1] = 0;
    _failed = false;
  }

  void begin(const uint8_t* bw) {
    _active = ready() && bw;
    _rows[0] = _rows[1] = 0;
    _failed = false;
    if (_active) memcpy(_storage, bw, _size);
  }

  void glassIs(const uint8_t* bw) {
    if (!ready() || !bw) return;
    memcpy(_glassBw, bw, _size);
    memset(_glassGray, 0, _size);
    _history = true;
  }

  void stage(unsigned plane_, const uint8_t* data, uint16_t y, uint16_t rows) {
    if (!ready() || plane_ > 1) return;
    if (!_active && plane_ == 0 && y == 0) {
      _rows[0] = _rows[1] = 0;
      _failed = false;
    }
    if (!data || !rows || y != _rows[plane_] || y >= _h || rows > _h - y) {
      _failed = true;
      return;
    }
    memcpy(plane(1 + plane_) + static_cast<uint32_t>(y) * _wb, data, static_cast<uint32_t>(rows) * _wb);
    _rows[plane_] += rows;
  }

  bool planeComplete(unsigned plane_) const { return !_failed && _rows[plane_] == _h; }

  // Codes (high, low): 00 black, 01 gray, 10 hold white, 11 to white.
  // Only white that was already white holds. The hold row gives it one white
  // frame per page: with no drive at all, held white drifts to a mottled gray
  // on some X4 panels while neighbours are driven. Because that frame would
  // fade a held black or gray pixel a little on every page, black and gray are
  // always driven; both rows land at their level from any start.
  bool compose() {
    if (!_active || _failed || _rows[0] != _h || _rows[1] != _h) return false;
    uint8_t* lo = plane(1);
    uint8_t* hi = plane(2);
    for (uint32_t i = 0; i < _size; ++i) {
      const uint8_t gray = lo[i] | hi[i];
      const uint8_t white = _storage[i] & ~gray;
      const uint8_t hold = _history ? static_cast<uint8_t>(white & _glassBw[i] & ~_glassGray[i]) : 0;
      _pageGray[i] = gray;
      lo[i] = gray | (white & ~hold);
      hi[i] = white;
    }
    return true;
  }

  void finish(int, int, int, int) {
    uint8_t* hi = plane(2);
    for (uint32_t i = 0; i < _size; ++i) hi[i] = _storage[i] & ~_pageGray[i];
    memcpy(_glassBw, _storage, _size);
    std::swap(_glassGray, _pageGray);
    _active = false;
    _history = _onPanel = true;
  }

 private:
  static constexpr uint32_t PLANES = 6;
  uint8_t* plane(unsigned n) const { return _storage + _size * n; }

  uint8_t* _storage = nullptr;
  uint8_t* _pageGray = nullptr;
  uint8_t* _glassBw = nullptr;
  uint8_t* _glassGray = nullptr;
  uint32_t _size = 0;
  uint16_t _wb = 0, _h = 0;
  uint16_t _rows[2] = {};
  bool _enabled = false;
  bool _active = false, _onPanel = false, _history = false, _failed = false;
};

}  // namespace freeink
