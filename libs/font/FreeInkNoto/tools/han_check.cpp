// han.py runs this on new Han data. It decodes every drawing and compares it with the expected points, then
// draws it at 17 to 47 pixels with han::draw and as a plain outline, which must agree.
// EXPECTED ends with the source routes in glyph and region order.
#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "noto/Han.h"

using namespace freeink;
using namespace freeink::noto;

using Bytes = std::vector<uint8_t>;

static void put(Bytes& out, unsigned value) {
  for (; value >= 128; value /= 128) out.push_back(value % 128 + 128);
  out.push_back(value);
}
static unsigned fold(int v) { return v < 0 ? -2 * v - 1 : 2 * v; }

template <class T>
static T read(FILE* f) {
  T value;
  assert(fread(&value, sizeof value, 1, f) == 1);
  return value;
}

int main(int argc, char** argv) {
  assert(argc == 2);
  FILE* f = fopen(argv[1], "rb");
  assert(f);
  static inktype::BandWorkspace<12> work;
  static han::Outline outline;
  unsigned maxEdges = 0;
  unsigned bitmaps = 0, failed = 0, different = 0;
  const auto total = read<uint32_t>(f);
  for (unsigned g = 0; g < total; ++g) {
    const auto* drawing = han::payload + read<uint32_t>(f);
    const unsigned strokes = read<uint8_t>(f);
    unsigned hint;
    assert(han::decode(drawing, outline, hint) && outline.strokes == strokes);

    // The same drawing in the plain outline format
    Bytes refs, data;
    unsigned point = 0;
    for (unsigned i = 0; i < strokes; ++i) {
      const auto kind = read<uint8_t>(f);  // 0 bar, 1 gap, else points + 1
      assert(kind == outline.kind[i]);
      std::vector<int> x, y, on;
      for (unsigned j = 0; j < (kind < 2 ? 2u : kind - 1u); ++j, ++point) {
        x.push_back(read<int16_t>(f));
        y.push_back(read<int16_t>(f));
        on.push_back(read<uint8_t>(f));
        assert(outline.x[point] == x[j] * 2 + on[j] && outline.y[point] == y[j]);
      }
      if (kind < 2) {
        const int l = x[0], r = x[1], b = y[0], t = y[1];
        assert(l < r && b < t);
        x = kind ? std::vector<int>{l, l, r, r} : std::vector<int>{l, r, r, l};
        y = kind ? std::vector<int>{t, b, b, t} : std::vector<int>{t, t, b, b};
        on = {1, 1, 1, 1};
      }
      const uint64_t ref = (x[0] + 2048) | (y[0] + 2048) << 12 | uint64_t(data.size()) << 24;
      for (int k = 0; k < 5; ++k) refs.push_back(ref >> (8 * k));
      put(data, x.size() * 2);
      for (size_t j = 1; j < x.size(); ++j) {
        put(data, fold(x[j] - x[j - 1]) * 2 + on[j]);
        put(data, fold(y[j] - y[j - 1]));
      }
    }

    unsigned busiest = 0;
    for (int px = 17; px <= 47; ++px) {
      const int width = px + 2, top = (940 * px + 999) / 1000, height = top + (px + 3) / 4,
                bytes = (width * height + 3) / 4;
      uint8_t plain[900], drawn[900];
      const int a = inktype::render<12>(&work, refs.data(), strokes, data.data(), data.size(), 2000, 2 * px, 0, top,
                                        width, height, plain, sizeof plain);
      const int b = han::draw(drawing, px, top, width, height, work, drawn, sizeof drawn);
      ++bitmaps;
      if (a != bytes || b != bytes) {
        if (!failed++) printf("drawing %u at %d px fails: %d %d\n", g, px, a, b);
      } else {
        different += memcmp(plain, drawn, bytes) != 0;
      }

      // Count the edges in every row, with room for any number of them.
      static inktype::BandWorkspace<1> line;
      static uint16_t hits[64 * 4 * 255];
      static uint8_t count[4 * 255];
      memset(count, 0, sizeof count);
      inktype::ScanRaster<false, false> scan{hits,
                                             count,
                                             line.ink,
                                             height,
                                             int((int64_t(px) * inktype::UNIT * 65536 + 500) / 1000),
                                             width,
                                             height,
                                             0,
                                             {0, top * inktype::UNIT},
                                             false,
                                             64,
                                             false,
                                             false};
      for (unsigned i = 0; i < strokes; ++i) {
        const uint8_t* r = refs.data() + 5 * i;
        assert(scan.contour(inktype::Cursor{data.data() + r[3] + 256 * r[4], data.data() + data.size(), false, false},
                            r[0] + 256 * (r[1] & 15) - 2048, (r[1] >> 4) + 16 * r[2] - 2048));
      }
      busiest = std::max<unsigned>(busiest, *std::max_element(count, count + 4 * height));
    }
    maxEdges = std::max(maxEdges, busiest);
  }
  for (unsigned key = 0; key < han::count; ++key) {
    for (auto region : {HanRegion::Simplified, HanRegion::Traditional, HanRegion::Japanese}) {
      const auto address = read<uint32_t>(f);
      assert(address == UINT32_MAX || address < sizeof(han::payload));
      const auto* expected = address == UINT32_MAX ? nullptr : han::payload + address;
      if (han::find(han::first + key, region) != expected) {
        fprintf(stderr, "Incorrect Han lookup for glyph %u, region %u\n", han::first + key, unsigned(region));
        return 1;
      }
    }
  }
  assert(fgetc(f) == EOF);
  fclose(f);
  printf("%u drawings, %u bitmaps: %u fail, %u differ from the plain outline. Busiest row: %u edges\n", total, bitmaps,
         failed, different, maxEdges);
  return failed != 0 || different != 0;
}
