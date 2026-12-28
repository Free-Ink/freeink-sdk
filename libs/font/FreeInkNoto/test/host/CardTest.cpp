// A generated card bank must produce exactly the built-in regional masks.
#undef NDEBUG
#include <noto/Han.h>
#include <noto/HanCard.h>

// Arduino can define word() between the base and companion headers.
#define word(...) makeWord(__VA_ARGS__)
#include <noto/InkFamily.h>
#undef word

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace freeink;
namespace card = noto::card;
namespace han = noto::han;

static void references() {
  uint8_t record[] = {'R', 'E', 'F', '1', 2, 3, 0, 0};
  uint32_t pos = card::headerBytes + 24;
  unsigned length = 8;
  assert(card::resolveReference(record, pos, length) && pos == card::headerBytes && length == 16);
  for (unsigned i : {0,1,2,3,4}) {
    const uint8_t old = record[i];
    record[i] = 0;
    pos = card::headerBytes + 24;
    length = 8;
    assert(!card::resolveReference(record, pos, length));
    record[i] = old;
  }
  pos = card::headerBytes + 16;
  assert(!card::resolveReference(record, pos, length));
  pos += 8;
  record[4] = 1;
  assert(!card::resolveReference(record, pos, length));  // Cannot reference another link.
  record[4] = 4;
  assert(!card::resolveReference(record, pos, length));  // Would overlap the link.
}

int main(int argc, char** argv) {
  references();
  assert(argc == 2);
  std::ifstream input(argv[1], std::ios::binary);
  assert(input);
  std::vector<uint8_t> file{std::istreambuf_iterator<char>(input), {}};
  auto* p = file.data();
  const unsigned n = file.size();
  card::Header h;
  assert(h.open(p, card::headerBytes, n) && h.region == 2 && !h.companions);
  card::Family mapped;
  assert(mapped.open(p, n));
  card::Index index;
  assert(index.open(p + h.index.offset, h.index.size, h));
  unsigned checked = 0;
  static inktype::Workspace work;
  static card::Outline out;
  uint8_t a[han::maxBytes], b[han::maxBytes];
  for (unsigned key = 0; key < card::keyCount; ++key) {
    uint32_t at;
    unsigned length;
    bool present = index.place(key, at, length);
    for (unsigned form = 0; form < 3; ++form) {
      auto* expected = han::find(han::first + key, noto::HanRegion(form));
      assert(present == (expected != nullptr));
      if (!present) continue;
      assert(length <= card::maxBlock && at + length <= h.payload.size);
      const int px = 17 + key % 31;
      auto m = card::metrics(key, px);
      int bytes = han::draw(expected, px, m.top, m.width, m.height, work, a, sizeof a);
      assert(bytes > 0 && card::draw(index, key, form, p + h.payload.offset + at, length, px, out, work, b, sizeof b) == bytes);
      assert(!memcmp(a, b, bytes));
      ++checked;
    }
  }
  assert(checked == 10847 * 3);
  assert(mapped.lookup(0, 'A') < 0 && mapped.lookup(0, U'骨') == int(card::Family::regional + card::keyFor(U'骨')));
  assert(card::collectionMetrics(card::keyCount, 29).width == 28);
  assert(card::collectionMetrics(card::keyCount + 11172, 29).width == 0);
  for (unsigned cp : {0x3000u, 0x3164u}) {
    const auto key = card::keyFor(cp);
    assert(card::blank(key) && mapped.lookup(0, cp) == int(card::Family::regional + key));
    assert(!mapped.hasRegions(mapped.lookup(0, cp)) && !index.has(key));
    const auto space = card::collectionMetrics(key, 29);
    assert(!space.width && !space.height && space.advance16 == (cp == 0x3000 ? 464 : 427));
  }
  uint32_t at;
  unsigned length;
  const auto key = card::keyFor(U'骨');
  assert(!index.place(card::keyCount, at, length) && index.place(key, at, length));
  auto* block = p + h.payload.offset + at;
  for (unsigned bad : {length - 1, length + 1}) {
    assert(card::draw(index, key, 0, block, bad, 29, out, work, b, sizeof b) < 0);
  }
  assert(card::draw(index, key, 3, block, length, 29, out, work, b, sizeof b) < 0);
  assert(card::draw(index, key, 1, block, length, 29, out, work, b, 1) < 0);
  block[0] ^= 1;
  assert(card::draw(index, key, 0, block, length, 29, out, work, b, sizeof b) < 0);
  assert(!mapped.open(p, n) && mapped.lookup(0, U'骨') < 0);
  block[0] ^= 1;
  assert(!mapped.open(p, n - 1));
  for (unsigned offset : {0u, 7u, 8u, 100u, 116u, 120u, 124u, 128u, 132u, 136u, 140u, h.index.offset}) {
    p[offset] ^= 128;
    assert(!mapped.open(p, n) && mapped.lookup(0, U'骨') < 0);
    p[offset] ^= 128;
  }
  assert(mapped.open(p, n));
  printf("%u regional card masks match the built-in font\n", checked);
}
