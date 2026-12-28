// Check the packed menu tables against actual ink after pixel snapping.
#include <FreeInkNoto.h>
#include <noto/Menu.h>
#include <noto/Text.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace n = freeink::noto;

struct Edge {
  int first = 100;
  int last = -100;
};

struct Letter {
  unsigned cp;
  int advance, top;
  std::vector<Edge> rows;
};

static Letter measure(const n::Font& font, unsigned cp) {
  static freeink::inktype::BandWorkspace<12> work;
  const int id = n::glyphFor(cp);
  assert(id >= 0);
  n::Glyph box{};
  n::metrics(font, id, box);
  std::vector<uint8_t> pixels(box.bytes);
  const auto bytes = n::draw(font, id, box, n::HanRegion::Simplified, work, pixels.data(), pixels.size());
  assert(bytes > 0 && bytes == box.bytes);
  Letter letter{cp, box.advance, box.top, std::vector<Edge>(box.height)};
  bool ink = false;
  for (int y = 0; y < box.height; ++y) {
    auto& row = letter.rows[y];
    for (int x = 0; x < box.width; ++x) {
      const int at = y * box.width + x;
      if ((pixels[at / 4] >> (6 - 2 * (at % 4))) & 3) {
        row.first = std::min(row.first, box.left + x);
        row.last = box.left + x;
        ink = true;
      }
    }
  }
  assert(ink);
  return letter;
}

static unsigned check(bool serif, bool bold, unsigned px) {
  const auto font = n::menu::font(serif, bold ? n::Style::Bold : n::Style::Regular, px);
  std::vector<Letter> letters;
  for (unsigned cp = 0; cp <= 0xFFFF; ++cp) {
    if (n::menu::slot(cp)) letters.push_back(measure(font, cp));
  }
  assert(letters.size() == 482);
  for (const auto& a : letters) {
    for (const auto& b : letters) {
      const auto kern = n::menu::kerning(serif, px, a.cp, b.cp);
      assert(kern);
      const int step = (a.advance + *kern + 8) >> 4;
      const int bottom = std::min(int(a.rows.size()) - a.top, int(b.rows.size()) - b.top);
      for (int y = -std::min(a.top, b.top); y < bottom; ++y) {
        if (step + b.rows[y + b.top].first <= a.rows[y + a.top].last + 1) {
          std::fprintf(stderr, "Touching U+%04X U+%04X at %u px serif=%d bold=%d\n", a.cp, b.cp, px, serif, bold);
          std::abort();
        }
      }
    }
  }
  return letters.size() * letters.size();
}

int main() {
  assert(!n::menu::kerning(false, 21, 'A', '('));
  assert(!n::menu::kerning(true, 38, 'A', 'V'));
  unsigned pairs = 0;
  for (bool serif : {false, true}) {
    for (unsigned px : {17, 21, 25}) {
      pairs += check(serif, false, px);
      if (px > 17) pairs += check(serif, true, px);
    }
  }
  std::printf("%u monochrome menu pairs passed\n", pairs);
}
