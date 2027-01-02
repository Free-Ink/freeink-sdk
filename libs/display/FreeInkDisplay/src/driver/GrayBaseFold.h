#pragma once

#include <cstddef>
#include <cstdint>

namespace freeink {

// The UltraChip X4 drivers' gray overlay: the host's two masks folded into the one copy a driver keeps of the B/W page
// under them (bit 1 = white), to give stock's absolute planes:
//   plane0 = base | lsb, plane1 = plane0 ^ msb: black (0,0), dark (1,0), light (0,1), white (1,1).
// The masks mark dark in both and light in the MSB alone.
//
// The page comes back out of the planes as plane0 & plane1 only where every gray lies on a black pixel of it, as the
// edges of anti-aliased text do. A dithered picture has grays on white dots too. Those come out black, and the next
// differential refresh then puts no ink on them: unfold() says so, and the page has to come from the host
// (cleanupGrayscaleBuffers()).
class GrayBaseFold {
 public:
  // base becomes plane0.
  void fold(uint8_t* base, const uint8_t* lsb, size_t n) {
    _darkOnBlack = 0;
    for (size_t i = 0; i < n; i++) {
      _darkOnBlack += static_cast<uint8_t>(lsb[i] & ~base[i]);
      base[i] = static_cast<uint8_t>(base[i] | lsb[i]);
    }
  }

  // plane0 becomes the page again. False where a gray lay on white, and what is left there is not the page.
  bool unfold(uint8_t* plane0, const uint8_t* msb, size_t n) const {
    // plane0 & msb is dark on black plus every gray on white. The first is a subset of it in each byte, so the two
    // sums are equal only where there is no gray on white.
    uint32_t grayInPlane0 = 0;
    for (size_t i = 0; i < n; i++) {
      grayInPlane0 += static_cast<uint8_t>(plane0[i] & msb[i]);
      plane0[i] = static_cast<uint8_t>(plane0[i] & ~msb[i]);
    }
    return grayInPlane0 == _darkOnBlack;
  }

 private:
  uint32_t _darkOnBlack = 0;  // the sum of the bytes of lsb & ~base: at most 255 a byte, 48,000 bytes a plane
};

}  // namespace freeink
