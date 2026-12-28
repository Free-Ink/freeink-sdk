// The menu fitter measures the same hinted outlines as the reader, one row at a time.
#include <FreeInkNoto.h>
#include <noto/Text.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace noto = freeink::noto;

int main(int argc, char** argv) {
  freeink::inktype::BandWorkspace<12> work;
  uint8_t pixels[512];
  for (bool serif : {false, true}) {
    for (unsigned size : {17, 21, 25}) {
      for (bool bold : {false, true}) {
        if (size == 17 && bold) continue;
        const auto font = noto::menu::font(serif, bold ? noto::Style::Bold : noto::Style::Regular, size);
        for (int i = 1; i < argc; ++i) {
          const int glyph = noto::glyphFor(std::atoi(argv[i]));
          if (glyph < 0) return 1;
          noto::Glyph box{};
          noto::metrics(font, glyph, box);
          if (!box.bytes || noto::draw(font, glyph, box, noto::HanRegion::Simplified, work, pixels, sizeof(pixels)) != box.bytes)
            return 2;
          std::printf("%d %u %d %u %d", serif, size, bold, box.advance, box.top);
          for (int y = 0; y < box.height; ++y) {
            int left = 100, right = -100;
            for (int x = 0; x < box.width; ++x) {
              const int at = y * box.width + x;
              if ((pixels[at / 4] >> (6 - 2 * (at % 4))) & 3) {
                left = std::min(left, box.left + x);
                right = std::max(right, box.left + x + 1);
              }
            }
            std::printf(" %d %d", left, right);
          }
          std::puts("");
        }
      }
    }
  }
}
