#pragma once
#include <FreeInkUIDisplayTarget.h>
#include <cstring>

namespace motion {
constexpr int stride = 100, rows = 480, size = stride * rows;
constexpr int scrolls = 10;
constexpr char query[] = "paperwhite";
constexpr int steps = scrolls + sizeof(query) - 1;
// Binary adaptation of the Core Devices keyboard profile. Four thermometer
// bits encode darkness. Extra clear bits survive until darkness reaches zero.
struct Ink {
  uint8_t level[4][size], extra[2][size];

  void init(const uint8_t *base) {
    for (auto &plane : level)
      for (int i = 0; i < size; ++i)
        plane[i] = ~base[i];
    memset(extra, 0, sizeof(extra));
  }

  void step(int i, uint8_t paper, uint8_t &dark, uint8_t &light) {
    const uint8_t a = level[0][i], b = level[1][i], c = level[2][i],
                  d = level[3][i];
    const uint8_t e = extra[0][i], f = extra[1][i];
    dark = ~paper & ~d;
    light = paper & (a | e);
    // A darker target immediately cancels queued whitening. A pixel that
    // reached level two or higher gets two extra white scans after zero.
    extra[0][i] = paper & (b | (a & e) | f);
    extra[1][i] = paper & (b | (a & f));
    level[0][i] = ~paper | b;
    level[1][i] = (a & ~paper) | (c & paper);
    level[2][i] = (b & ~paper) | (d & paper);
    level[3][i] = c & ~paper;
  }
};

struct Track {
  uint8_t dark[size], light[size];
  int left, right, top, bottom, bytes;

  bool plan(Ink &ink, const uint8_t *next) {
    int lo = stride, hi = -1;
    top = rows;
    for (int y = 0; y < rows; ++y) {
      for (int x = 0; x < stride; ++x) {
        const int i = (rows - 1 - y) * stride + x;
        const int j = y * stride + x;
        ink.step(i, next[i], dark[j], light[j]);
        if (!(dark[j] | light[j]))
          continue;
        if (x < lo)
          lo = x;
        if (x > hi)
          hi = x;
        if (y < top)
          top = y;
        bottom = y;
      }
    }
    if (hi < lo)
      return false;
    left = lo * 8;
    right = hi * 8 + 7;
    bytes = 0;
    for (int y = top; y <= bottom; ++y) {
      int len = hi - lo + 1;
      memmove(dark + bytes, dark + y * stride + lo, len);
      memmove(light + bytes, light + y * stride + lo, len);
      bytes += len;
    }
    return true;
  }
};

inline int keyIndex(char c) {
  using namespace freeink::ui;
  const auto &layout = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn);
  int index = 0;
  for (int r = 0; r < layout.rowCount; ++r) {
    const auto &row = layout.rows[r];
    for (int j = 0; j < row.count; ++j, ++index) {
      const auto *out = row.keys[j].output;
      if (out && out[0] == c && !out[1])
        return index;
    }
  }
  return -1;
}

inline void clearRegion(uint8_t *page, bool books, uint32_t seed) {
  const int y = 8 + seed % 116;
  int split = (y + 343) / 8;
  for (int i = 0; i < rows; ++i) {
    if (books)
      memset(page + i * stride, 255, split);
    else
      memset(page + i * stride + split, 255, stride - split);
  }
}

inline void render(uint8_t *page, int n, uint32_t seed,
                   bool incremental = false) {
  using namespace freeink::ui;
  if (!incremental)
    memset(page, 255, size);
  DisplayTarget target(page, 800, 480, stride);
  DeviceContext device{};
  device.width = 480;
  device.height = 800;
  InputSnapshot input{};
  InteractionBuffer<64> hits;
  Frame<64> frame(target, device, input, hits);
  const int16_t y = 8 + seed % 116;
  if (incremental)
    clearRegion(page, n <= scrolls, seed);
  if (!incremental || n <= scrolls) {
    static const char *titles[] = {"Pride and Prejudice",
                                   "Great Expectations",
                                   "The Time Machine",
                                   "Treasure Island",
                                   "Jane Eyre",
                                   "The Secret Garden",
                                   "Middlemarch",
                                   "Little Women",
                                   "The Odyssey",
                                   "Persuasion",
                                   "Dracula",
                                   "The Wind in the Willows",
                                   "Frankenstein",
                                   "Emma",
                                   "The Jungle Book",
                                   "The Moonstone",
                                   "North and South",
                                   "The Lost World"};
    static ListItem items[18];
    for (int i = 0; i < 18; ++i)
      items[i].label = titles[i];
    ListProps books;
    books.items = items;
    books.count = 18;
    books.rowHeight = 48;
    books.topIndex = n < scrolls ? n : scrolls;
    books.selectedIndex = books.topIndex + (seed >> 8) % 7;
    list(frame, {12, y, 456, 336}, books);
  }
  if (incremental && n <= scrolls)
    return;
  const int length = n > scrolls ? n - scrolls : 0;
  char text[sizeof(query)] = {};
  memcpy(text, query, length);
  TextFieldProps field;
  field.text = text;
  field.cursor = length;
  field.cursorVisible = true;
  textField(frame, {12, int16_t(y + 348), 456, 48}, field);
  QwertyKeyboardProps keys;
  keys.selectedIndex = length ? keyIndex(text[length - 1]) : -1;
  qwertyKeyboard(frame, {0, int16_t(y + 400), 480, 264}, keys);
}
} // namespace motion
