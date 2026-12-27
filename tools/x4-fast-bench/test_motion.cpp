#include "src/motion.h"
#include <cassert>
using namespace motion;
int main() {
  Track track;
  Ink ink;
  for (int seq = 0; seq < 4096; ++seq) {
    int cur = 0, extra = 0;
    ink = {};
    for (int j = 0; j < 12; ++j) {
      bool black = seq & (1 << j);
      uint8_t dark, light;
      ink.step(0, black ? 0xfe : 0xff, dark, light);
      assert(dark == (black && cur < 4));
      assert(light == (!black && (cur || extra)));
      if (black) {
        extra = 0;
        if (cur < 4) ++cur;
      } else {
        if (cur >= 2) extra = 2;
        if (cur) --cur;
        else if (extra) --extra;
      }
    }
  }
  uint8_t page[motion::size], next[motion::size];
  for (char c : query)
    if (c)
      assert(keyIndex(c) >= 0);
  for (uint32_t seed : {0u, 115u, 1536u, 0xffffffffu}) {
    render(page, 0, seed);
    ink.init(page);
    assert(!track.plan(ink, page));
    for (int n = 1; n <= steps; ++n) {
      render(next, n, seed);
      uint8_t incremental[motion::size];
      memcpy(incremental, page, sizeof(page));
      render(incremental, n, seed, true);
      assert(!memcmp(incremental, next, sizeof(page)));
      assert(track.plan(ink, next));
      assert(track.left >= 0 && track.right < 800 && track.top >= 0 &&
             track.bottom < rows);
      int i = 0;
      for (int y = track.top; y <= track.bottom; ++y) {
        for (int x = track.left / 8; x <= track.right / 8; ++x, ++i) {
          auto &b = page[(rows - 1 - y) * stride + x];
          assert(!(track.dark[i] & ~b) && !(track.light[i] & b));
          b ^= track.dark[i] | track.light[i];
        }
      }
      assert(i == track.bytes && !memcmp(page, next, sizeof(page)));
      for (int j = 0; j < 5; ++j) assert(track.plan(ink, next));
      assert(!track.plan(ink, next));
    }
  }
}
