// Host-side unit tests for FreeInkUI. The library is freestanding C++, so the
// layout, routing, and virtualization logic is verified here without any
// device in the loop. Run with test/host/run.sh.

#include <FreeInkUI.h>
#include <FreeInkApp.h>
#include <FreeInkUILayout.h>
#include <FreeInkUIDisplayTarget.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <thread>

namespace {

int checksRun = 0;
int checksFailed = 0;

#define CHECK(cond)                                                        \
  do {                                                                     \
    ++checksRun;                                                           \
    if (!(cond)) {                                                         \
      ++checksFailed;                                                      \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
    }                                                                      \
  } while (0)

#define CHECK_EQ(a, b)                                                                                  \
  do {                                                                                                  \
    ++checksRun;                                                                                        \
    const auto va = (a);                                                                                \
    const auto vb = (b);                                                                                \
    if (!(va == vb)) {                                                                                  \
      ++checksFailed;                                                                                   \
      std::printf("FAIL %s:%d  %s == %s  (%ld != %ld)\n", __FILE__, __LINE__, #a, #b,                   \
                  static_cast<long>(va), static_cast<long>(vb));                                        \
    }                                                                                                   \
  } while (0)

using namespace freeink::ui;

// Records draw calls so component tests can assert on geometry and paint
// without a real panel.
class FakeDrawTarget : public DrawTarget {
 public:
  struct Op {
    enum Kind { Fill, Stroke, Text, Bitmap, Line, Triangle } kind;
    Rect rect;
    PaintKind paint;
    Color color;
    uint8_t radius;
    uint8_t corners;
    Rotation rotation;
    FontId font = 0;
    TextAlign align = TextAlign::Left;
    const uint8_t* bitmapData = nullptr;
    bool bold = false;
    char text[16] = {};  // a Text op's string, cut to fit
  };

  Op ops[256]{};
  size_t opCount = 0;
  mutable bool measuredForbiddenLabel = false;
  bool drewForbiddenLabel = false;
  int16_t charWidth = 6;
  int16_t boldCharWidth = 0;
  int16_t lineH = 12;
  int16_t fontLineH[DisplayTarget::FONT_SLOTS]{};
  int16_t fontCharWidth[DisplayTarget::FONT_SLOTS]{};  // per byte, in place of charWidth where set

  Size measureText(FontId font, const char* text, TextStyle style) const override {
    if (text != nullptr && std::strcmp(text, "must-not-measure") == 0)
      measuredForbiddenLabel = true;
    const int16_t perByte =
        font < DisplayTarget::FONT_SLOTS && fontCharWidth[font] > 0 ? fontCharWidth[font] : charWidth;
    const int16_t width = style.bold && boldCharWidth > 0 ? boldCharWidth : perByte;
    return Size{static_cast<int16_t>(width * static_cast<int16_t>(std::strlen(text))), lineHeight(font)};
  }
  int16_t lineHeight(FontId font) const override {
    return font < DisplayTarget::FONT_SLOTS && fontLineH[font] > 0 ? fontLineH[font] : lineH;
  }
  void fill(Rect rect, Paint paint, uint8_t radius, uint8_t corners) override {
    record(Op::Fill, rect, paint, radius, corners);
  }
  void stroke(Rect rect, Paint paint, uint8_t, uint8_t radius, uint8_t corners) override {
    record(Op::Stroke, rect, paint, radius, corners);
  }
  void line(Point from, Point to, uint8_t width, Paint paint) override {
    record(Op::Line,
           Rect{from.x, from.y, static_cast<int16_t>(to.x - from.x), static_cast<int16_t>(to.y - from.y)}, paint,
           width);
  }
  void triangle(Point a, Point, Point c, Paint paint) override {
    record(Op::Triangle, Rect{a.x, a.y, static_cast<int16_t>(c.x - a.x), static_cast<int16_t>(c.y - a.y)}, paint);
  }
  void text(Rect rect, const char* text, TextStyle style) override {
    if (text != nullptr && std::strcmp(text, "must-not-measure") == 0)
      drewForbiddenLabel = true;
    record(Op::Text, rect, Paint::solid(style.color), 0, CornersAll, style.rotation);
    if (opCount) {
      ops[opCount - 1].font = style.font;
      ops[opCount - 1].align = style.align;
      ops[opCount - 1].bold = style.bold;
      if (text) std::strncpy(ops[opCount - 1].text, text, sizeof(ops[opCount - 1].text) - 1);
    }
  }
  void bitmap(Rect rect, BitmapRef bitmap, BitmapMode, Paint foreground, Rotation rotation) override {
    record(Op::Bitmap, rect, foreground, 0, CornersAll, rotation);
    if (opCount) ops[opCount - 1].bitmapData = bitmap.data;
  }

  size_t countKind(Op::Kind kind) const {
    size_t n = 0;
    for (size_t i = 0; i < opCount; ++i)
      if (ops[i].kind == kind) ++n;
    return n;
  }

 private:
  void record(Op::Kind kind, Rect rect, Paint paint, uint8_t radius = 0, uint8_t corners = CornersAll,
              Rotation rotation = Rotation::None) {
    if (opCount < sizeof(ops) / sizeof(ops[0]))
      ops[opCount++] = Op{kind, rect, paint.kind, paint.color, radius, corners, rotation};
  }
};

DeviceContext makeDevice(int16_t w = 480, int16_t h = 800) {
  DeviceContext device;
  device.width = w;
  device.height = h;
  device.hasTouch = true;
  return device;
}

void testRect() {
  Rect r{10, 20, 100, 50};
  CHECK_EQ(r.right(), 110);
  CHECK_EQ(r.bottom(), 70);
  CHECK(r.contains(10, 20));
  CHECK(r.contains(109, 69));
  CHECK(!r.contains(110, 20));
  CHECK(!r.contains(10, 70));
  Rect inset = r.inset(Insets{5, 10, 5, 10});
  CHECK_EQ(inset.x, 20);
  CHECK_EQ(inset.y, 25);
  CHECK_EQ(inset.width, 80);
  CHECK_EQ(inset.height, 40);
  CHECK((Rect{0, 0, 0, 10}.empty()));
  CHECK(!r.empty());
}

// Framebuffer-backed native target: draws into a real 1-bit buffer with no
// GfxRenderer. Convention: set bit = white, clear bit = black ink.
void testDisplayTarget() {
  constexpr int16_t W = 64, H = 32, WB = W / 8;
  DisplayTarget unbound(nullptr, W, H, WB, Orientation::LandscapeCounterClockwise);
  CHECK(!unbound.ready());
  unbound.fill(Rect{0, 0, 4, 4}, Paint::solid(Color::Black));

  uint8_t fb[WB * H];
  std::memset(fb, 0xFF, sizeof(fb));  // white page
  // Native orientation so the raw-framebuffer reads below use logical == panel
  // coordinates (the default would rotate this landscape buffer to portrait).
  DisplayTarget target(fb, W, H, WB, Orientation::LandscapeCounterClockwise);
  CHECK(target.ready());

  const auto pixelInk = [&](int16_t x, int16_t y) {
    return ((fb[y * WB + (x >> 3)] >> (7 - (x & 7))) & 0x01) == 0;  // clear bit = ink
  };

  // Solid black fill flips the covered region to ink and leaves the rest white.
  target.fill(Rect{2, 2, 8, 8}, Paint::solid(Color::Black));
  CHECK(pixelInk(2, 2));
  CHECK(pixelInk(9, 9));
  CHECK(!pixelInk(10, 10));  // outside the rect stays white
  CHECK(!pixelInk(1, 1));

  // White fill clears ink back to white (idempotent on a white page).
  target.fill(Rect{2, 2, 8, 8}, Paint::solid(Color::White));
  CHECK(!pixelInk(5, 5));

  // measureText is proportional and positive; lineHeight matches the font.
  const TextStyle style{};
  CHECK_EQ(target.lineHeight(0), kNotoSansFont.yAdvance);
  const Size w1 = target.measureText(0, "i", style);
  const Size w2 = target.measureText(0, "W", style);
  CHECK(w1.width > 0);
  CHECK(w2.width > w1.width);  // 'W' is wider than 'i' (proportional)

  // Text lays down ink somewhere in its rect.
  std::memset(fb, 0xFF, sizeof(fb));
  target.text(Rect{0, 0, W, H}, "Ag", style);
  size_t inkCount = 0;
  for (int16_t y = 0; y < H; ++y)
    for (int16_t x = 0; x < W; ++x)
      if (pixelInk(x, y)) ++inkCount;
  CHECK(inkCount > 0);

  // Inverted text (color White) draws nothing onto an already-white page.
  std::memset(fb, 0xFF, sizeof(fb));
  TextStyle white = style;
  white.color = Color::White;
  target.text(Rect{0, 0, W, H}, "Ag", white);
  for (int16_t y = 0; y < H; ++y)
    for (int16_t x = 0; x < W; ++x) CHECK(!pixelInk(x, y));

  // The ellipsis codepoint measures as three dots, not one unknown box.
  const Size dots = target.measureText(0, "...", style);
  const Size ell = target.measureText(0, "\xE2\x80\xA6", style);
  CHECK_EQ(dots.width, ell.width);

  // Swapping a slot's font changes its metrics independently of slot 0.
  // (Re-pointing at the same font is a no-op; just exercise the API.)
  target.setFont(2, kNotoSansFont);
  CHECK_EQ(target.lineHeight(2), kNotoSansFont.yAdvance);
}

// Anti-aliased fonts (bpp == 4) store 4-bit coverage per pixel; DisplayTarget
// reproduces partial coverage through its ordered Bayer dither.
void testCenteredDigitInk() {
  // Deliberately asymmetric bearings and advances must not offset the digit.
  static constexpr uint8_t bits[] = {0xFF, 0xFE}; // filled 3x5 glyph
  static constexpr FontGlyph glyphs[] = {{0, 3, 5, 11, 4, -7}, {0, 3, 5, 6, -2, -3}};
  static constexpr BitmapFont font = {bits, glyphs, '0', '1', 16, 12, 3, 5, 1};
  uint8_t fb[8 * 64];
  DisplayTarget target(fb, 64, 64, 8, Orientation::LandscapeCounterClockwise);
  target.setFont(font);
  TextStyle style;
  style.align = TextAlign::Center;
  for (const char* digit : {"0", "1"}) {
    std::memset(fb, 0xFF, sizeof fb);
    target.text(Rect{10, 10, 40, 40}, digit, style);
    int minX = 64, minY = 64, maxX = -1, maxY = -1;
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) {
        if (fb[y * 8 + x / 8] & (0x80 >> (x % 8))) continue;
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
      }
    }
    CHECK_EQ(minX, 28);
    CHECK_EQ(maxX, 30);
    CHECK_EQ(minY, 27);
    CHECK_EQ(maxY, 31);
  }
}

void testDisplayTargetAlphaFont() {
  constexpr int16_t W = 32, H = 16, WB = W / 8;
  uint8_t fb[WB * H];
  DisplayTarget target(fb, W, H, WB, Orientation::LandscapeCounterClockwise);

  const auto pixelInk = [&](int16_t x, int16_t y) {
    return ((fb[y * WB + (x >> 3)] >> (7 - (x & 7))) & 0x01) == 0;  // clear bit = ink
  };
  const auto inkCount = [&] {
    size_t count = 0;
    for (int16_t y = 0; y < H; ++y)
      for (int16_t x = 0; x < W; ++x)
        if (pixelInk(x, y)) ++count;
    return count;
  };

  // One 8x8 glyph mapped to 'A'; 64 pixels = 32 bytes of packed nibbles.
  static constexpr FontGlyph glyphs8x8[] = {{0, 8, 8, 9, 0, -8}};
  const TextStyle style{};

  // Full coverage (15) plots every glyph pixel, exactly like a 1-bit glyph.
  static constexpr uint8_t solid[32] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  static constexpr BitmapFont solidFont = {solid, glyphs8x8, 'A', 'A', 10, 8, 8, 8, 4};
  target.setFont(0, solidFont);
  std::memset(fb, 0xFF, sizeof(fb));
  target.text(Rect{0, 0, W, H}, "A", style);
  CHECK_EQ(inkCount(), 64u);

  // Half coverage (8) dithers to exactly 8 of every 16 pixels: an 8x8 glyph
  // spans each Bayer cell four times regardless of where it lands.
  static constexpr uint8_t half[32] = {0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88,
                                       0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88,
                                       0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88};
  static constexpr BitmapFont halfFont = {half, glyphs8x8, 'A', 'A', 10, 8, 8, 8, 4};
  target.setFont(0, halfFont);
  std::memset(fb, 0xFF, sizeof(fb));
  target.text(Rect{0, 0, W, H}, "A", style);
  CHECK_EQ(inkCount(), 32u);

  // Zero coverage leaves the background untouched.
  static constexpr uint8_t clear[32] = {};
  static constexpr BitmapFont clearFont = {clear, glyphs8x8, 'A', 'A', 10, 8, 8, 8, 4};
  target.setFont(0, clearFont);
  std::memset(fb, 0xFF, sizeof(fb));
  target.text(Rect{0, 0, W, H}, "A", style);
  CHECK_EQ(inkCount(), 0u);

  // Nibble order is high-first: a 2x1 glyph with coverage [15, 0] inks only
  // its left pixel.
  static constexpr uint8_t pair[] = {0xF0};
  static constexpr FontGlyph glyphs2x1[] = {{0, 2, 1, 3, 0, -1}};
  static constexpr BitmapFont pairFont = {pair, glyphs2x1, 'A', 'A', 3, 2, 2, 1, 4};
  target.setFont(0, pairFont);
  std::memset(fb, 0xFF, sizeof(fb));
  target.text(Rect{0, 0, W, H}, "A", style);
  CHECK_EQ(inkCount(), 1u);

  // Inverted (white) alpha text plots white onto a black page.
  target.setFont(0, solidFont);
  std::memset(fb, 0x00, sizeof(fb));
  TextStyle white = style;
  white.color = Color::White;
  target.text(Rect{0, 0, W, H}, "A", white);
  size_t whiteCount = 0;
  for (int16_t y = 0; y < H; ++y)
    for (int16_t x = 0; x < W; ++x)
      if (!pixelInk(x, y)) ++whiteCount;
  CHECK_EQ(whiteCount, 64u);

  target.setFont(kNotoSansFont);  // restore for any later use
}

#if FREEINK_UI_GRAY16
// With a 16-level frame attached, grays are flat levels and glyph coverage is
// blended over what is under it; the 1-bit frame is still drawn. Levels are
// ink: 0 = white .. 15 = darkest, left pixel in the high nibble.
void testDisplayTargetGray16() {
  constexpr int16_t W = 32, H = 16, WB = W / 8;
  uint8_t fb[WB * H];
  uint8_t gray[W / 2 * H];
  const auto level = [&](int x, int y) { return (gray[y * (W / 2) + x / 2] >> ((x & 1) ? 0 : 4)) & 0x0F; };
  const auto ink = [&](int x, int y) { return ((fb[y * WB + (x >> 3)] >> (7 - (x & 7))) & 0x01) == 0; };

  DisplayTarget target(fb, W, H, WB, Orientation::LandscapeCounterClockwise);
  std::memset(fb, 0xFF, sizeof(fb));
  std::memset(gray, 0x00, sizeof(gray));
  target.setGray16(gray);
  target.fill(Rect{0, 0, 4, 4}, Paint::solid(Color::Black));
  target.fill(Rect{4, 0, 4, 4}, Paint::solid(Color::DarkGray));
  target.fill(Rect{8, 0, 4, 4}, Paint::solid(Color::LightGray));
  for (int y = 0; y < 4; ++y) {
    for (int x = 0; x < 4; ++x) {
      CHECK_EQ(level(x, y), 15);
      CHECK_EQ(level(x + 4, y), 11);
      CHECK_EQ(level(x + 8, y), 4);
      CHECK(ink(x, y));
    }
  }
  CHECK_EQ(level(12, 0), 0);  // untouched paper
  CHECK_EQ(level(3, 4), 0);
  target.fill(Rect{0, 8, 1, 1}, Paint::solid(Color::Black));
  CHECK_EQ(gray[8 * (W / 2)], 0xF0);  // left pixel is the high nibble

  static constexpr FontGlyph glyphs8x8[] = {{0, 8, 8, 9, 0, -8}};
  static uint8_t cover[32];
  static const BitmapFont font = {cover, glyphs8x8, 'A', 'A', 10, 8, 8, 8, 4};
  target.setFont(0, font);
  const TextStyle style{};
  // Coverage 5 of 15 on white paper is level 5 across the glyph; below half,
  // the 1-bit frame gets no ink.
  std::memset(cover, 0x55, sizeof(cover));
  std::memset(fb, 0xFF, sizeof(fb));
  std::memset(gray, 0x00, sizeof(gray));
  target.text(Rect{0, 0, W, H}, "A", style);
  int covered = 0, inked = 0;
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
      if (level(x, y) == 5) ++covered;
      else CHECK_EQ(level(x, y), 0);
      if (ink(x, y)) ++inked;
    }
  CHECK_EQ(covered, 64);
  CHECK_EQ(inked, 0);
  // Coverage 10 is level 10 and inks the 1-bit frame.
  std::memset(cover, 0xAA, sizeof(cover));
  std::memset(fb, 0xFF, sizeof(fb));
  std::memset(gray, 0x00, sizeof(gray));
  target.text(Rect{0, 0, W, H}, "A", style);
  CHECK_EQ(level(3, 5), 10);
  CHECK(ink(3, 5));
  // White text at coverage 5 over black lifts it a third of the way.
  std::memset(cover, 0x55, sizeof(cover));
  std::memset(gray, 0xFF, sizeof(gray));
  TextStyle white = style;
  white.color = Color::White;
  target.text(Rect{0, 0, W, H}, "A", white);
  CHECK_EQ(level(3, 5), 10);

  // Rotation: logical (0, 0) in Portrait is panel (0, H - 1).
  DisplayTarget portrait(fb, W, H, WB, Orientation::Portrait);
  std::memset(gray, 0x00, sizeof(gray));
  portrait.setGray16(gray);
  portrait.fill(Rect{0, 0, 1, 1}, Paint::solid(Color::Black));
  CHECK_EQ(level(0, H - 1), 15);
  CHECK_EQ(level(1, H - 1), 0);

  // Detached, the frame is left alone and coverage dithers as before.
  target.setGray16(nullptr);
  std::memset(gray, 0x00, sizeof(gray));
  std::memset(fb, 0xFF, sizeof(fb));
  target.text(Rect{0, 0, W, H}, "A", style);
  CHECK_EQ(level(3, 5), 0);
  CHECK(ink(3, 5) || ink(4, 5) || ink(3, 6) || ink(4, 6));  // coverage 5 dithers some ink
  target.setFont(kNotoSansFont);
}

#endif  // FREEINK_UI_GRAY16

void testStackFillsExactly() {
  // header + flex content + footer: classic screen split.
  Stack<3> stack(Rect{0, 0, 480, 800}, Axis::Column, 0);
  stack.fixed(48);
  stack.flex(1);
  stack.fixed(40);
  stack.layout();
  CHECK_EQ(stack.rect(0).height, 48);
  CHECK_EQ(stack.rect(1).height, 712);
  CHECK_EQ(stack.rect(2).height, 40);
  CHECK_EQ(stack.rect(2).bottom(), 800);
}

void testStackFlexRemainderWithTrailingFixed() {
  // 100px across three equal flex slots leaves a remainder of 1; the last
  // *flex* slot must absorb it even when a fixed slot comes after.
  Stack<4> stack(Rect{0, 0, 130, 40}, Axis::Row, 0);
  stack.flex(1);
  stack.flex(1);
  stack.flex(1);
  stack.fixed(30);
  stack.layout();
  CHECK_EQ(stack.rect(0).width + stack.rect(1).width + stack.rect(2).width, 100);
  CHECK_EQ(stack.rect(3).width, 30);
  CHECK_EQ(stack.rect(3).right(), 130);
}

void testStackGaps() {
  Stack<3> stack(Rect{0, 0, 100, 320}, Axis::Column, 10);
  stack.fixed(100);
  stack.fixed(100);
  stack.fixed(100);
  stack.layout();
  CHECK_EQ(stack.rect(0).y, 0);
  CHECK_EQ(stack.rect(1).y, 110);
  CHECK_EQ(stack.rect(2).y, 220);
}

void testEnsureMinTouchRect() {
  const Rect bounds{0, 0, 480, 800};
  Rect grown = ensureMinTouchRect(Rect{100, 100, 20, 20}, 44, bounds);
  CHECK_EQ(grown.width, 44);
  CHECK_EQ(grown.height, 44);
  CHECK_EQ(grown.x, 88);
  CHECK_EQ(grown.y, 88);
  // Clamped at the screen edge instead of spilling off-panel.
  Rect corner = ensureMinTouchRect(Rect{470, 790, 10, 10}, 44, bounds);
  CHECK_EQ(corner.right(), 480);
  CHECK_EQ(corner.bottom(), 800);
  CHECK_EQ(corner.width, 44);
}

void testKeyGridReadoutLayout() {
  // Picco-sized landscape drawer, including calibration insets and UI scales.
  for (const int16_t rowHeight : {48, 60, 72}) {
    const Rect body{24, 180, 752, 260};
    const auto stacked = keyGridReadoutLayout(body, rowHeight, 220, 16, 16, false);
    const auto beside = keyGridReadoutLayout(body, rowHeight, 220, 16, 16, true);
    CHECK_EQ(beside.grid.y, body.y);
    CHECK(beside.grid.height > stacked.grid.height);
    CHECK(beside.readout.right() < beside.grid.x);
    CHECK(beside.backspace.right() < beside.grid.x);
    CHECK_EQ(beside.backspace.y, beside.readout.y);
    CHECK_EQ(beside.backspace.height, beside.readout.height);
    CHECK_EQ(beside.backspace.x, beside.readout.right() + 16);
    const int16_t sideWidth = beside.grid.x - body.x - 16;
    CHECK_EQ(beside.readout.x, body.x + (sideWidth - (220 + 16 + rowHeight)) / 2);
    CHECK_EQ(beside.readout.y, body.y + (beside.grid.height - rowHeight) / 2);
    CHECK(beside.grid.right() <= body.right());
    CHECK(beside.grid.bottom() <= body.bottom());

    FakeDrawTarget draw;
    DeviceContext device;
    device.width = 800;
    device.height = 480;
    InputSnapshot input;
    InteractionBuffer<16> interactions;
    Frame<16> frame(draw, device, input, interactions);
    KeyGridKey keys[12]{};
    for (int i = 0; i < 12; ++i) {
      keys[i].label = "1";
      keys[i].value = static_cast<int16_t>(i);
    }
    KeyGridProps props;
    props.keys = keys;
    props.rows = 4;
    props.cols = 3;
    props.action = 12;
    props.inputMask = InputTouch;
    props.gap = 8;
    props.minTouchSize = 28;
    ButtonProps backspace;
    backspace.action = 13;
    backspace.inputMask = InputTouch;
    button(frame, beside.backspace, backspace);
    keyGrid(frame, beside.grid, props);
    InputSnapshot erase;
    erase.touchReleased = true;
    erase.touchX = beside.backspace.x + beside.backspace.width / 2;
    erase.touchY = beside.backspace.y + beside.backspace.height / 2;
    CHECK_EQ(interactions.route(erase).action, 13);
    const int16_t cellW = (beside.grid.width - 16) / 3;
    const int16_t cellH = (beside.grid.height - 24) / 4;
    for (int i = 0; i < 12; ++i) {
      // Both cell edges and its center must resolve to that key, never a neighbor.
      for (const int16_t dx : {int16_t{0}, static_cast<int16_t>(cellW / 2), static_cast<int16_t>(cellW - 1)}) {
        for (const int16_t dy : {int16_t{0}, static_cast<int16_t>(cellH / 2), static_cast<int16_t>(cellH - 1)}) {
          InputSnapshot tap;
          tap.touchReleased = true;
          tap.touchX = beside.grid.x + (i % 3) * (cellW + 8) + dx;
          tap.touchY = beside.grid.y + (i / 3) * (cellH + 8) + dy;
          const auto event = interactions.route(tap);
          CHECK_EQ(event.action, 12);
          CHECK_EQ(event.value, i);
        }
      }
    }
  }
  const Rect portrait{16, 200, 448, 500};
  const auto unchanged = keyGridReadoutLayout(portrait, 60, 220, 16, 16, true);
  CHECK_EQ(unchanged.readout.y, portrait.y);
  CHECK_EQ(unchanged.grid.y, portrait.y + 76);
  // A long readout must not squeeze the keypad into unreadable columns.
  const auto longValue = keyGridReadoutLayout(Rect{0, 0, 752, 260}, 72, 600, 16, 16, true);
  CHECK_EQ(longValue.grid.y, 88);
}

void testTouchRouting() {
  InteractionBuffer<8> buffer;
  buffer.addInteraction(Interaction{Rect{0, 0, 100, 100}, 1, 0, InputTouch, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{50, 50, 100, 100}, 2, 7, InputTouch, StateNormal, 0});

  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 60;
  tap.touchY = 60;
  ActionEvent event = buffer.route(tap);
  // Overlap: the last registered interaction (drawn on top) wins.
  CHECK_EQ(event.action, 2);
  CHECK_EQ(event.value, 7);

  tap.touchX = 10;
  tap.touchY = 10;
  event = buffer.route(tap);
  CHECK_EQ(event.action, 1);

  tap.touchX = 300;
  tap.touchY = 300;
  event = buffer.route(tap);
  CHECK(!event);
}

void testDisabledSkipsTouch() {
  InteractionBuffer<8> buffer;
  buffer.addInteraction(Interaction{Rect{0, 0, 100, 100}, 1, 0, InputTouch, StateDisabled, 0});
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 10;
  tap.touchY = 10;
  CHECK(!buffer.route(tap));
}

void testDragRouting() {
  InteractionBuffer<8> buffer;
  // 0: slider, 1: plain button below it.
  buffer.addInteraction(
      Interaction{Rect{0, 0, 201, 40}, 1, 0, static_cast<uint16_t>(InputTouch | InputDrag), StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 40, 100, 40}, 2, 0, InputTouch, StateNormal, 0});

  // A drag that starts moving at once never reads as a tap, so it arrives as
  // a bare held frame with no press edge.
  const auto contactAt = [](int16_t x, int16_t y) {
    InputSnapshot snap;
    snap.touchHeld = true;
    snap.touchX = x;
    snap.touchY = y;
    return snap;
  };
  ActionEvent event = buffer.route(contactAt(100, 20));
  CHECK_EQ(event.action, 1);
  CHECK_EQ(event.dragPermille, 500);

  // Grab semantics: later frames follow the finger, even off the rect.
  const InputSnapshot held = contactAt(260, 300);
  event = buffer.route(held);
  CHECK_EQ(event.action, 1);
  CHECK_EQ(event.dragPermille, 1000);

  // The release commits the drag at the LAST HELD position, even though the
  // release frame itself arrives off-target (-1,-1: the tap classifier gave
  // up on the contact). Without this the drag's final value depends on the
  // release frame's coordinates -- the touch-down point for sub-swipe-length
  // contacts (the value snaps back to where the drag started) or nothing at
  // all for longer ones.
  InputSnapshot release;
  release.touchReleased = true;
  release.touchX = -1;
  release.touchY = -1;
  ActionEvent end = buffer.route(release);
  CHECK_EQ(end.action, 1);
  CHECK_EQ(end.dragPermille, 1000);

  // Same, for a short drag whose release still classifies as a tap and so
  // carries the touch-DOWN point: the drag's last position wins over it.
  CHECK_EQ(buffer.route(contactAt(100, 20)).dragPermille, 500);
  CHECK_EQ(buffer.route(contactAt(150, 20)).dragPermille, 750);
  InputSnapshot tapRelease;
  tapRelease.touchReleased = true;
  tapRelease.touchX = 100;  // classifier reports where the contact began
  tapRelease.touchY = 20;
  CHECK_EQ(buffer.route(tapRelease).dragPermille, 750);

  // The landing point decides, not the live one: a contact beginning off the
  // slider never grabs it, however far it then travels across it. The button
  // it landed on is not bound either — InputDrag is not part of the InputTouch
  // fallback, so activeIndex stays clear.
  CHECK(!buffer.route(contactAt(50, 60)));
  CHECK_EQ(buffer.activeIndex(), -1);
  CHECK(!buffer.route(held));
  buffer.route(release);

  // Touch-only elements are never bound, so the button keeps its press edge.
  InputSnapshot press;
  press.touchPressed = true;
  press.touchX = 50;
  press.touchY = 60;
  CHECK(!buffer.route(press));
  CHECK_EQ(buffer.activeIndex(), 1);
  buffer.route(release);

  // A repaint routes a default-constructed snapshot through the same buffer.
  // It must not end the contact: the drag stays bound across it and keeps
  // following the finger off the rect.
  CHECK(buffer.route(contactAt(100, 20)));
  buffer.route(InputSnapshot{});
  ActionEvent stillHeld = buffer.route(contactAt(400, 300));
  CHECK_EQ(stillHeld.action, 1);
  CHECK_EQ(stillHeld.dragPermille, 1000);
  buffer.route(release);

  // The release edge is what opens the latch, so the next contact binds fresh
  // rather than inheriting what the last one held.
  CHECK(!buffer.route(contactAt(50, 60)));
  CHECK_EQ(buffer.activeIndex(), -1);
  buffer.route(release);

  // A disabled slider is inert on the contact edge too.
  buffer.clear();
  buffer.addInteraction(
      Interaction{Rect{0, 0, 201, 40}, 1, 0, static_cast<uint16_t>(InputTouch | InputDrag), StateDisabled, 0});
  CHECK(!buffer.route(contactAt(100, 20)));
}

void testLongPressRouting() {
  InteractionBuffer<8> buffer;
  buffer.addInteraction(Interaction{Rect{0, 0, 100, 100}, 1, 5,
                                    static_cast<uint16_t>(InputTouch | InputLongPress | InputConfirm), StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{100, 0, 100, 100}, 2, 0, InputTouch, StateNormal, 0});

  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 10;
  tap.touchY = 10;
  ActionEvent event = buffer.route(tap);
  CHECK_EQ(event.action, 1);
  CHECK(!event.longPress);

  InputSnapshot hold = tap;
  hold.longPress = true;
  event = buffer.route(hold);
  CHECK_EQ(event.action, 1);
  CHECK_EQ(event.value, 5);
  CHECK(event.longPress);

  // A touch-only interaction never receives long-press releases.
  hold.touchX = 110;
  CHECK(!buffer.route(hold));

  // Non-touch dispatch paths report longPress false.
  buffer.setFocusedIndex(0);
  InputSnapshot confirm;
  confirm.confirm = true;
  event = buffer.route(confirm);
  CHECK_EQ(event.action, 1);
  CHECK(!event.longPress);
}

void testFocusNavigationWrapsAndSkips() {
  InteractionBuffer<8> buffer;
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 1, 0, InputDefault, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 10, 10, 10}, 2, 0, InputDefault, StateDisabled, 0});
  buffer.addInteraction(Interaction{Rect{0, 20, 10, 10}, 3, 0, InputDefault, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 30, 10, 10}, 4, 0, InputTouch, StateNormal, 0});  // not focusable

  InputSnapshot next;
  next.focusNext = true;
  buffer.route(next);
  CHECK_EQ(buffer.focusedIndex(), 0);
  buffer.route(next);  // skips disabled index 1
  CHECK_EQ(buffer.focusedIndex(), 2);
  buffer.route(next);  // skips touch-only index 3, wraps to 0
  CHECK_EQ(buffer.focusedIndex(), 0);

  InputSnapshot prev;
  prev.focusPrev = true;
  buffer.route(prev);  // wraps backward past 3 and 1
  CHECK_EQ(buffer.focusedIndex(), 2);

  InputSnapshot confirm;
  confirm.confirm = true;
  ActionEvent event = buffer.route(confirm);
  CHECK_EQ(event.action, 3);
}

void testConfirmIgnoresStaleFocus() {
  InteractionBuffer<8> buffer;
  for (int i = 0; i < 5; ++i) {
    buffer.addInteraction(Interaction{Rect{0, static_cast<int16_t>(i * 10), 10, 10}, static_cast<ActionId>(i + 1), 0,
                                      InputDefault, StateNormal, 0});
  }
  buffer.setFocusedIndex(4);

  // New screen renders fewer interactions; the old focus index is now stale.
  buffer.clear();
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 9, 0, InputDefault, StateNormal, 0});
  InputSnapshot confirm;
  confirm.confirm = true;
  CHECK(!buffer.route(confirm));
}

void testConfirmRespectsInputMask() {
  InteractionBuffer<8> buffer;
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 1, 0, InputTouch | InputFocus, StateNormal, 0});
  buffer.setFocusedIndex(0);
  InputSnapshot confirm;
  confirm.confirm = true;
  CHECK(!buffer.route(confirm));
}

void testEdgeButtonsAndSwipes() {
  InteractionBuffer<8> buffer;
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 1, 0, InputBack, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 0, 480, 800}, 2, 0, InputSwipeLeft, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 0, 480, 800}, 3, 0, InputSwipeRight, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 4, 0, InputPrev, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 5, 0, InputNext, StateNormal, 0});

  InputSnapshot input;
  input.back = true;
  CHECK_EQ(buffer.route(input).action, 1);
  input = InputSnapshot{};
  input.swipeLeft = true;
  CHECK_EQ(buffer.route(input).action, 2);
  input = InputSnapshot{};
  input.swipeRight = true;
  CHECK_EQ(buffer.route(input).action, 3);
  input = InputSnapshot{};
  input.prev = true;
  CHECK_EQ(buffer.route(input).action, 4);
  input = InputSnapshot{};
  input.next = true;
  CHECK_EQ(buffer.route(input).action, 5);
}

// Cross-task double-buffer contract (added for the render-task-vs-loop-task
// interaction table race): publishedCount()/publishedData()/routePublished()
// must keep reporting the previous generation for as long as a new one is
// being built via beginPublishCycle()/clear()/addInteraction(), and only
// switch over atomically once publish() is called -- never a mix of the two.
// A caller that never opts in must see the exact single-buffer behavior this
// whole file's other tests rely on.
void testPublishCycleIsolatesReaders() {
  InteractionBuffer<8> buffer;

  // Establish a known "old" generation and publish it.
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 1, 0, InputTouch, StateNormal, 0});
  buffer.publish();
  CHECK_EQ(buffer.publishedCount(), 1u);
  CHECK_EQ(buffer.publishedData()[0].action, 1);

  // Start building the next generation. A concurrent reader (publishedCount/
  // publishedData/routePublished) must still see the OLD generation,
  // untouched, for as long as this isn't published yet.
  buffer.beginPublishCycle();
  buffer.clear();
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 2, 0, InputTouch, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{10, 0, 10, 10}, 3, 0, InputTouch, StateNormal, 0});
  CHECK_EQ(buffer.publishedCount(), 1u);
  CHECK_EQ(buffer.publishedData()[0].action, 1);
  // The generation being built (what Frame uses during layout) already
  // reflects the new rects.
  CHECK_EQ(buffer.count(), 2u);
  CHECK_EQ(buffer.data()[1].action, 3);

  // Publish: readers now atomically see the complete new generation.
  buffer.publish();
  CHECK_EQ(buffer.publishedCount(), 2u);
  CHECK_EQ(buffer.publishedData()[0].action, 2);
  CHECK_EQ(buffer.publishedData()[1].action, 3);

  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 5;
  tap.touchY = 5;
  CHECK_EQ(buffer.routePublished(tap).action, 2);

  // A caller that never calls beginPublishCycle()/publish() at all (every
  // other test in this file, and every existing single-task consumer) keeps
  // behaving exactly like the pre-double-buffer design.
  InteractionBuffer<8> plain;
  plain.addInteraction(Interaction{Rect{0, 0, 10, 10}, 9, 0, InputTouch, StateNormal, 0});
  plain.clear();
  plain.addInteraction(Interaction{Rect{0, 0, 10, 10}, 10, 0, InputTouch, StateNormal, 0});
  CHECK_EQ(plain.count(), 1u);
  CHECK_EQ(plain.data()[0].action, 10);
}

void testListHelpers() {
  CHECK_EQ(listVisibleRows(Rect{0, 0, 100, 360}, 36, 0), 10);
  CHECK_EQ(listVisibleRows(Rect{0, 0, 100, 359}, 36, 0), 9);
  CHECK_EQ(listVisibleRows(Rect{0, 0, 100, 100}, 30, 5), 3);  // 3*30 + 2*5 = 100
  CHECK_EQ(listVisibleRows(Rect{0, 0, 100, 0}, 36, 0), 0);

  // Selection below the window scrolls down just enough.
  CHECK_EQ(listTopIndexFor(12, 0, 5, 20), 8);
  // Selection above the window scrolls up to it.
  CHECK_EQ(listTopIndexFor(2, 8, 5, 20), 2);
  // Selection already visible keeps the window.
  CHECK_EQ(listTopIndexFor(9, 8, 5, 20), 8);
  // Top index clamps to the end of the list.
  CHECK_EQ(listTopIndexFor(-1, 99, 5, 20), 15);
  // Short lists never scroll.
  CHECK_EQ(listTopIndexFor(3, 0, 5, 4), 0);
}

void testListVirtualization() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  ListItem items[20]{};
  char labels[20][8];
  for (int i = 0; i < 20; ++i) {
    std::snprintf(labels[i], sizeof(labels[i]), "row%d", i);
    items[i].label = labels[i];
    items[i].actionValue = static_cast<int16_t>(i);
    items[i].enabled = true;
  }

  ListProps props;
  props.items = items;
  props.count = 20;
  props.topIndex = 10;
  props.selectedIndex = 12;
  props.action = 42;
  props.rowHeight = 40;
  list(frame, Rect{0, 0, 480, 200}, props);  // fits 5 full rows

  // Only the window [10, 15) registers interactions.
  CHECK_EQ(interactions.count(), 5u);
  CHECK_EQ(interactions.data()[0].value, 10);
  CHECK_EQ(interactions.data()[4].value, 14);

  // Tapping the third visible row resolves to absolute item 12.
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 100;
  tap.touchY = 90;
  ActionEvent event = interactions.route(tap);
  CHECK_EQ(event.action, 42);
  CHECK_EQ(event.value, 12);

  // Overflowing list draws the scroll indicator on the right edge.
  bool sawThumb = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.x >= 477 && op.paint == PaintKind::Solid &&
        op.color == Color::Black && op.rect.height < 200) {
      sawThumb = true;
    }
  }
  CHECK(sawThumb);
}

void testListRevealActionTargetsOneRow() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> hits;
  Frame<8> frame(draw, device, input, hits);
  ListItem items[3]{};
  for (int i = 0; i < 3; ++i) {
    items[i].label = "Book";
    items[i].actionValue = static_cast<int16_t>(i);
  }
  static const uint8_t iconBits[72]{};
  items[1].icon = BitmapRef{iconBits, 24, 24};
  ListRevealAction reveal;
  reveal.index = 1;
  reveal.action = 9;
  reveal.icon = items[1].icon;
  reveal.width = 80;
  ListProps props;
  props.items = items;
  props.count = 3;
  props.action = 5;
  props.inputMask = InputTouch;
  props.rowHeight = 40;
  props.rowRadius = 6;
  props.scrollIndicator = false;
  props.reveal = &reveal;
  list(frame, Rect{0, 0, 160, 120}, props);

  bool rowIconVisible = false;
  bool roundedButton = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.rect.y < 40 || op.rect.y >= 80) continue;
    if (op.kind == FakeDrawTarget::Op::Bitmap && op.rect.x >= 0 && op.rect.x < 80) rowIconVisible = true;
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.x >= 80 && op.radius == props.rowRadius) roundedButton = true;
  }
  CHECK(rowIconVisible);
  CHECK(roundedButton);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 3u);
  CHECK_EQ(hits.count(), 4u);
  Interaction hit;
  CHECK(hits.hitPublished(120, 60, 9, hit));
  CHECK_EQ(hit.value, 1);
  CHECK(!hits.hitPublished(120, 20, 9, hit));
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 120;
  tap.touchY = 60;
  CHECK_EQ(hits.route(tap).action, 9);
  tap.touchX = 20;
  CHECK_EQ(hits.route(tap).action, 5);
}

void testListClampsBadTopIndex() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  ListItem items[6]{};
  for (int i = 0; i < 6; ++i) {
    items[i].label = "x";
    items[i].actionValue = static_cast<int16_t>(i);
    items[i].enabled = true;
  }
  ListProps props;
  props.items = items;
  props.count = 6;
  props.topIndex = 50;  // way past the end
  props.action = 7;
  props.rowHeight = 40;
  list(frame, Rect{0, 0, 480, 160}, props);  // fits 4 rows

  CHECK_EQ(interactions.count(), 4u);
  CHECK_EQ(interactions.data()[0].value, 2);  // clamped to count - visible
  CHECK_EQ(interactions.data()[3].value, 5);
}

// items can be a small window around the viewport (itemsWindowFirst) instead
// of an array of all `count` entries; absolute indexing and interactions stay
// identical to the full-array form.
void testListItemsWindow() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  // Window holds absolute rows 10..17 of a 100-row list.
  ListItem window[8]{};
  char labels[8][8];
  for (int i = 0; i < 8; ++i) {
    std::snprintf(labels[i], sizeof(labels[i]), "row%d", 10 + i);
    window[i].label = labels[i];
    window[i].actionValue = static_cast<int16_t>(10 + i);
    window[i].enabled = true;
  }

  ListProps props;
  props.items = window;
  props.itemsWindowFirst = 10;
  props.itemsWindowCount = 8;
  props.count = 100;
  props.topIndex = 12;
  props.selectedIndex = 14;
  props.action = 9;
  props.rowHeight = 40;
  list(frame, Rect{0, 0, 480, 200}, props); // fits 5 rows: absolute 12..16

  CHECK_EQ(interactions.count(), 5u);
  CHECK_EQ(interactions.data()[0].value, 12);
  CHECK_EQ(interactions.data()[4].value, 16);
}

// The virtual window only needs rows that can actually be drawn. In
// particular, list() must not measure an extra row after the viewport is full:
// callers often store exactly the visible window, so that read would be past
// their ListItem array.
void testListItemsWindowStopsBeforePastEndMeasurement() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  ListItem window[6]{};
  for (int i = 0; i < 6; ++i) {
    window[i].label = i == 5 ? "must-not-measure" : "row";
    window[i].actionValue = static_cast<int16_t>(10 + i);
  }

  ListProps props;
  props.items = window;
  props.itemsWindowFirst = 10;
  props.itemsWindowCount = 5;
  props.count = 100;
  props.topIndex = 10;
  props.action = 9;
  props.rowHeight = 19;
  list(frame, Rect{0, 0, 480, 95}, props);  // exactly 5 visible rows

  CHECK_EQ(interactions.count(), 5u);
  CHECK(!draw.measuredForbiddenLabel);
  CHECK(!draw.drewForbiddenLabel);
}

void testListItemsWindowSkipsUnavailablePartialPreview() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  ListItem window[6]{};
  for (int i = 0; i < 6; ++i) {
    window[i].label = i == 5 ? "must-not-measure" : "row";
    window[i].actionValue = static_cast<int16_t>(10 + i);
  }

  ListProps props;
  props.items = window;
  props.itemsWindowFirst = 10;
  props.itemsWindowCount = 5;
  props.count = 100;
  props.topIndex = 10;
  props.action = 9;
  props.rowHeight = 20;
  props.partialTrailingRow = true;
  list(frame, Rect{0, 0, 480, 118}, props);  // five rows plus an 18px preview

  CHECK_EQ(interactions.count(), 5u);
  CHECK(!draw.measuredForbiddenLabel);
  CHECK(!draw.drewForbiddenLabel);
}

// rowProvider resolves rows on demand into list()'s scratch slot: no ListItem
// array exists at all, only the viewport's rows are ever requested, and
// absolute indexing/interactions match the full-array form. The provider may
// reuse one scratch buffer per call — each row is consumed before the next
// provider call.
void testListRowProvider() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  struct ProviderState {
    char scratch[16];
    int calls = 0;
    uint16_t minIndex = 0xFFFF;
    uint16_t maxIndex = 0;
  } state;

  ListProps props;
  props.rowProvider = [](void* ctx, uint16_t index, ListItem& item) {
    auto* s = static_cast<ProviderState*>(ctx);
    ++s->calls;
    if (index < s->minIndex) s->minIndex = index;
    if (index > s->maxIndex) s->maxIndex = index;
    std::snprintf(s->scratch, sizeof(s->scratch), "row%u", index);
    item.label = s->scratch;
    item.actionValue = static_cast<int16_t>(index);
  };
  props.rowProviderCtx = &state;
  props.count = 100;
  props.topIndex = 12;
  props.selectedIndex = 14;
  props.action = 9;
  props.rowHeight = 40;
  list(frame, Rect{0, 0, 480, 200}, props);  // fits 5 rows: absolute 12..16

  CHECK_EQ(interactions.count(), 5u);
  CHECK_EQ(interactions.data()[0].value, 12);
  CHECK_EQ(interactions.data()[4].value, 16);
  // Only the viewport's rows were materialized, one provider call each.
  CHECK_EQ(state.calls, 5);
  CHECK_EQ(state.minIndex, 12u);
  CHECK_EQ(state.maxIndex, 16u);

  // Tapping the third visible row resolves to absolute item 14.
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 100;
  tap.touchY = 90;
  ActionEvent event = interactions.route(tap);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 14);
}

void testListInlineSectionHeadingWindow() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  ListItem window[3]{};
  window[0].label = "Book A";
  window[0].sectionHeading = "Author A";
  window[0].actionValue = 10;
  window[1].label = "Book B";
  window[1].actionValue = 11;
  window[2].label = "Book C";
  window[2].sectionHeading = "Author C";
  window[2].actionValue = 12;

  ListNav nav;
  ListProps props;
  props.items = window;
  props.itemsWindowFirst = 10;
  props.itemsWindowCount = 3;
  props.count = 100;
  props.topIndex = 10;
  props.action = 9;
  props.rowHeight = 40;
  props.headerUnderline = false;
  props.nav = &nav;
  list(frame, Rect{0, 0, 480, 96}, props);  // 16px heading + two 40px rows

  CHECK_EQ(interactions.count(), 2u);
  CHECK_EQ(interactions.data()[0].value, 10);
  CHECK_EQ(interactions.data()[1].value, 11);
  CHECK_EQ(nav.drawnRows, 2);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 3u);  // heading + two books
}

// A tap on a section heading dispatches the heading action with its row's
// value; a tap on the row still activates the row. With a 60px touch minimum
// each 40px row's touch rect grows 10px up over its heading: the heading must
// still win there, and without the action that strip belongs to the row.
void testListSectionHeadingAction() {
  for (const bool withAction : {true, false}) {
    FakeDrawTarget draw;
    DeviceContext device = makeDevice();
    device.minTouchSize = 60;
    InputSnapshot input;
    InteractionBuffer<16> interactions;
    Frame<16> frame(draw, device, input, interactions);

    ListItem items[3]{};
    items[0].label = "Book A";
    items[0].sectionHeading = "Author A";
    items[0].actionValue = 0;
    items[1].label = "Book B";
    items[1].actionValue = 1;
    items[2].label = "Book C";
    items[2].sectionHeading = "Author C";
    items[2].actionValue = 2;

    ListProps props;
    props.items = items;
    props.count = 3;
    props.action = 9;
    props.sectionHeadingAction = withAction ? 7 : NO_ACTION;
    props.rowHeight = 40;
    props.rowGap = 0;
    props.sectionGap = 16;
    props.headerUnderline = false;
    // Heading A 0..16, A 16..56, B 56..96, gap 96..112, heading C 112..128,
    // C 128..168.
    list(frame, Rect{0, 0, 480, 200}, props);
    CHECK_EQ(interactions.count(), withAction ? 5u : 3u);

    const auto tapAt = [&interactions](const int16_t y) {
      InputSnapshot tap;
      tap.touchReleased = true;
      tap.touchX = 100;
      tap.touchY = y;
      return interactions.route(tap);
    };
    const ActionId headingStrip = withAction ? 7 : 9;  // y 6..16: row A's grown rect
    ActionEvent event = tapAt(12);
    CHECK_EQ(event.action, headingStrip);
    CHECK_EQ(event.value, 0);
    if (withAction) {
      event = tapAt(2);
      CHECK_EQ(event.action, 7);
    }
    event = tapAt(30);
    CHECK_EQ(event.action, 9);
    CHECK_EQ(event.value, 0);
    event = tapAt(120);
    if (withAction) {
      CHECK_EQ(event.action, 7);
      CHECK_EQ(event.value, 2);
    }
    event = tapAt(150);
    CHECK_EQ(event.action, 9);
    CHECK_EQ(event.value, 2);
  }
}

// A subheading is drawn under its heading, or alone after half a section gap.
// It takes no taps (the heading's tap band stops above it), and the content
// height the layout reports matches where the rows were drawn.
void testListSectionSubheading() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  device.minTouchSize = 40;  // rows keep their own 40px touch rects
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  ListItem items[3]{};
  items[0].label = "Book A";
  items[0].sectionHeading = "Author";
  items[0].actionValue = 0;
  items[1].label = "Book B";
  items[1].actionValue = 1;
  items[2].label = "Book C";
  items[2].actionValue = 2;

  ListProps props;
  const char *const subheadings[3] = {"Series: X", "Series: Y", ""};
  props.items = items;
  props.sectionSubheadings = subheadings;
  props.count = 3;
  props.action = 9;
  props.sectionHeadingAction = 7;
  props.rowHeight = 40;
  props.rowGap = 0;
  props.sectionGap = 16;
  props.headerUnderline = false;
  props.scrollIndicator = false;
  // Heading 0..16, subheading X 16..28, A 28..68, half gap 68..76,
  // subheading Y 76..88, B 88..128, C 128..168.
  const Rect rect{0, 0, 480, 400};
  list(frame, rect, props);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 6u);
  CHECK_EQ(listContentHeight(draw, nullptr, rect, props), 168);

  const auto tapAt = [&interactions](const int16_t y) {
    InputSnapshot tap;
    tap.touchReleased = true;
    tap.touchX = 100;
    tap.touchY = y;
    return interactions.route(tap);
  };
  ActionEvent event = tapAt(8);
  CHECK_EQ(event.action, 7);
  CHECK_EQ(event.value, 0);
  event = tapAt(22);  // series X: nothing
  CHECK_EQ(event.action, NO_ACTION);
  event = tapAt(40);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 0);
  event = tapAt(82);  // series Y: nothing
  CHECK_EQ(event.action, NO_ACTION);
  event = tapAt(100);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 1);
  event = tapAt(150);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 2);

  // A larger minimum touch size grows each row 10px up and down; the growth
  // must not reach up over a subheading.
  device.minTouchSize = 60;
  InteractionBuffer<16> grown;
  Frame<16> grownFrame(draw, device, input, grown);
  list(grownFrame, rect, props);
  const auto tapGrown = [&grown](const int16_t y) {
    InputSnapshot tap;
    tap.touchReleased = true;
    tap.touchX = 100;
    tap.touchY = y;
    return grown.route(tap);
  };
  event = tapGrown(22);  // series X, inside A's grown rect
  CHECK_EQ(event.action, NO_ACTION);
  event = tapGrown(84);  // series Y, inside B's grown rect
  CHECK_EQ(event.action, NO_ACTION);
  event = tapGrown(30);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 0);

  // A virtual window: the subheadings array is parallel to the supplied
  // items, so subheadings[k] belongs to absolute row itemsWindowFirst + k.
  // Rows 1 and 2 of a longer list: series Y 0..12, B 12..52, C 52..92.
  FakeDrawTarget windowDraw;
  InteractionBuffer<16> windowed;
  device.minTouchSize = 40;
  Frame<16> windowFrame(windowDraw, device, input, windowed);
  ListProps window = props;
  window.items = items + 1;
  window.sectionSubheadings = subheadings + 1;
  window.itemsWindowFirst = 1;
  window.itemsWindowCount = 2;
  window.count = 100;  // so the top is not clamped back to row 0
  window.topIndex = 1;
  list(windowFrame, rect, window);
  CHECK_EQ(windowDraw.countKind(FakeDrawTarget::Op::Text), 3u);
  InputSnapshot windowTap;
  windowTap.touchReleased = true;
  windowTap.touchX = 100;
  windowTap.touchY = 6;  // series Y: nothing
  CHECK_EQ(windowed.route(windowTap).action, NO_ACTION);
  windowTap.touchY = 30;
  event = windowed.route(windowTap);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 1);
  windowTap.touchY = 70;
  event = windowed.route(windowTap);
  CHECK_EQ(event.action, 9);
  CHECK_EQ(event.value, 2);

  // A row provider ignores the array: no subheading is drawn.
  FakeDrawTarget providerDraw;
  InteractionBuffer<16> provided;
  Frame<16> providerFrame(providerDraw, device, input, provided);
  ListProps viaProvider = props;
  viaProvider.items = nullptr;
  viaProvider.rowProviderCtx = items;
  viaProvider.rowProvider = [](void *ctx, const uint16_t index, ListItem &item) {
    item = static_cast<const ListItem *>(ctx)[index];
  };
  list(providerFrame, rect, viaProvider);
  CHECK_EQ(providerDraw.countKind(FakeDrawTarget::Op::Text), 4u);
}

void testListInlineSectionHeadingDoesNotOrphan() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  ListItem item{};
  item.label = "Book";
  item.sectionHeading = "Author";
  item.actionValue = 4;

  ListNav nav;
  ListProps props;
  props.items = &item;
  props.count = 1;
  props.action = 9;
  props.rowHeight = 40;
  props.nav = &nav;
  list(frame, Rect{0, 0, 480, 55}, props);  // heading + row need 56px

  CHECK_EQ(interactions.count(), 0u);
  CHECK_EQ(nav.drawnRows, 0);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 0u);
}

// A refresh can be in flight while input advances the logical selection. The
// old frame must report against its own selection and retain the new request.
void testListDeferredInput() {
  ListNav nav;
  ListProps props;
  const Rect body{0, 0, 160, 60};
  nav.syncToProps(body, 20, 0, 100, props);
  nav.onListRendered(0, 3, true);
  CHECK_EQ(nav.inputPageRows(), 3);
  for (int i = 0; i < 6; ++i)
    nav.requestSelection(nav.selected.load() + 1);
  CHECK_EQ(nav.selected.load(), 6); // Confirm sees all six presses immediately
  CHECK_EQ(nav.top, 0);            // input never mutates the render viewport
  nav.syncToProps(body, 20, 0, 100, props);
  CHECK_EQ(props.selectedIndex, 6);
  CHECK_EQ(props.topIndex, 4);
  nav.requestSelection(8);         // arrives while the frame for 6 is drawing
  nav.onListRendered(4, 3, true);
  CHECK(!nav.consumeRebuildNeeded());
  CHECK(nav.followOnBuild.load());
  nav.syncToProps(body, 20, 0, 100, props);
  CHECK_EQ(props.selectedIndex, 8);
  CHECK_EQ(props.topIndex, 6);
  nav.onListRendered(6, 3, true);

  nav.requestScroll(3);
  nav.requestScroll(3);
  CHECK_EQ(nav.top, 6);
  nav.syncToProps(body, 20, 0, 100, props);
  CHECK_EQ(nav.top, 12);
  CHECK_EQ(nav.selected.load(), 8); // scrolling does not move selection
  CHECK(!nav.followPending);
  nav.requestScroll(30);
  nav.requestSelection(1);         // following supersedes queued scrolling
  nav.syncToProps(body, 20, 0, 100, props);
  CHECK_EQ(nav.top, 1);
  nav.requestScroll(-1000);
  nav.syncToProps(body, 20, 0, 100, props);
  CHECK_EQ(nav.top, 0);

  // A tab's ring index stays input-owned; layout follows its row index.
  nav.requestSelection(7);
  nav.syncToProps(body, 20, 0, 100, props, 1);
  CHECK_EQ(props.selectedIndex, 6);
  nav.onListRendered(props.topIndex, 2, false);
  CHECK(nav.consumeRebuildNeeded());
  CHECK_EQ(nav.top, 5);
  nav.requestSelection(0);
  nav.syncToProps(body, 20, 0, 100, props, 1);
  CHECK_EQ(props.selectedIndex, -1);
  CHECK_EQ(props.topIndex, 0);
  nav.requestSelection(10);
  nav.syncToProps(body, 20, 0, 2, props, 1);
  CHECK_EQ(props.selectedIndex, 1);
  CHECK_EQ(nav.selected.load(), 2); // stale ring selection clamps to the last row
}

void testListConcurrentScrollRequests() {
  ListNav nav;
  ListProps props;
  const Rect body{0, 0, 160, 20};
  nav.syncToProps(body, 20, 0, 30000, props);
  nav.onListRendered(0, 1, true);
  std::atomic<bool> done{false};
  std::thread input([&] {
    for (int i = 0; i < 10000; ++i) {
      nav.requestScroll(1);
      (void)nav.inputPageRows();
    }
    done.store(true);
  });
  do {
    nav.syncToProps(body, 20, 0, 30000, props);
    nav.onListRendered(props.topIndex, 1, false);
  } while (!done.load());
  input.join();
  nav.syncToProps(body, 20, 0, 30000, props);
  CHECK_EQ(nav.top, 10000);
}

void testListMeasuredHeadersAndUnsupportedPreview() {
  FakeDrawTarget draw;
  const DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> hits;
  Frame<16> frame(draw, device, input, hits);
  ListItem items[3]{};
  items[0].label = "Section";
  items[0].isHeader = true;
  items[1].label = "One";
  items[2].label = "Two";
  ListProps props;
  props.items = items;
  props.count = 3;
  props.action = 4;
  props.rowHeight = 20;
  ListNav nav;
  nav.reset(1);
  nav.syncToProps(Rect{0, 0, 160, 56}, 20, 0, 3, props);
  list(frame, Rect{0, 0, 160, 56}, props);
  CHECK_EQ(nav.drawnRows, 3); // 16px header + two 20px rows exceeds the estimate
  CHECK_EQ(hits.count(), 2u);
  CHECK(!nav.consumeRebuildNeeded());

  hits.clear();
  draw.opCount = 0;
  props.nav = nullptr;
  props.items = items + 1;
  props.count = 2;
  props.partialTrailingRow = true;
  list(frame, Rect{0, 0, 160, 39}, props);
  CHECK_EQ(hits.count(), 1u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 1u);
}

class ListPreviewDrawTarget : public FakeDrawTarget {
 public:
  Rect clip{0, 0, 32767, 32767};
  Rect labelRect{};
  Rect labelClip{};
  uint8_t labelMaxLines = 0;
  int valuesDrawn = 0;
  Rect clipRect() const override { return clip; }
  bool setClipRect(Rect rect) override { clip = rect; return true; }
  void text(Rect rect, const char* value, TextStyle style) override {
    FakeDrawTarget::text(rect, value, style);
    if (std::strcmp(value, ".epub") == 0) {
      ++valuesDrawn;
    } else {
      labelRect = rect;
      labelClip = clip;
      labelMaxLines = style.maxLines;
    }
  }
};

// A new letter group must not suppress the preview. Its heading alone can
// signal more content; decorative padding does not count as visible content.
void testListSectionHeadingPreview() {
  class LibraryDrawTarget : public ListPreviewDrawTarget {
   public:
    Rect headingRect{};
    Rect headingClip{};
    int16_t lineHeight(FontId font) const override { return font == 1 ? 29 : 24; }
    void text(Rect rect, const char* value, TextStyle style) override {
      ListPreviewDrawTarget::text(rect, value, style);
      if (std::strcmp(value, "M") == 0) {
        headingRect = rect;
        headingClip = clip;
      }
    }
  };
  for (const int height : {99, 100, 133, 134, 177, 178}) {
    LibraryDrawTarget draw;
    DeviceContext device = makeDevice();
    InputSnapshot input;
    InteractionBuffer<16> hits;
    Frame<16> frame(draw, device, input, hits);
    ListItem items[2]{};
    items[0].label = "Book";
    items[0].subtitle = "Author";
    items[1].label = "Next book";
    items[1].subtitle = "Next author";
    items[1].sectionHeading = "M";
    items[1].actionValue = 1;
    ListProps props;
    props.items = items;
    props.count = 2;
    props.action = 4;
    props.labelText.font = 1;
    props.rowHeight = 44;
    props.rowPaddingY = 4;
    props.rowGap = 6;
    props.sectionGap = 16;
    props.headerUnderline = false;
    props.scrollIndicator = false;
    props.partialTrailingRow = true;
    props.partialTrailingMinHeight = 17;
    ListNav nav;
    nav.reset();
    const Rect body{0, 155, 480, static_cast<int16_t>(height)};
    nav.syncToProps(body, props.rowHeight, props.rowGap, props.count, props);
    list(frame, body, props);
    // First book = 61px, gap = 6px, section = 16 + 28 + 6px.
    // Second book starts at 117px and is complete at 178px.
    CHECK_EQ(nav.drawnRows, height < 178 ? 1 : 2);
    CHECK_EQ(hits.count(), height < 100 ? 1u : 2u);  // a drawn preview takes taps
    CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), height < 100 ? 2u : 5u);
    if (height >= 100 && height < 178) {
      CHECK_EQ(draw.headingRect.y, body.y + 83);
      CHECK_EQ(draw.headingClip.bottom(), body.bottom());
      CHECK(draw.headingClip.bottom() - draw.headingRect.y >= 17);
    }
    CHECK_EQ(draw.clip.height, 32767); // preview restores the caller's clip
  }
}

// Exercise Screen's public path: resolving navigation and rendering separately
// must not let the generic two-line control token inflate single-line lists.
void testScreenListContentSizing() {
  class FontDrawTarget : public ListPreviewDrawTarget {
   public:
    int16_t lineHeight(FontId font) const override { return font == FONT_SLOT_BODY ? 29 : 24; }
  };
  for (const bool touch : {false, true}) {
    FontDrawTarget draw;
    DeviceContext device = makeDevice(200, 220);
    device.hasTouch = touch;
    InputSnapshot input;
    InteractionBuffer<16> hits;
    Frame<16> frame(draw, device, input, hits);
    const ThemeTokens theme = themeTokensForLineHeight(29);
    CHECK_EQ(theme.rowHeight, 66); // unrelated controls keep their sizing
    Screen<16> screen(frame, theme);
    ListItem items[10]{};
    for (int i = 0; i < 10; ++i) {
      items[i].label = "Font family";
      items[i].actionValue = static_cast<int16_t>(i);
    }
    ListProps props;
    props.items = items;
    props.count = 10;
    props.action = 4;
    props.labelText = theme.smallText;
    props.labelText.maxLines = 2;
    props.scrollIndicator = false;
    props.partialTrailingRow = true;
    ListNav nav;
    screen.syncListViewport(nav, props, props.count, 1);
    CHECK_EQ(props.rowHeight, touch ? 56 : 32);
    CHECK_EQ(props.rowPaddingY, touch ? 8 : 4);
    CHECK_EQ(props.rowGap, touch ? 6 : 0);
    CHECK_EQ(nav.visibleRows, touch ? 3 : 6);
    screen.list(props);
    CHECK_EQ(nav.drawnRows, touch ? 3 : 6);
    CHECK_EQ(hits.count(), touch ? 4u : 6u);  // touch: three rows and the preview
    CHECK_EQ(hits.data()[0].rect.height, props.rowHeight);
    // A swipe starts at the first not-fully-visible item, using the same
    // resolved policy on the next frame (including the tab selection offset).
    const int next = nav.inputPageRows();
    nav.requestScroll(next);
    screen.syncListViewport(nav, props, props.count, 1);
    // Near the tail, navigation may overlap to fill the page, but cannot
    // advance past the previewed item.
    CHECK(props.topIndex <= next);
    InteractionBuffer<16> nextHits;
    Frame<16> nextFrame(draw, device, input, nextHits);
    Screen<16> nextScreen(nextFrame, theme);
    nextScreen.list(props);
    bool nextSelectable = false;
    for (size_t i = 0; i < nextHits.count(); ++i)
      nextSelectable |= nextHits.data()[i].value == next;
    CHECK(nextSelectable);

    ListProps books;
    books.labelText = theme.bodyText;
    books.labelText.maxLines = 1;
    books = screen.resolveListProps(books);
    ListItem book;
    book.label = "Book";
    book.subtitle = "Author";
    CHECK_EQ(measureListRow(draw, nullptr, 200, books, book).height, touch ? 69 : 61);
    books.rowHeight = 80; // explicit minimum remains supported
    CHECK_EQ(screen.resolveListProps(books).rowHeight, 80);
    // Wrapping grows only the row that needs it, using the smaller font.
    ListItem wrapped;
    wrapped.label = "A font family name that wraps onto two lines";
    CHECK_EQ(measureListRow(draw, nullptr, 160, props, wrapped).height, touch ? 64 : 56);
  }
}

// Crosspoint supplies its non-touch theme row height through the shared
// minimum. Small fonts must not shrink those rows back to content-only size.
void testScreenListThemeMinimum() {
  class FontDrawTarget : public FakeDrawTarget {
   public:
    int16_t lineHeight(FontId) const override { return 24; }
  };
  for (const int minimum : {40, 42}) {
    FontDrawTarget draw;
    DeviceContext device = makeDevice(200, 210);
    device.hasTouch = false;
    InputSnapshot input;
    InteractionBuffer<16> hits;
    Frame<16> frame(draw, device, input, hits);
    ThemeTokens theme;
    theme.listMinRowHeight = static_cast<int16_t>(minimum);
    Screen<16> screen(frame, theme);
    ListItem items[8]{};
    for (int i = 0; i < 8; ++i) {
      items[i].label = "Font family";
      items[i].actionValue = static_cast<int16_t>(i);
    }
    ListProps props;
    props.items = items;
    props.count = 8;
    props.action = 4;
    props.partialTrailingRow = true;
    props.labelText.maxLines = 2;
    ListNav nav;
    screen.syncListViewport(nav, props, props.count);
    CHECK_EQ(props.rowHeight, minimum);
    CHECK_EQ(nav.visibleRows, 5);
    screen.list(props);
    CHECK_EQ(nav.drawnRows, 5);
    CHECK_EQ(hits.count(), 5u);
    CHECK_EQ(hits.data()[0].rect.height, minimum);
    ListItem wrapped;
    wrapped.label = "A font family name that wraps onto two lines";
    CHECK_EQ(measureListRow(draw, nullptr, 160, props, wrapped).height, 56);
  }
}

void testListMixedFontTouchDensity() {
  class LibraryDrawTarget : public FakeDrawTarget {
   public:
    int16_t lineHeight(FontId font) const override { return font == 1 ? 28 : 20; }
  } draw;
  const ThemeTokens theme = themeTokensForLineHeight(28);
  CHECK_EQ(theme.rowHeight, 64);
  CHECK_EQ(theme.minTouchSize, 44);
  const Rect body{0, 0, 480, 472};
  ListItem items[10]{};
  for (int i = 0; i < 10; ++i) {
    items[i].label = "Book title";
    items[i].subtitle = "Author";
    items[i].actionValue = static_cast<int16_t>(i);
  }
  items[0].sectionHeading = "B"; // Title-tab alphabetical group heading
  ListProps props;
  props.items = items;
  props.itemsWindowCount = 10;
  props.count = 100;
  props.action = 4;
  props.labelText = theme.bodyText;
  props.subtitleText = theme.smallText;
  props.rowPaddingY = 4;
  props.rowHeight = theme.minTouchSize;
  props.rowGap = 0;
  props.scrollIndicator = false;
  ListNav nav;
  nav.reset(7);
  nav.syncToProps(body, props.rowHeight, 0, props.count, props);
  CHECK_EQ(nav.visibleRows, 10); // enough data for every potentially fitting row
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> hits;
  Frame<16> frame(draw, device, input, hits);
  list(frame, body, props);
  CHECK_EQ(nav.drawnRows, 8); // 24px heading + 8 * 56px; generic 64px rows fit only 7
  CHECK_EQ(hits.count(), 8u);
  CHECK_EQ(hits.data()[7].value, 7);
  CHECK_EQ(hits.data()[7].rect.bottom(), body.bottom());
  CHECK(!nav.consumeRebuildNeeded());
}

void testListExactFitAndPreviewGeometry() {
  for (int height : {99, 100}) {
    ListPreviewDrawTarget draw;
    const DeviceContext device = makeDevice();
    InputSnapshot input;
    InteractionBuffer<16> interactions;
    Frame<16> frame(draw, device, input, interactions);
    ListItem items[5]{};
    for (int i = 0; i < 5; ++i) {
      items[i].label = "A filename that needs two lines";
      items[i].value = ".epub";
      items[i].actionValue = i;
    }
    ListNav nav;
    ListProps props;
    props.items = items;
    props.count = 5;
    props.action = 4;
    props.rowHeight = 20;
    props.rowPaddingY = 4;
    props.rowGap = 2;
    props.labelText.maxLines = 2;
    props.balanceWrappedLabelWithValue = false;
    props.scrollIndicator = false;
    props.partialTrailingRow = true;
    const Rect body{0, 0, 160, static_cast<int16_t>(height)};
    nav.syncToProps(body, 20, 2, 5, props);
    list(frame, body, props);
    CHECK_EQ(nav.drawnRows, height == 100 ? 3 : 2);
    CHECK_EQ(interactions.count(), 3u);  // the preview takes taps
    CHECK_EQ(draw.valuesDrawn, 3); // extension also exists in the preview
    CHECK_EQ(draw.labelMaxLines, 2);
    CHECK_EQ(draw.labelRect.width, 104); // same slot after the extension
    CHECK_EQ(draw.labelRect.y, 68);
    CHECK_EQ(draw.labelRect.height, 32); // never recentered into leftover space
    CHECK_EQ(draw.labelClip.height, height == 100 ? 32767 : 99);
    CHECK_EQ(draw.clip.height, 32767); // restored for the footer
    if (height == 99)
      CHECK_EQ(interactions.data()[1].rect.bottom(), 66); // no hit expansion into preview
    if (height == 99) {
      // The same deferred swipe API used by Library must start the next page
      // with the previously previewed item, now fully visible and selectable.
      CHECK_EQ(nav.inputPageRows(), 2);
      nav.requestScroll(nav.inputPageRows());
      nav.syncToProps(body, 20, 2, 5, props);
      CHECK_EQ(props.topIndex, 2);
      InteractionBuffer<16> nextHits;
      Frame<16> nextFrame(draw, device, input, nextHits);
      list(nextFrame, body, props);
      CHECK_EQ(nextHits.data()[0].value, 2);
      CHECK_EQ(nextHits.data()[0].rect.y, body.y);
      CHECK_EQ(nextHits.data()[0].rect.height, 32);
    }
  }

  ListPreviewDrawTarget draw;
  ListProps props;
  props.rowHeight = 20;
  props.rowPaddingY = 4;
  props.labelText.maxLines = 3;
  ListItem item;
  item.label = "12345678901234567890123456789012345678901";
  item.value = "x";
  // The balanced cap is 110px; without it the 168px slot would use two lines.
  const ListRowLayout measured = measureListRow(draw, nullptr, 200, props, item);
  CHECK_EQ(measured.labelWidth, 110);
  CHECK_EQ(measured.labelLines, 3);
  CHECK_EQ(measured.height, 44);
}

// A preview must be a pixel-for-pixel crop of the full row, in either text
// direction and every panel orientation, without touching footer pixels.
void testListPreviewPixels() {
  constexpr int W = 160, H = 160, WB = W / 8;
  for (const auto orientation : {Orientation::Portrait, Orientation::PortraitInverted,
                                 Orientation::LandscapeClockwise, Orientation::LandscapeCounterClockwise}) {
    for (const bool rtl : {false, true}) {
      uint8_t full[WB * H], cropped[WB * H], mask[WB * H];
      std::memset(full, 0xff, sizeof(full));
      std::memset(cropped, 0xff, sizeof(cropped));
      std::memset(mask, 0xff, sizeof(mask));
      DisplayTarget fullTarget(full, W, H, WB, orientation);
      DisplayTarget cropTarget(cropped, W, H, WB, orientation);
      DisplayTarget maskTarget(mask, W, H, WB, orientation);
      const DeviceContext device = makeDevice();
      InputSnapshot input;
      InteractionBuffer<16> fullHits, cropHits;
      Frame<16> fullFrame(fullTarget, device, input, fullHits);
      Frame<16> cropFrame(cropTarget, device, input, cropHits);
      ListItem items[3]{};
      for (auto& item : items) { item.label = "Book"; item.value = ".epub"; }
      ListProps props;
      props.items = items;
      props.count = 3;
      props.action = 2;
      props.rowHeight = 40;
      props.scrollIndicator = false;
      props.partialTrailingRow = true;
      props.rtl = rtl;
      list(fullFrame, Rect{0, 0, W, 120}, props);
      list(cropFrame, Rect{0, 0, W, 103}, props);
      maskTarget.fill(Rect{0, 0, W, 103}, Paint::solid(Color::Black));
      CHECK_EQ(fullHits.count(), 3u);
      // The preview takes taps on its visible 23px only, and no button input.
      CHECK_EQ(cropHits.count(), 3u);
      CHECK_EQ(cropHits.data()[2].rect.y, 80);
      CHECK_EQ(cropHits.data()[2].rect.height, 23);
      CHECK_EQ(cropHits.data()[2].inputMask, static_cast<uint16_t>(InputTouch));
      for (size_t i = 0; i < sizeof(full); ++i)
        CHECK_EQ(cropped[i], static_cast<uint8_t>(full[i] | mask[i]));
      CHECK_EQ(cropTarget.clipRect().height, 32767);
    }
  }
}

void testListNavLayoutFeedback() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<32> interactions;
  Frame<32> frame(draw, device, input, interactions);

  ListItem items[20]{};
  for (int i = 0; i < 20; ++i) {
    items[i].label = "x";
    items[i].actionValue = static_cast<int16_t>(i);
    items[i].enabled = true;
  }

  // list() reports its layout through props.nav (wired by syncToProps).
  ListNav nav;
  nav.reset(12);
  ListProps props;
  props.items = items;
  props.count = 20;
  props.action = 7;
  props.rowHeight = 40;
  const Rect body{0, 0, 480, 200}; // fits 5 fixed-height rows
  nav.syncToProps(body, 40, 0, 20, props);
  CHECK(props.nav == &nav);
  CHECK_EQ(nav.visibleRows, 5);
  CHECK_EQ(nav.top, 8); // follow-on-build pulled the viewport to 12
  CHECK(nav.followPending);
  list(frame, body, props);
  CHECK_EQ(nav.drawnRows, 5);
  CHECK(!nav.followPending); // selection drew; follow confirmed
  CHECK(!nav.rebuildNeeded);

  // Clipped selection: variable-height rows fit only 3 of the estimated 5,
  // ending short of the selection. The nav advances the viewport minimally
  // and requests a rebuild; the next pass that draws the selection settles.
  nav.follow(20);
  nav.onListRendered(8, 3, /*selectedDrawn=*/false); // drew [8,10], 12 clipped
  CHECK_EQ(nav.top, 10);                             // 12 - 3 + 1
  CHECK(nav.consumeRebuildNeeded());
  CHECK(!nav.rebuildNeeded);
  nav.onListRendered(10, 3, /*selectedDrawn=*/true); // rebuilt: [10,12]
  CHECK(!nav.followPending);
  CHECK(!nav.rebuildNeeded);

  // Swipe scrolling may leave the selection off-screen by design; layout
  // feedback must not yank the viewport back.
  nav.scrollBy(5, 20);
  nav.onListRendered(15, 3, /*selectedDrawn=*/false);
  CHECK(!nav.rebuildNeeded);
  CHECK_EQ(nav.top, 15);

  // pageRows() prefers the measured page size over the estimate.
  CHECK_EQ(nav.pageRows(), 3);

  // Tail of the list: navigating to the last item when wrapped rows mean the
  // count - visibleRows viewport can't reach it. follow() clamps to the
  // fixed-height maxTop (15 of 20 with 5 estimated rows), only 4 rows fit, so
  // the selection (19) is clipped; the feedback pass must advance past the
  // old clamp (scrollBy's clamp uses the measured page size) and land it.
  ListNav tail;
  tail.reset(19);
  ListProps tailProps;
  tailProps.items = items;
  tailProps.count = 20;
  tailProps.rowHeight = 40;
  tail.syncToProps(body, 40, 0, 20, tailProps); // follow-on-build
  CHECK_EQ(tail.top, 15);                       // fixed-height clamp
  tail.onListRendered(15, 4, /*selectedDrawn=*/false); // only [15,18] fit
  CHECK(tail.consumeRebuildNeeded());
  CHECK_EQ(tail.top, 16); // 19 - 4 + 1
  tail.syncToProps(body, 40, 0, 20, tailProps); // rebuild pass re-syncs
  CHECK_EQ(tail.top, 16); // measured clamp (20 - 4) keeps the advance
  tail.onListRendered(16, 4, /*selectedDrawn=*/true); // [16,19] draws it
  CHECK(!tail.followPending);
  CHECK(!tail.rebuildNeeded);
}

// End-to-end tail-clip regression through the REAL list(): every label wraps
// to two lines (itemH 32 vs rowHeight 20), so only 6 of the 10 estimated rows
// fit. Following the last item must converge even though list()'s fixed-height
// top clamp (count - visible) sits below the top the selection needs; the
// clamp is skipped for nav-managed lists. Mirrors the on-device failure where
// the rebuild loop oscillated (advance -> clamp) and the last row never drew.
void testListNavConvergesThroughRealList() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;

  // 80 chars * charWidth 6 = 480px > the ~459px label band: wraps to 2 lines.
  static const char kLongLabel[] =
      "wrapping filename that is deliberately long enough to need a second "
      "display line";
  ListItem items[12]{};
  for (int i = 0; i < 12; ++i) {
    items[i].label = kLongLabel;
    items[i].actionValue = static_cast<int16_t>(i);
    items[i].enabled = true;
  }

  ListNav nav;
  nav.reset(11); // follow the last item on first build
  const Rect body{0, 0, 480, 200};
  bool selectedRegistered = false;
  int passes = 0;
  for (; passes < 8; ++passes) {
    InteractionBuffer<32> interactions;
    Frame<32> frame(draw, device, input, interactions);
    ListProps props;
    props.items = items;
    props.count = 12;
    props.action = 7;
    props.rowHeight = 20;
    props.labelText.maxLines = 2;
    nav.syncToProps(body, 20, 0, 12, props);
    list(frame, body, props);
    selectedRegistered = false;
    for (size_t k = 0; k < interactions.count(); ++k) {
      if (interactions.data()[k].value == 11)
        selectedRegistered = true;
    }
    if (!nav.consumeRebuildNeeded())
      break;
  }
  CHECK(selectedRegistered); // the last row actually drew and registered
  CHECK(!nav.followPending);
  CHECK(passes < 8); // converged instead of exhausting the rebuild budget
  CHECK_EQ(nav.pageRows(), 6);
}

// A list whose count fits the FIXED-HEIGHT row estimate can still be clipped
// once wrapped rows grow: 8 items with a 10-row estimate, but only 6 fit. The
// pre-fix list() called that "no overflow" and pinned top at 0, so the clipped
// tail was unreachable by swipe scrolling OR selection (the on-device File
// Transfer menu at Large UI scale). Layout feedback must let the nav scroll.
void testListNavScrollsClippedListWithinRowEstimate() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;

  static const char kLongLabel[] =
      "wrapping filename that is deliberately long enough to need a second "
      "display line";
  ListItem items[8]{};
  for (int i = 0; i < 8; ++i) {
    items[i].label = kLongLabel;
    items[i].actionValue = static_cast<int16_t>(i);
    items[i].enabled = true;
  }

  const Rect body{0, 0, 480, 200};
  CHECK_EQ(listVisibleRows(body, 20, 0), 10); // estimate exceeds the 8 items

  ListNav nav;
  nav.reset(0);

  // One build pass over `count` items, returning whether the given index
  // registered a hit rect. Each pass starts with an empty op log so the
  // scroll-indicator assertions below see only that pass.
  const auto buildCount = [&](const uint16_t count, const int16_t wantIndex) {
    draw.opCount = 0;
    InteractionBuffer<32> interactions;
    Frame<32> frame(draw, device, input, interactions);
    ListProps props;
    props.items = items;
    props.count = count;
    props.action = 7;
    props.rowHeight = 20;
    props.labelText.maxLines = 2;
    nav.syncToProps(body, 20, 0, count, props);
    list(frame, body, props);
    for (size_t k = 0; k < interactions.count(); ++k) {
      if (interactions.data()[k].value == wantIndex)
        return true;
    }
    return false;
  };
  const auto build = [&](const int16_t wantIndex) {
    return buildCount(8, wantIndex);
  };
  // The scroll track and its thumb are the only 3px-wide fills at the band's
  // right edge (scrollIndicatorWidth 3, no inset).
  const auto scrollFills = [&]() {
    int found = 0;
    for (size_t k = 0; k < draw.opCount; ++k) {
      const auto& op = draw.ops[k];
      if (op.kind == FakeDrawTarget::Op::Fill && op.rect.x == 477 &&
          op.rect.width == 3)
        ++found;
    }
    return found;
  };
  const auto hasFill = [&](const Rect want) {
    for (size_t k = 0; k < draw.opCount; ++k) {
      const auto& op = draw.ops[k];
      if (op.kind == FakeDrawTarget::Op::Fill && op.rect.x == want.x &&
          op.rect.y == want.y && op.rect.width == want.width &&
          op.rect.height == want.height)
        return true;
    }
    return false;
  };

  build(0);
  CHECK_EQ(nav.drawnRows, 6); // wrapped rows fit 6 of the estimated 10
  CHECK_EQ(nav.drawnCount, 8);
  CHECK_EQ(scrollFills(), 2); // current geometry draws the indicator on pass 1
  // Scroll feedback uses this layout, without a repaint just for the indicator.
  CHECK(!nav.consumeRebuildNeeded());
  build(0);
  CHECK(!nav.rebuildNeeded); // and does not ask again
  CHECK_EQ(scrollFills(), 2); // the rebuild paints the track and its thumb
  // Thumb sized by the MEASURED page (6 of 8), not the 10-row estimate: the
  // estimate would make drawListScrollIndicator() drop the indicator entirely.
  CHECK(hasFill(Rect{477, 0, 3, 150})); // 200 * 6 / 8, at top 0

  // Swipe scrolling reaches the clipped tail instead of snapping back to 0.
  CHECK(nav.scrollBy(nav.pageRows(), 8));
  CHECK_EQ(nav.top, 2); // 8 items - 6 measured rows
  CHECK(build(7));      // the last item draws and takes touches
  CHECK_EQ(nav.top, 2); // list() kept the scrolled viewport
  CHECK(hasFill(Rect{477, 50, 3, 150})); // thumb tracked the viewport

  // The measurement belongs to the row set it was taken on. A caller that
  // reloads its data keeps the same nav. Seven wrapped items still overflow;
  // the current six-row measurement shows the indicator immediately.
  buildCount(7, 0);
  CHECK_EQ(scrollFills(), 2);

  // Every clamp has to agree about that. scrollBy() pages by the estimate for
  // the new count too: if it kept the old measured page it would leave `top`
  // at a viewport list() refuses to draw, and a caller that already built its
  // virtual item window from that top renders nothing at all.
  nav.drawnRows = 6; // as measured on the 8-item list above
  nav.drawnCount = 8;
  nav.visibleRows = 10;
  nav.top = 2;
  CHECK(nav.scrollBy(0, 7)); // clamps to the estimate: 7 - 10 -> 0
  CHECK_EQ(nav.top, 0);
  CHECK_EQ(nav.pageRowsFor(7), 10); // estimate, not the stale 6
  CHECK_EQ(nav.pageRowsFor(8), 6);  // the count it was measured on

  // Selecting the last item converges too, from a viewport at the top.
  ListNav tail;
  tail.reset(7);
  nav = tail;
  int passes = 0;
  bool lastRegistered = false;
  for (; passes < 8; ++passes) {
    lastRegistered = build(7);
    if (!nav.consumeRebuildNeeded())
      break;
  }
  CHECK(lastRegistered);
  CHECK(!nav.followPending);
  CHECK(passes < 8);
}

// A nav list reserves the scroll strip even when it fits, so rows draw a few
// pixels short of the band edge. The touch rect must still cover that strip
// while no indicator sits in it: with a bezel inset the gap is wider than
// ensureMinTouchRect's edge snap, so the rows would otherwise stop short of
// the screen edge on exactly the recessed-panel devices.
void testListNavFittingListKeepsFullWidthTouchRects() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  ListItem items[2]{};
  for (int i = 0; i < 2; ++i) {
    items[i].label = "row";
    items[i].actionValue = static_cast<int16_t>(i);
    items[i].enabled = true;
  }

  ListNav nav;
  nav.reset(0);
  ListProps props;
  props.items = items;
  props.count = 2;
  props.action = 7;
  props.rowHeight = 40;
  props.scrollIndicatorInset = 7; // recessed panel: cut is 12, past the snap
  const Rect body{0, 0, 480, 200};
  nav.syncToProps(body, 40, 0, 2, props);
  list(frame, body, props);

  // Both rows fit, so no indicator is drawn and the strip is empty screen.
  CHECK_EQ(nav.drawnRows, 2);
  CHECK_EQ(interactions.count(), 2u);
  for (size_t k = 0; k < interactions.count(); ++k) {
    const Rect hit = interactions.data()[k].rect;
    CHECK_EQ(hit.x, 0);
    CHECK_EQ(hit.right(), 480); // reaches the band edge, strip included
  }
  // The row itself still stops short of the strip it reserved.
  bool drewNarrowRow = false;
  for (size_t k = 0; k < draw.opCount; ++k) {
    const auto& op = draw.ops[k];
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.height == 40 &&
        op.rect.width == 468)
      drewNarrowRow = true;
  }
  CHECK(drewNarrowRow);
}

void testListCanUseFullTitleWidthWithShortValue() {
  ListItem item{};
  item.label = "This filename is deliberately long enough to require a two-line wrapped title";
  item.value = ".epub";

  ListProps props;
  props.items = &item;
  props.count = 1;
  props.rowHeight = 48;
  props.labelText.maxLines = 2;

  FakeDrawTarget balancedDraw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> balancedInteractions;
  Frame<4> balancedFrame(balancedDraw, device, input, balancedInteractions);
  list(balancedFrame, Rect{0, 0, 480, 48}, props);

  // Fill, value, then label. The default balanced layout limits a wrapping
  // title to 60% of the row's text band.
  CHECK_EQ(balancedDraw.ops[2].rect.width, 278);

  props.balanceWrappedLabelWithValue = false;
  FakeDrawTarget fullWidthDraw;
  InteractionBuffer<4> fullWidthInteractions;
  Frame<4> fullWidthFrame(fullWidthDraw, device, input, fullWidthInteractions);
  list(fullWidthFrame, Rect{0, 0, 480, 48}, props);

  // Only the extension and its normal gap are reserved, so the title can use
  // the remaining width before the value.
  CHECK_EQ(fullWidthDraw.ops[2].rect.width, 424);
}

// A value too long for the row is the side that gives way: the label keeps its
// own width, or half the row when it is long too.
void testListLongValueGivesWayToLabel() {
  ListItem item{};
  item.label = "Username";
  item.value = "a-very-long-user-name-that-cannot-fit-beside-its-label@a-long-mail-host.example.com";

  ListProps props;
  props.items = &item;
  props.count = 1;
  props.rowHeight = 48;
  props.labelText.maxLines = 2;

  DeviceContext device = makeDevice();
  InputSnapshot input;
  FakeDrawTarget draw;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);
  list(frame, Rect{0, 0, 480, 48}, props);

  // Fill, value, then label. The label has its full single-line width and the
  // value has the rest of the 464px band, less the gap.
  const int16_t labelW = draw.measureText(0, item.label, props.labelText).width;
  CHECK_EQ(draw.ops[2].rect.width, labelW);
  CHECK_EQ(draw.ops[1].rect.width, 464 - 10 - labelW);
  CHECK_EQ(draw.ops[1].rect.right(), 472);

  // A long label and a long value share the band half and half.
  item.label = "A label that is also far too long to fit beside the value on one line";
  FakeDrawTarget bothLongDraw;
  InteractionBuffer<4> bothLongInteractions;
  Frame<4> bothLongFrame(bothLongDraw, device, input, bothLongInteractions);
  list(bothLongFrame, Rect{0, 0, 480, 48}, props);
  CHECK_EQ(bothLongDraw.ops[1].rect.width, 464 - 10 - 232);
  CHECK_EQ(bothLongDraw.ops[2].rect.width, 232);
}

// RTL mirrors list()'s row layout: icon and label move to the trailing
// (right) edge, value/toggle move to the leading (left) edge. Verifies both
// halves of the swap against the same single-row fixture in one pass.
void testListRtlMirrorsIconAndValueSides() {
  static const uint8_t iconBits[4] = {0, 0, 0, 0};
  BitmapRef icon{iconBits, 16, 16, BitmapFormat::BW1, false};

  ListItem item{};
  item.label = "Setting";
  item.value = "On";
  item.icon = icon;

  ListProps props;
  props.items = &item;
  props.count = 1;
  props.rowHeight = 40;
  props.valueInset = 4;
  props.sidePadding = 0;  // zero out the default 8px inset so row math below is exact

  DeviceContext device = makeDevice();
  InputSnapshot input;

  FakeDrawTarget ltrDraw;
  InteractionBuffer<4> ltrInteractions;
  Frame<4> ltrFrame(ltrDraw, device, input, ltrInteractions);
  list(ltrFrame, Rect{0, 0, 480, 40}, props);

  props.rtl = true;
  FakeDrawTarget rtlDraw;
  InteractionBuffer<4> rtlInteractions;
  Frame<4> rtlFrame(rtlDraw, device, input, rtlInteractions);
  list(rtlFrame, Rect{0, 0, 480, 40}, props);

  // Icon: LTR hugs the row's left edge; RTL hugs the right edge.
  size_t ltrIconIdx = 0, rtlIconIdx = 0;
  for (size_t i = 0; i < ltrDraw.opCount; ++i)
    if (ltrDraw.ops[i].kind == FakeDrawTarget::Op::Bitmap) ltrIconIdx = i;
  for (size_t i = 0; i < rtlDraw.opCount; ++i)
    if (rtlDraw.ops[i].kind == FakeDrawTarget::Op::Bitmap) rtlIconIdx = i;
  CHECK_EQ(ltrDraw.ops[ltrIconIdx].rect.x, 0);
  CHECK_EQ(rtlDraw.ops[rtlIconIdx].rect.x, 480 - 16);

  // Value text: list() draws the value slot before the label, so the FIRST
  // Text op is the value, not the last. LTR sits near the row's right edge;
  // RTL sits near the left, just past the icon-free band start
  // (band.x + valueInset).
  size_t ltrValueIdx = 0, rtlValueIdx = 0;
  for (size_t i = 0; i < ltrDraw.opCount; ++i) {
    if (ltrDraw.ops[i].kind == FakeDrawTarget::Op::Text) {
      ltrValueIdx = i;
      break;
    }
  }
  for (size_t i = 0; i < rtlDraw.opCount; ++i) {
    if (rtlDraw.ops[i].kind == FakeDrawTarget::Op::Text) {
      rtlValueIdx = i;
      break;
    }
  }
  CHECK(ltrDraw.ops[ltrValueIdx].rect.x > 400);  // right side in LTR
  CHECK_EQ(rtlDraw.ops[rtlValueIdx].rect.x, 4);  // band.x(0) + valueInset(4) in RTL
}

// Same swap, but for a toggle row instead of a value row: the switch itself
// (not just its knob) must relocate, since activateSelectedRow-style callers
// rely on the toggle's on-screen position matching its touch hit region.
void testListRtlMirrorsToggleSide() {
  ListItem item{};
  item.label = "Enabled";
  item.toggle = true;
  item.toggleChecked = true;

  ListProps props;
  props.items = &item;
  props.count = 1;
  props.rowHeight = 40;
  props.valueInset = 4;
  props.toggleWidth = 38;
  props.sidePadding = 0;  // zero out the default 8px inset so row math below is exact

  DeviceContext device = makeDevice();
  InputSnapshot input;

  FakeDrawTarget ltrDraw;
  InteractionBuffer<4> ltrInteractions;
  Frame<4> ltrFrame(ltrDraw, device, input, ltrInteractions);
  list(ltrFrame, Rect{0, 0, 480, 40}, props);

  props.rtl = true;
  FakeDrawTarget rtlDraw;
  InteractionBuffer<4> rtlInteractions;
  Frame<4> rtlFrame(rtlDraw, device, input, rtlInteractions);
  list(rtlFrame, Rect{0, 0, 480, 40}, props);

  // The toggle track is the first Fill after the row background fill.
  CHECK(ltrDraw.opCount >= 2);
  CHECK(rtlDraw.opCount >= 2);
  CHECK_EQ(ltrDraw.ops[1].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(rtlDraw.ops[1].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(ltrDraw.ops[1].rect.x, 480 - 38 - 4);  // right edge in LTR
  CHECK_EQ(rtlDraw.ops[1].rect.x, 4);             // left edge (band.x + valueInset) in RTL
}

// valueIcon occupies the value slot: right edge in LTR, left edge in RTL, the
// label is narrowed to leave it room, and a text value takes precedence.
void testListValueIconSlot() {
  static const uint8_t markBits[32] = {0};
  BitmapRef mark{markBits, 16, 16, BitmapFormat::Mask1, false};

  ListItem item{};
  item.label = "A long book title that would otherwise use the whole row width";
  item.valueIcon = &mark;

  ListProps props;
  props.items = &item;
  props.count = 1;
  props.rowHeight = 40;
  props.valueInset = 4;
  props.sidePadding = 0;

  DeviceContext device = makeDevice();
  InputSnapshot input;
  auto draw = [&](FakeDrawTarget& target) {
    InteractionBuffer<4> interactions;
    Frame<4> frame(target, device, input, interactions);
    list(frame, Rect{0, 0, 480, 40}, props);
  };
  auto first = [](const FakeDrawTarget& target, FakeDrawTarget::Op::Kind kind) -> const FakeDrawTarget::Op* {
    for (size_t i = 0; i < target.opCount; ++i)
      if (target.ops[i].kind == kind) return &target.ops[i];
    return nullptr;
  };

  FakeDrawTarget ltr;
  draw(ltr);
  const auto* ltrIcon = first(ltr, FakeDrawTarget::Op::Bitmap);
  const auto* ltrLabel = first(ltr, FakeDrawTarget::Op::Text);
  CHECK(ltrIcon != nullptr);
  CHECK(ltrLabel != nullptr);
  if (ltrIcon) CHECK_EQ(ltrIcon->rect.x, 480 - 16 - 4);
  if (ltrIcon && ltrLabel) CHECK(ltrLabel->rect.x + ltrLabel->rect.width <= ltrIcon->rect.x);

  props.rtl = true;
  FakeDrawTarget rtl;
  draw(rtl);
  const auto* rtlIcon = first(rtl, FakeDrawTarget::Op::Bitmap);
  CHECK(rtlIcon != nullptr);
  if (rtlIcon) CHECK_EQ(rtlIcon->rect.x, 4);

  props.rtl = false;
  item.value = "1.2 MB";
  FakeDrawTarget withValue;
  draw(withValue);
  CHECK_EQ(withValue.countKind(FakeDrawTarget::Op::Bitmap), 0u);
}

void testButtonRegistersExpandedHit() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  ButtonProps props;
  props.label = "OK";
  props.action = 5;
  button(frame, Rect{200, 200, 30, 20}, props);
  CHECK_EQ(interactions.count(), 1u);
  CHECK(interactions.data()[0].rect.width >= 44);
  CHECK(interactions.data()[0].rect.height >= 44);

  ButtonProps disabled = props;
  disabled.enabled = false;
  button(frame, Rect{0, 0, 30, 20}, disabled);
  CHECK_EQ(interactions.count(), 1u);  // disabled button registers nothing
}

void testProgressBarClamps() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  ProgressBarProps props;
  props.value = 250;
  props.max = 100;
  props.track = Paint::solid(Color::White);
  progressBar(frame, Rect{0, 0, 200, 4}, props);
  // Fill is clamped to the full track width, never beyond.
  CHECK_EQ(draw.opCount, 2u);
  CHECK_EQ(draw.ops[1].rect.width, 200);

  FakeDrawTarget draw2;
  Frame<4> frame2(draw2, device, input, interactions);
  props.value = 0;
  progressBar(frame2, Rect{0, 0, 200, 4}, props);
  CHECK_EQ(draw2.opCount, 1u);  // track only, no fill

  FakeDrawTarget largeDraw;
  Frame<4> largeFrame(largeDraw, device, input, interactions);
  props.value = 5000000;
  props.max = 10000000;
  progressBar(largeFrame, Rect{0, 0, 700, 4}, props);
  CHECK_EQ(largeDraw.opCount, 2u);
  CHECK_EQ(largeDraw.ops[1].rect.width, 350);
}

void testBatteryIndicator() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  BatteryIndicatorProps props;
  props.percent = 50;
  props.glyphWidth = 22;
  props.glyphHeight = 11;
  batteryIndicator(frame, Rect{400, 0, 80, 20}, props);
  // Outline stroke, terminal nub fill, and a half-width charge fill.
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), 1u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Fill), 2u);
  const FakeDrawTarget::Op& charge = draw.ops[2];
  CHECK_EQ(charge.rect.width, 9);  // cavity is 18 wide at 50%
  CHECK(charge.paint == PaintKind::Solid);

  // Charging without an icon keeps the solid fill and overlays a bolt, drawn
  // as a pixel-authored 5x8 mask bitmap (rasterized triangles blob at this size).
  FakeDrawTarget draw2;
  Frame<4> frame2(draw2, device, input, interactions);
  props.charging = true;
  batteryIndicator(frame2, Rect{400, 0, 80, 20}, props);
  CHECK(draw2.ops[2].paint == PaintKind::Solid);
  CHECK_EQ(draw2.countKind(FakeDrawTarget::Op::Bitmap), 1u);

  // Percent above 100 clamps to a full cavity.
  FakeDrawTarget draw3;
  Frame<4> frame3(draw3, device, input, interactions);
  props.charging = false;
  props.percent = 250;
  batteryIndicator(frame3, Rect{400, 0, 80, 20}, props);
  CHECK_EQ(draw3.ops[2].rect.width, 18);
}

void testMetricCard() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  MetricCardProps props;
  props.label = "PAGES";
  props.value = "128";
  props.unit = "min";
  props.caption = "today";
  props.action = 11;
  metricCard(frame, Rect{0, 0, 160, 100}, props);
  CHECK_EQ(interactions.count(), 1u);
  CHECK_EQ(interactions.data()[0].action, 11);
  // label + caption + value + unit all drawn
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 4u);
}

void testOptionDialog() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  const DialogOption options[2] = {
      {"Cancel", 20, 0, StateNormal, true},
      {"Delete", 21, 0, StateNormal, true},
  };
  OptionDialogProps props;
  props.title = "Delete book?";
  props.message = "This cannot be undone.";
  props.options = options;
  props.optionCount = 2;
  props.dimBackground = true;
  const Rect dialog = centeredRect(Rect{0, 0, 480, 800}, Size{320, 200});
  optionDialog(frame, dialog, props);

  CHECK_EQ(interactions.count(), 2u);
  // First fill is the full-screen dither scrim.
  CHECK_EQ(draw.ops[0].rect.width, 480);
  CHECK(draw.ops[0].paint == PaintKind::Dither);

  // Touch on the right half of the button row resolves to the second option.
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = static_cast<int16_t>(dialog.right() - 40);
  tap.touchY = static_cast<int16_t>(dialog.bottom() - 30);
  ActionEvent event = interactions.route(tap);
  CHECK_EQ(event.action, 21);

  // Focus navigation reaches both options, confirm fires the focused one.
  InputSnapshot next;
  next.focusNext = true;
  interactions.route(next);
  InputSnapshot confirm;
  confirm.confirm = true;
  CHECK_EQ(interactions.route(confirm).action, 20);

  // WakeInk-shaped dialog: caption + wrapping headline + body + two buttons,
  // left-aligned — no hand-rolled card needed.
  FakeDrawTarget draw5;
  InteractionBuffer<8> interactions5;
  Frame<8> frame5(draw5, device, input, interactions5);
  OptionDialogProps skipDialog;
  skipDialog.title = "Skip this event?";
  skipDialog.headline = "Quarterly planning sync with the hardware and firmware teams";  // wraps
  skipDialog.message = "3:30 PM - 4:00 PM";
  skipDialog.headlineText.maxLines = 2;
  skipDialog.options = options;
  skipDialog.optionCount = 2;
  const Rect card{30, 34, 356, 172};
  optionDialog(frame5, card, skipDialog);
  CHECK_EQ(interactions5.count(), 2u);
  // caption + 2 headline lines + message + 2 button labels = 6 text ops
  CHECK_EQ(draw5.countKind(FakeDrawTarget::Op::Text), 6u);
  // Caption honors its style alignment (left) instead of being force-centered.
  CHECK_EQ(draw5.ops[2].rect.x, 46);  // card.x + default padding.left 16
}

// CrossInk compatibility surfaces: these tests mirror the hardest screens in
// the CrossInk fork (keyboard entry, reader status bar, XTC overlay, reader
// menu) to prove the SDK primitives cover them without fork-specific code.

void testCrossInkKeyboardComposition() {
  // CrossInk's keyboard is a 4x10 character grid plus a 5-key bottom row
  // (Shift/Mode/Space/Del/Ok). FreeInkUI composes that as two keyGrids
  // sharing one action.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<64> interactions;
  Frame<64> frame(draw, device, input, interactions);

  KeyGridKey chars[40]{};
  for (int i = 0; i < 40; ++i) {
    chars[i].label = "q";
    chars[i].secondaryLabel = i < 10 ? "1" : nullptr;
    chars[i].value = static_cast<int16_t>(i);
    chars[i].enabled = true;
  }
  KeyGridProps charGrid;
  charGrid.keys = chars;
  charGrid.rows = 4;
  charGrid.cols = 10;
  charGrid.action = 30;
  charGrid.selectedIndex = 11;
  keyGrid(frame, Rect{0, 500, 480, 160}, charGrid);

  const KeyGridKey bottom[5] = {
      {"Shift", nullptr, {}, {}, KeyKind::Shift, StateNormal, 100, true},
      {"?123", nullptr, {}, {}, KeyKind::Mode, StateNormal, 101, true},
      {" ", nullptr, {}, {}, KeyKind::Space, StateNormal, 102, true},
      {"Del", nullptr, {}, {}, KeyKind::Delete, StateNormal, 103, true},
      {"OK", nullptr, {}, {}, KeyKind::Ok, StateNormal, 104, true},
  };
  KeyGridProps bottomRow;
  bottomRow.keys = bottom;
  bottomRow.rows = 1;
  bottomRow.cols = 5;
  bottomRow.action = 30;
  keyGrid(frame, Rect{0, 660, 480, 40}, bottomRow);

  CHECK_EQ(interactions.count(), 45u);
  CHECK_EQ(charGrid.gap, 6);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), interactions.count());

  // Touch on the bottom row resolves to the special keys, not the char grid.
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 470;
  tap.touchY = 680;
  CHECK_EQ(interactions.route(tap).value, 104);

  // Text field with a long URL: cursor measurement past the old 96-byte
  // prefix limit still advances (chunked measurement).
  char url[160];
  for (size_t i = 0; i < sizeof(url) - 1; ++i) url[i] = 'a';
  url[sizeof(url) - 1] = '\0';
  TextFieldProps field;
  field.text = url;
  field.cursor = 150;
  field.cursorVisible = true;
  FakeDrawTarget draw2;
  Frame<64> frame2(draw2, device, input, interactions);
  textField(frame2, Rect{0, 0, 480, 40}, field);
  bool sawCursorPastPrefix = false;
  for (size_t i = 0; i < draw2.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw2.ops[i];
    // Cursor fill: a narrow black rect placed at 150 chars * 6px.
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.width <= 8 && op.rect.x >= 6 * 150) sawCursorPastPrefix = true;
  }
  CHECK(sawCursorPastPrefix);
}

void testCrossInkStatusBarAndXtcOverlay() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  // Reader status bar: clock leading, "page/count percent" trailing, chapter
  // title centered, themed progress thickness.
  StatusBarProps reader;
  reader.leading = "12:34";
  reader.trailing = "128/342 37%";
  reader.title = "Chapter Four";
  reader.showProgress = true;
  reader.progressHeight = 6;  // "thick" themed thickness
  reader.progress.value = 37;
  reader.progress.max = 100;
  statusBar(frame, Rect{0, 760, 480, 40}, reader);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 3u);

  // XTC overlay: same component, anchored at the top over a pre-rendered
  // page, with an opaque background so the page underneath is masked.
  FakeDrawTarget draw2;
  Frame<4> frame2(draw2, device, input, interactions);
  StatusBarProps overlay = reader;
  overlay.fillBackground = true;
  overlay.showProgress = false;
  statusBar(frame2, Rect{0, 0, 480, 32}, overlay);
  CHECK(draw2.opCount >= 4u);
  CHECK_EQ(draw2.ops[0].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(draw2.ops[0].rect.y, 0);
  CHECK_EQ(draw2.ops[0].rect.width, 480);

  // Development-branch status bar: a left cluster of clock + estimated time
  // left, page progress trailing, and the title centered without colliding
  // with either cluster even when the cluster is wide.
  FakeDrawTarget draw3;
  Frame<4> frame3(draw3, device, input, interactions);
  StatusBarProps dev;
  dev.leading = "12:34";
  dev.leadingSecondary = "1h 20m left";  // 11 chars * 6px = 66px
  dev.trailing = "128/342 37%";
  dev.title = "A Fairly Long Chapter Title Here";
  statusBar(frame3, Rect{0, 760, 480, 40}, dev);
  CHECK_EQ(draw3.countKind(FakeDrawTarget::Op::Text), 4u);
  // Ops: leading, leadingSecondary, trailing, title (in draw order).
  const FakeDrawTarget::Op& secondary = draw3.ops[1];
  const FakeDrawTarget::Op& trailingOp = draw3.ops[2];
  const FakeDrawTarget::Op& titleOp = draw3.ops[3];
  CHECK(secondary.rect.x > draw3.ops[0].rect.right());
  CHECK(titleOp.rect.x >= secondary.rect.right());           // clear of the left cluster
  CHECK(titleOp.rect.right() <= trailingOp.rect.x);          // clear of the trailing text
  CHECK(titleOp.rect.width > 0);

  // Dark mode: black background fill plus white text, no SDK support needed
  // beyond paints — mirrors BaseTheme's darkMode flag.
  FakeDrawTarget draw4;
  Frame<4> frame4(draw4, device, input, interactions);
  StatusBarProps dark = dev;
  dark.fillBackground = true;
  dark.background = Paint::solid(Color::Black);
  dark.text.color = Color::White;
  statusBar(frame4, Rect{0, 760, 480, 40}, dark);
  CHECK_EQ(draw4.ops[0].color, Color::Black);
  bool allTextWhite = true;
  for (size_t i = 0; i < draw4.opCount; ++i) {
    if (draw4.ops[i].kind == FakeDrawTarget::Op::Text && draw4.ops[i].color != Color::White) allTextWhite = false;
  }
  CHECK(allTextWhite);
}

void testCrossInkReaderMenuList() {
  // Reader menu rows: label plus a right-aligned current value (rotate
  // orientation, auto page turn) and dimmed/disabled entries.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  ListItem items[3]{};
  items[0].label = "Rotate screen";
  items[0].value = "Portrait";
  items[0].enabled = true;
  items[1].label = "Auto page turn";
  items[1].value = "Off";
  items[1].enabled = true;
  items[2].label = "Delete cache";
  items[2].enabled = false;

  ListProps menu;
  menu.items = items;
  menu.count = 3;
  menu.selectedIndex = 1;
  menu.action = 50;
  menu.rowHeight = 45;
  for (int i = 0; i < 3; ++i) items[i].actionValue = static_cast<int16_t>(i);
  list(frame, Rect{0, 100, 480, 300}, menu);

  // Disabled row registers no interaction; the two enabled rows do.
  CHECK_EQ(interactions.count(), 2u);
  // Values drawn right-aligned: label+value text ops for rows 0/1, label only
  // for row 2.
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 5u);
}

void testCrossInkReadingStatsSurfaces() {
  // Mirrors CrossInk's feat/x3-reading-stats BookStatsView: a stat-cell grid
  // (value + label), a section card with title divider, and horizontal bar
  // charts where any nonzero value must stay visible.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  // 3-across stat cells inside a card: borderless via transparent background.
  Stack<3> cells(Rect{0, 100, 480, 70}, Axis::Row, 0);
  cells.flex(1);
  cells.flex(1);
  cells.flex(1);
  cells.layout();
  const char* values[3] = {"12", "4h 32m", "37%"};
  const char* labelTexts[3] = {"Sessions", "Time", "Progress"};
  StyleSet plain;
  plain.normal.background = Paint::solid(Color::Transparent);
  for (int i = 0; i < 3; ++i) {
    MetricCardProps cell;
    cell.value = values[i];
    cell.caption = labelTexts[i];
    cell.styles = plain;
    metricCard(frame, cells.rect(i), cell);
  }
  // Borderless cells: no strokes, two text ops per cell.
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), 0u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 6u);

  // Section card: outline + title + 1px divider, then bar rows.
  FakeDrawTarget draw2;
  Frame<8> frame2(draw2, device, input, interactions);
  const Rect card{0, 200, 480, 160};
  frame2.target().stroke(card, Paint::solid(Color::Black), 1);
  frame2.target().fill(Rect{card.x, static_cast<int16_t>(card.y + 30), card.width, 1}, Paint::solid(Color::Black));

  // Day-of-week chart: one row had 10 seconds out of a 36000 max — the bar
  // must still draw at minFill width instead of rounding to nothing.
  const uint32_t seconds[7] = {36000, 0, 10, 1200, 0, 9000, 400};
  uint32_t maxSeconds = 0;
  for (uint32_t s : seconds) maxSeconds = s > maxSeconds ? s : maxSeconds;
  int16_t rowY = static_cast<int16_t>(card.y + 40);
  for (int i = 0; i < 7; ++i) {
    ProgressBarProps bar;
    bar.value = static_cast<int32_t>(seconds[i]);
    bar.max = static_cast<int32_t>(maxSeconds);
    bar.minFill = 2;
    progressBar(frame2, Rect{90, rowY, 360, 14}, bar);
    rowY = static_cast<int16_t>(rowY + 16);
  }
  // Count only solid fills: progressBar also issues a no-op fill for the
  // (transparent) track that real targets ignore.
  int16_t tinyBarWidth = 0;
  int16_t maxBarWidth = 0;
  size_t barFills = 0;
  for (size_t i = 0; i < draw2.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw2.ops[i];
    if (op.kind != FakeDrawTarget::Op::Fill || op.rect.height != 14 || op.paint != PaintKind::Solid) continue;
    ++barFills;
    if (op.rect.width > maxBarWidth) maxBarWidth = op.rect.width;
    if (tinyBarWidth == 0 || op.rect.width < tinyBarWidth) tinyBarWidth = op.rect.width;
  }
  CHECK_EQ(maxBarWidth, 360);  // the max row fills the chart
  CHECK_EQ(tinyBarWidth, 2);   // 10s of 36000s renders at minFill, not 0
  CHECK_EQ(barFills, 5u);      // zero rows draw nothing

}

void testInteractionOverflowFlag() {
  InteractionBuffer<2> buffer;
  CHECK(!buffer.overflowed());
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 1, 0, InputDefault, StateNormal, 0});
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 2, 0, InputDefault, StateNormal, 0});
  CHECK(!buffer.overflowed());
  buffer.addInteraction(Interaction{Rect{0, 0, 10, 10}, 3, 0, InputDefault, StateNormal, 0});
  CHECK(buffer.overflowed());
  buffer.clear();
  CHECK(!buffer.overflowed());
}

void testContentWidthTabBarLayout() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  TabItem tabs[2];
  tabs[0].label = "One";
  tabs[0].value = 10;
  tabs[0].selected = true;
  tabs[1].label = "Longer";
  tabs[1].value = 20;
  TabBarProps bar;
  bar.tabs = tabs;
  bar.count = 2;
  bar.action = 60;
  bar.layout = TabBarLayout::ContentWidth;
  bar.leadingInset = 20;
  bar.gap = 8;
  bar.tabInset = Insets{2, 0, 4, 0};
  bar.contentInset = Insets{2, 8, 2, 8};
  tabBar(frame, Rect{0, 0, 480, 40}, bar);

  CHECK_EQ(interactions.count(), 2u);
  // Monospace labels are 18px and 36px wide. With 8px content padding,
  // pills start at x=20 and x=62 instead of being centered in 240px slots.
  CHECK_EQ(draw.ops[0].rect.x, 20);
  CHECK_EQ(draw.ops[0].rect.width, 34);
  CHECK_EQ(draw.ops[2].rect.x, 62);
  CHECK_EQ(draw.ops[2].rect.width, 52);
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 70;
  tap.touchY = 20;
  CHECK_EQ(interactions.route(tap).value, 20);
}


void testTabBarTrailingIndicatorLayout() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  TabItem tabs[2];
  tabs[0].label = "Added";
  tabs[0].selected = true;
  tabs[0].indicator = TabIndicator::Down;
  tabs[1].label = "Title";
  TabBarProps bar;
  bar.tabs = tabs;
  bar.count = 2;
  tabBar(frame, Rect{0, 0, 300, 40}, bar);

  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Triangle), 1u);
  const FakeDrawTarget::Op* label = nullptr;
  const FakeDrawTarget::Op* indicator = nullptr;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (!label && draw.ops[i].kind == FakeDrawTarget::Op::Text)
      label = &draw.ops[i];
    if (!indicator && draw.ops[i].kind == FakeDrawTarget::Op::Triangle)
      indicator = &draw.ops[i];
  }
  CHECK(label != nullptr);
  CHECK(indicator != nullptr);
  if (label && indicator) {
    CHECK(indicator->rect.x > label->rect.right());
    CHECK_EQ(indicator->color, Color::White);
  }

  FakeDrawTarget draw2;
  Frame<8> frame2(draw2, device, input, interactions);
  tabs[0].indicator = TabIndicator::Up;
  tabBar(frame2, Rect{0, 0, 300, 40}, bar);
  CHECK_EQ(draw2.countKind(FakeDrawTarget::Op::Triangle), 1u);
}

void testRoundedRaffSurfaces() {
  // Mirrors the retired RoundedRaffTheme: pill settings tabs with a bottom
  // divider, hug-content menu rows, and rounded keyboard keys — all from
  // styles, no custom drawing code.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  TabItem tabs[3];
  tabs[0].label = "Display";
  tabs[0].value = 0;
  tabs[1].label = "Reader";
  tabs[1].value = 1;
  tabs[1].selected = true;
  tabs[2].label = "System";
  tabs[2].value = 2;
  TabBarProps bar;
  bar.tabs = tabs;
  bar.count = 3;
  bar.action = 60;
  bar.divider = true;
  bar.tabStyles.selected.background = Paint::solid(Color::Black);
  bar.tabStyles.selected.foreground = Paint::solid(Color::White);
  bar.tabStyles.selected.radius = 18;
  tabBar(frame, Rect{0, 0, 480, 50}, bar);

  CHECK_EQ(interactions.count(), 3u);
  // Selected tab fills a rounded pill; unselected tabs draw no background.
  size_t pillFills = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Fill && draw.ops[i].radius == 18) ++pillFills;
  }
  CHECK_EQ(pillFills, 1u);
  // Divider hugs the bottom edge at 1px.
  const FakeDrawTarget::Op& divider = draw.ops[draw.opCount - 1];
  CHECK_EQ(divider.rect.height, 1);
  CHECK_EQ(divider.rect.bottom(), 50);
  // Tapping the third slot routes its value.
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 400;
  tap.touchY = 25;
  CHECK_EQ(interactions.route(tap).value, 2);

  // Hug-content rows: the selection pill wraps the label, not the full width.
  FakeDrawTarget draw2;
  Frame<16> frame2(draw2, device, input, interactions);
  ListItem items[2]{};
  items[0].label = "Browse Files";  // 12 chars * 6px = 72px
  items[0].enabled = true;
  items[1].label = "Settings";
  items[1].enabled = true;
  ListProps menu;
  menu.items = items;
  menu.count = 2;
  menu.selectedIndex = 0;
  menu.action = 61;
  menu.rowHeight = 40;
  menu.sidePadding = 20;
  menu.hugContents = true;
  menu.rowStyles.normal.background = Paint::solid(Color::White);
  menu.rowStyles.selected.background = Paint::solid(Color::Black);
  menu.rowStyles.selected.foreground = Paint::solid(Color::White);
  menu.rowStyles.selected.radius = 14;
  menu.rowStyles.normal.radius = 14;
  list(frame2, Rect{0, 100, 480, 200}, menu);
  bool sawHuggedPill = false;
  for (size_t i = 0; i < draw2.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw2.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.height == 40 && op.color == Color::Black) {
      CHECK_EQ(op.rect.width, 72 + 40);  // label + 2 * sidePadding
      CHECK_EQ(op.radius, 14);
      sawHuggedPill = true;
    }
  }
  CHECK(sawHuggedPill);
}


void testThemePrimitiveParity() {
  // Everything the retired firmware themes drew by hand must be expressible:
  // selection markers, per-corner cards, key glyph art, and a charging bolt.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  // Underline selection marker (super-minimal theme style).
  ListItem items[2]{};
  items[0].label = "Browse";
  items[0].enabled = true;
  items[1].label = "Settings";
  items[1].enabled = true;
  ListProps menu;
  menu.items = items;
  menu.count = 2;
  menu.selectedIndex = 1;
  menu.rowHeight = 40;
  menu.sidePadding = 10;
  menu.selectionMarker = SelectionMarker::Underline;
  menu.markerThickness = 3;
  list(frame, Rect{0, 0, 480, 100}, menu);
  bool sawUnderline = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.height == 3 && op.rect.bottom() == 80) sawUnderline = true;
  }
  CHECK(sawUnderline);

  menu.underlineFitsText = true;
  for (const auto align : {TextAlign::Left, TextAlign::Center, TextAlign::Right}) {
    FakeDrawTarget fitted;
    Frame<16> fittedFrame(fitted, device, input, interactions);
    menu.labelText.align = align;
    list(fittedFrame, Rect{0, 0, 480, 100}, menu);
    bool sawFitted = false;
    for (size_t i = 0; i < fitted.opCount; ++i) {
      const auto& op = fitted.ops[i];
      if (op.kind != FakeDrawTarget::Op::Fill || op.rect.height != 3 || op.rect.bottom() != 80) continue;
      CHECK_EQ(op.rect.width, 56);
      CHECK_EQ(op.rect.x, align == TextAlign::Left ? 6 : align == TextAlign::Center ? 212 : 418);
      sawFitted = true;
    }
    CHECK(sawFitted);
  }
  menu.underlineFitsText = false;
  menu.labelText.align = TextAlign::Left;

  // Triangle selection marker (v1 Triangle style: 12x18 at the row edge).
  FakeDrawTarget draw2;
  Frame<16> frame2(draw2, device, input, interactions);
  menu.selectionMarker = SelectionMarker::Triangle;
  menu.markerInset = 4;
  list(frame2, Rect{0, 0, 480, 100}, menu);
  CHECK_EQ(draw2.countKind(FakeDrawTarget::Op::Triangle), 1u);

  // RoundedRaff cover card bands: top band rounds only its top corners.
  FakeDrawTarget draw3;
  Frame<16> frame3(draw3, device, input, interactions);
  frame3.target().fill(Rect{20, 100, 440, 30}, Paint::dither(Color::LightGray), 14, CornersTop);
  frame3.target().fill(Rect{20, 400, 440, 30}, Paint::dither(Color::LightGray), 14, CornersBottom);
  CHECK_EQ(draw3.ops[0].corners, static_cast<uint8_t>(CornersTop));
  CHECK_EQ(draw3.ops[1].corners, static_cast<uint8_t>(CornersBottom));

  // Keyboard space/delete affordances come from the component now.
  FakeDrawTarget draw4;
  Frame<16> frame4(draw4, device, input, interactions);
  const KeyGridKey bottom[2] = {
      {nullptr, nullptr, {}, {}, KeyKind::Space, StateNormal, 1, true},
      {nullptr, nullptr, {}, {}, KeyKind::Delete, StateNormal, 2, true},
  };
  KeyGridProps row;
  row.keys = bottom;
  row.rows = 1;
  row.cols = 2;
  row.action = 70;
  keyGrid(frame4, Rect{0, 600, 200, 40}, row);
  CHECK_EQ(draw4.countKind(FakeDrawTarget::Op::Line), 1u);
  CHECK_EQ(draw4.countKind(FakeDrawTarget::Op::Bitmap), 1u);

  // Charging battery draws a bolt (a 5x8 mask bitmap) over the solid fill.
  FakeDrawTarget draw5;
  Frame<16> frame5(draw5, device, input, interactions);
  BatteryIndicatorProps battery;
  battery.percent = 80;
  battery.charging = true;
  batteryIndicator(frame5, Rect{400, 0, 80, 20}, battery);
  CHECK_EQ(draw5.countKind(FakeDrawTarget::Op::Bitmap), 1u);
}


void testRotationAndBitmapSampling() {
  // Rotated labels (side-bezel button hints) carry rotation through TextStyle.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);
  TextStyle vertical;
  vertical.rotation = Rotation::CW90;
  vertical.align = TextAlign::Center;
  frame.target().text(Rect{450, 155, 30, 78}, "Up", vertical);
  CHECK(draw.ops[0].rotation == Rotation::CW90);

  // Shared bitmap sampling math: a 2x2 checker mask (bits 10 / 01).
  const uint8_t checker[2] = {0x80, 0x40};  // row 0: ink at x0; row 1: ink at x1
  BitmapRef mask;
  mask.data = checker;
  mask.width = 2;
  mask.height = 2;
  mask.format = BitmapFormat::BW1;

  int pixels = 0;
  int16_t maxX = 0, maxY = 0;
  auto count = [&](int16_t x, int16_t y) {
    ++pixels;
    if (x > maxX) maxX = x;
    if (y > maxY) maxY = y;
  };

  // Stretch 2x2 -> 8x8: each source pixel becomes 4x4, half the area is ink.
  forEachBitmapPixel(Rect{0, 0, 8, 8}, mask, BitmapMode::Stretch, count);
  CHECK_EQ(pixels, 32);
  CHECK_EQ(maxX, 7);
  CHECK_EQ(maxY, 7);

  // Contain in a 8x4 rect: limited by height -> 4x4 output, centered at x=2.
  pixels = 0;
  int16_t minX = 100;
  forEachBitmapPixel(Rect{0, 0, 8, 4}, mask, BitmapMode::Contain,
                     [&](int16_t x, int16_t y) { ++pixels; if (x < minX) minX = x; (void)y; });
  CHECK_EQ(pixels, 8);
  CHECK_EQ(minX, 2);

  // Cover the same rect: scales to 8x8 and clips to the 8x4 rect.
  pixels = 0;
  maxY = 0;
  forEachBitmapPixel(Rect{0, 0, 8, 4}, mask, BitmapMode::Cover, [&](int16_t x, int16_t y) {
    ++pixels;
    if (y > maxY) maxY = y;
    (void)x;
  });
  CHECK_EQ(pixels, 16);
  CHECK(maxY <= 3);

  // Tile a 6x6 rect: 9 repeats of the 2-ink-pixel cell.
  pixels = 0;
  forEachBitmapPixel(Rect{0, 0, 6, 6}, mask, BitmapMode::Tile, count);
  CHECK_EQ(pixels, 18);

  // TileX repeats horizontally only: 3 repeats wide, native height.
  pixels = 0;
  forEachBitmapPixel(Rect{0, 0, 6, 6}, mask, BitmapMode::TileX, count);
  CHECK_EQ(pixels, 6);

  // Per-element icon rotation: a single ink pixel at (0,0) lands in the
  // rotation-appropriate corner of a 2x2 draw.
  const uint8_t dot[2] = {0x80, 0x00};
  BitmapRef dotMask;
  dotMask.data = dot;
  dotMask.width = 2;
  dotMask.height = 2;
  dotMask.format = BitmapFormat::BW1;
  int16_t gotX = -1, gotY = -1;
  auto capture = [&](int16_t x, int16_t y) { gotX = x; gotY = y; };
  forEachBitmapPixel(Rect{0, 0, 2, 2}, dotMask, BitmapMode::Center, capture, Rotation::CW90);
  CHECK_EQ(gotX, 1);
  CHECK_EQ(gotY, 0);
  forEachBitmapPixel(Rect{0, 0, 2, 2}, dotMask, BitmapMode::Center, capture, Rotation::R180);
  CHECK_EQ(gotX, 1);
  CHECK_EQ(gotY, 1);
  forEachBitmapPixel(Rect{0, 0, 2, 2}, dotMask, BitmapMode::Center, capture, Rotation::CCW90);
  CHECK_EQ(gotX, 0);
  CHECK_EQ(gotY, 1);

  // Mask1 polarity (the freeink::Icon convention): bit 0 = draw, bit 1 =
  // transparent — the inverse of BW1. The same `dot` bits (one set bit at
  // 0,0) plot the OTHER three pixels under Mask1.
  BitmapRef dotInv = dotMask;
  dotInv.format = BitmapFormat::Mask1;
  int drawn = 0;
  bool hitOrigin = false;
  forEachBitmapPixel(Rect{0, 0, 2, 2}, dotInv, BitmapMode::Center, [&](int16_t x, int16_t y) {
    ++drawn;
    if (x == 0 && y == 0) hitOrigin = true;
  });
  CHECK_EQ(drawn, 3);       // three clear bits draw
  CHECK(!hitOrigin);        // the one set bit is transparent
}


void testListSectionHeaders() {
  // Settings-style list: section header rows are shorter, non-interactive,
  // underlined, and add padding above each section after the first.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  ListItem items[5]{};
  items[0].label = "Display";
  items[0].isHeader = true;
  items[1].label = "Theme";
  items[1].actionValue = 1;
  items[1].enabled = true;
  items[2].label = "Sleep Screen";
  items[2].actionValue = 2;
  items[2].enabled = true;
  items[3].label = "Reader";
  items[3].isHeader = true;
  items[4].label = "Font Size";
  items[4].actionValue = 4;
  items[4].enabled = true;

  ListProps menu;
  menu.items = items;
  menu.count = 5;
  menu.selectedIndex = 1;
  menu.action = 80;
  menu.rowHeight = 40;
  menu.sidePadding = 10;
  menu.sectionGap = 20;
  list(frame, Rect{0, 0, 480, 400}, menu);

  // Only the three item rows are interactive.
  CHECK_EQ(interactions.count(), 3u);
  CHECK_EQ(interactions.data()[0].value, 1);
  CHECK_EQ(interactions.data()[2].value, 4);

  // Header underlines: two 1px fills spanning the padded width.
  size_t underlines = 0;
  int16_t secondHeaderY = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.height == 1 && op.rect.width == 460) {
      ++underlines;
      secondHeaderY = op.rect.y;
    }
  }
  CHECK_EQ(underlines, 2u);
  // Second section: header height 16 (12 line + 4 gap) + two 40px rows +
  // 20px section gap puts its underline at 16 + 80 + 20 + 12 + 2 = 130.
  CHECK_EQ(secondHeaderY, 130);
}

void testListBoldLabels() {
  for (const bool listBold : {false, true}) {
    FakeDrawTarget draw;
    draw.boldCharWidth = 10;
    DeviceContext device = makeDevice();
    device.minTouchSize = 0;
    InputSnapshot input;
    InteractionBuffer<16> interactions;
    Frame<16> frame(draw, device, input, interactions);
    ListItem items[2]{};
    items[0].label = items[1].label = "Group title";
    items[0].bold = true;
    items[0].actionValue = 7;
    items[1].actionValue = 8;
    ListProps props;
    props.items = items;
    props.count = 2;
    props.action = 17;
    props.rowHeight = 20;
    props.rowGap = 0;
    props.sidePadding = 0;
    props.scrollIndicator = false;
    props.labelText.maxLines = 2;
    props.labelText.bold = listBold;

    // The regular title fits; its wider bold form wraps onto two lines.
    CHECK_EQ(measureListRow(draw, nullptr, 72, props, items[0]).labelLines, 2);
    CHECK_EQ(measureListRow(draw, nullptr, 72, props, items[1]).labelLines, listBold ? 2 : 1);
    list(frame, Rect{0, 0, 72, 160}, props);
    CHECK_EQ(interactions.count(), 2u);
    CHECK_EQ(interactions.data()[0].rect.height, 32);
    CHECK_EQ(interactions.data()[1].rect.y, 32);
    CHECK_EQ(interactions.data()[1].rect.height, listBold ? 32 : 20);
    size_t labels = 0;
    for (size_t i = 0; i < draw.opCount; ++i) {
      if (draw.ops[i].kind != FakeDrawTarget::Op::Text) continue;
      CHECK_EQ(draw.ops[i].bold, labels == 0 || listBold);
      ++labels;
    }
    CHECK_EQ(labels, 2u);
    InputSnapshot tap;
    tap.touchReleased = true;
    tap.touchX = 10;
    tap.touchY = 10;
    CHECK_EQ(interactions.route(tap).value, 7);

    // Hug-content rows must use the same effective font weight for hit width.
    interactions.clear();
    props.hugContents = true;
    props.labelText.maxLines = 1;
    list(frame, Rect{0, 0, 200, 160}, props);
    CHECK_EQ(interactions.data()[0].rect.width, 110);
    CHECK_EQ(interactions.data()[1].rect.width, listBold ? 110 : 66);
  }
}

void testListWrappedLabelHeights() {
  // Per-item height: a wrapping label grows its row by the lines it USES,
  // not by maxLines; a subtitle follows the wrapped label band; and the
  // "would maxLines already fit rowH" gate still protects touch-sized rows.
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;

  // 480 wide, sidePadding 10 -> 460px of label width; charWidth 6 fits 7
  // ten-char words per line, so ten words wrap onto exactly two lines.
  const char* longLabel =
      "aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa "
      "aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa";

  // Label-only, dense e-ink row (20px holds one 12px line): two used lines
  // out of a three-line budget grow the row by ONE line height (32), not two.
  {
    FakeDrawTarget draw;
    Frame<16> frame(draw, device, input, interactions);
    ListItem items[2]{};
    items[0].label = longLabel;
    items[1].label = "short";
    ListProps props;
    props.items = items;
    props.count = 2;
    props.rowHeight = 20;
    props.sidePadding = 10;
    props.labelText.maxLines = 3;
    list(frame, Rect{0, 0, 480, 400}, props);
    int16_t row0H = 0;
    int16_t row1Y = -1;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const FakeDrawTarget::Op& op = draw.ops[i];
      if (op.kind != FakeDrawTarget::Op::Fill || op.rect.width != 480) continue;
      if (op.rect.y == 0) row0H = op.rect.height;
      if (op.rect.y > 0 && row1Y < 0) row1Y = op.rect.y;
    }
    CHECK_EQ(row0H, 32);  // 20 + one extra 12px line, not 20 + 24
    CHECK_EQ(row1Y, 32);  // the next row starts right below the grown one
  }

  // Label + subtitle: the row grows the same way, the label band holds both
  // lines, and the subtitle sits under the band instead of under line one.
  {
    FakeDrawTarget draw;
    Frame<16> frame(draw, device, input, interactions);
    ListItem items[2]{};
    items[0].label = longLabel;
    items[0].subtitle = "Author";
    items[1].label = "short";
    items[1].subtitle = "Author";
    ListProps props;
    props.items = items;
    props.count = 2;
    props.rowHeight = 40;
    props.sidePadding = 10;
    props.labelText.maxLines = 3;
    list(frame, Rect{0, 0, 480, 400}, props);
    int16_t row0H = 0;
    int16_t row1H = 0;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const FakeDrawTarget::Op& op = draw.ops[i];
      if (op.kind != FakeDrawTarget::Op::Fill || op.rect.width != 480) continue;
      if (op.rect.y == 0) row0H = op.rect.height;
      if (op.rect.y == 52) row1H = op.rect.height;
    }
    CHECK_EQ(row0H, 52);
    CHECK_EQ(row1H, 40);  // a fitting label keeps the uniform height
    // Subtitle of the grown row: band is (52 - 24 - 12) / 2 = 8 from the row
    // top, so the subtitle's 12px line starts at 8 + 24 = 32.
    bool subtitleAt32 = false;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const FakeDrawTarget::Op& op = draw.ops[i];
      if (op.kind == FakeDrawTarget::Op::Text && op.rect.y == 32 && op.rect.height == 12) subtitleAt32 = true;
    }
    CHECK(subtitleAt32);
  }

  // Wrapped SUBTITLE: a maxLines > 1 subtitle that overflows grows the row by
  // its own extra lines while the label keeps one (the complementary case).
  {
    FakeDrawTarget draw;
    Frame<16> frame(draw, device, input, interactions);
    ListItem items[1]{};
    items[0].label = "short";
    items[0].subtitle = longLabel;
    ListProps props;
    props.items = items;
    props.count = 1;
    props.rowHeight = 40;
    props.sidePadding = 10;
    props.subtitleText.maxLines = 2;
    list(frame, Rect{0, 0, 480, 400}, props);
    int16_t row0H = 0;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const FakeDrawTarget::Op& op = draw.ops[i];
      if (op.kind == FakeDrawTarget::Op::Fill && op.rect.width == 480 && op.rect.y == 0) row0H = op.rect.height;
    }
    CHECK_EQ(row0H, 52);  // 12 label + 24 wrapped subtitle + 16 base padding
  }

  // File Transfer: the icon centers beside the title and wrapped description.
  {
    FakeDrawTarget draw;
    draw.lineH = 27;
    Frame<16> frame(draw, device, input, interactions);
    static const uint8_t pixels[128]{};
    ListItem item{};
    item.label = "File Transfer";
    item.subtitle = longLabel;
    item.icon = {pixels, 32, 32, BitmapFormat::BW1, false};
    ListProps props;
    props.items = &item;
    props.count = 1;
    props.rowHeight = 64;
    props.iconSize = 32;
    props.subtitleText.maxLines = 2;
    list(frame, Rect{0, 0, 480, 400}, props);
    Rect icon{}, title{}, description{};
    for (size_t i = 0; i < draw.opCount; ++i) {
      const auto& op = draw.ops[i];
      if (op.kind == FakeDrawTarget::Op::Bitmap) icon = op.rect;
      if (op.kind == FakeDrawTarget::Op::Text) {
        if (title.empty()) title = op.rect;
        else description = op.rect;
      }
    }
    CHECK_EQ(description.height, 54);
    CHECK_EQ(icon.y, title.y + (title.height + description.height - icon.height) / 2);
    CHECK_EQ(title.x, description.x);
  }

  // Touch-sized gate: without a subtitle, a 44px row already fits two 12px
  // lines, so a wrapping two-line-budget label does not grow it.
  {
    FakeDrawTarget draw;
    Frame<16> frame(draw, device, input, interactions);
    ListItem items[1]{};
    items[0].label = longLabel;
    ListProps props;
    props.items = items;
    props.count = 1;
    props.rowHeight = 44;
    props.sidePadding = 10;
    props.labelText.maxLines = 2;
    list(frame, Rect{0, 0, 480, 400}, props);
    int16_t row0H = 0;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const FakeDrawTarget::Op& op = draw.ops[i];
      if (op.kind == FakeDrawTarget::Op::Fill && op.rect.width == 480 && op.rect.y == 0) row0H = op.rect.height;
    }
    CHECK_EQ(row0H, 44);
  }
}


void testCrossInkSleepScreenComposition() {
  // The minimal-stats sleep screen composes from existing pieces: an
  // app-drawn cover slot, a title block, and a stats overlay row of
  // value/label cells with an icon — no bespoke SDK surface needed.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  Stack<3> screen(Rect{0, 0, 480, 800}, Axis::Column, 0);
  screen.fixed(520);  // cover slot, app-drawn
  screen.fixed(80);   // title/author
  screen.flex(1);     // stats overlay
  screen.layout();

  TextStyle title;
  title.align = TextAlign::Center;
  frame.target().text(screen.rect(1), "The Name of the Wind", title);

  Stack<3> statsRow(screen.rect(2), Axis::Row, 8);
  statsRow.flex(1);
  statsRow.flex(1);
  statsRow.flex(1);
  statsRow.layout();
  StyleSet plain;
  plain.normal.background = Paint::solid(Color::Transparent);
  const char* values[3] = {"12", "4h 32m", "37%"};
  const char* captions[3] = {"day streak", "this book", "complete"};
  for (int i = 0; i < 3; ++i) {
    MetricCardProps cell;
    cell.value = values[i];
    cell.caption = captions[i];
    cell.styles = plain;
    metricCard(frame, statsRow.rect(i), cell);
  }
  ProgressBarProps progress;
  progress.value = 37;
  progress.max = 100;
  progressBar(frame, Rect{40, 780, 400, 6}, progress);

  // Title + 3 cells x (value + caption) = 7 text ops; progress fill present;
  // nothing interactive on a sleep screen.
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 7u);
  CHECK_EQ(interactions.count(), 0u);
}


void testCoverCarousel() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  CarouselProps props;
  props.count = 5;
  props.selectedIndex = 2;
  props.action = 90;
  props.centerSize = Size{200, 300};
  props.sideSize = Size{100, 150};
  props.gap = 10;
  CarouselSlot slots[3];
  coverCarousel(frame, Rect{0, 100, 480, 400}, props, slots);

  // Geometry: center is centered and larger; sides flank it, vertically
  // centered, app gets content rects inside the frames.
  CHECK(slots[1].valid);
  CHECK(slots[1].isCenter);
  CHECK_EQ(slots[1].frame.x, 140);
  CHECK_EQ(slots[1].frame.width, 200);
  CHECK_EQ(slots[0].frame.right(), 130);
  CHECK_EQ(slots[2].frame.x, 350);
  CHECK_EQ(slots[0].itemIndex, 1);
  CHECK_EQ(slots[2].itemIndex, 3);
  CHECK_EQ(slots[1].content.width, 192);  // frame inset by contentInset 4

  // Default carousel chrome is borderless; the center slot is selected via fill.
  bool sawSelectedCenterFill = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Fill && draw.ops[i].rect.x == 140 &&
        draw.ops[i].color == Color::Black) {
      sawSelectedCenterFill = true;
    }
  }
  CHECK(sawSelectedCenterFill);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), 0u);

  // Tap a side cover -> that item; swipe left -> next item.
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 80;
  tap.touchY = 300;
  CHECK_EQ(interactions.route(tap).value, 1);
  InputSnapshot swipe;
  swipe.swipeLeft = true;
  CHECK_EQ(interactions.route(swipe).value, 3);
  InputSnapshot prev;
  prev.prev = true;
  CHECK_EQ(interactions.route(prev).value, 1);

  // Edges without wrap: first item has no previous slot.
  FakeDrawTarget draw2;
  InteractionBuffer<16> interactions2;
  Frame<16> frame2(draw2, device, input, interactions2);
  props.selectedIndex = 0;
  coverCarousel(frame2, Rect{0, 100, 480, 400}, props, slots);
  CHECK(!slots[0].valid);
  CHECK(slots[2].valid);

  // With wrap, the previous slot comes from the far end.
  FakeDrawTarget draw3;
  InteractionBuffer<16> interactions3;
  Frame<16> frame3(draw3, device, input, interactions3);
  props.wrap = true;
  coverCarousel(frame3, Rect{0, 100, 480, 400}, props, slots);
  CHECK(slots[0].valid);
  CHECK_EQ(slots[0].itemIndex, 4);
}


void testLayoutTextWrapping() {
  // The SDK owns wrap/ellipsis so DrawTarget implementors only draw runs.
  FakeDrawTarget draw;  // 6px per char, 12px line height
  char lines[4][64];
  Rect rects[4];
  int n = 0;
  auto collect = [&](const char* line, Rect r) {
    std::snprintf(lines[n], sizeof(lines[n]), "%s", line);
    rects[n] = r;
    ++n;
  };

  // Greedy word wrap: 72px fits 12 chars.
  TextStyle style;
  style.maxLines = 3;
  layoutText(draw, Rect{0, 0, 72, 100}, "hello world again", style, collect);
  CHECK_EQ(n, 2);
  CHECK(std::strcmp(lines[0], "hello world") == 0);
  CHECK(std::strcmp(lines[1], "again") == 0);
  CHECK_EQ(rects[0].width, 66);
  // Two 12px lines centered in 100px: block starts at 38.
  CHECK_EQ(rects[0].y, 38);
  CHECK_EQ(rects[1].y, 50);

  // maxLines 1 with leftover text: last line shrinks until line+ellipsis fits.
  n = 0;
  style.maxLines = 1;
  layoutText(draw, Rect{0, 0, 72, 20}, "hello world again", style, collect);
  CHECK_EQ(n, 1);
  CHECK(std::strcmp(lines[0], "hello wor\xE2\x80\xA6") == 0);
  CHECK_EQ(rects[0].width, 72);

  // Hard line breaks.
  n = 0;
  style.maxLines = 3;
  layoutText(draw, Rect{0, 0, 200, 60}, "one\ntwo", style, collect);
  CHECK_EQ(n, 2);
  CHECK(std::strcmp(lines[0], "one") == 0);
  CHECK(std::strcmp(lines[1], "two") == 0);

  // A word wider than the rect breaks at characters.
  n = 0;
  style.maxLines = 2;
  layoutText(draw, Rect{0, 0, 30, 40}, "abcdefghij", style, collect);
  CHECK_EQ(n, 2);
  CHECK(std::strcmp(lines[0], "abcde") == 0);
  CHECK(std::strcmp(lines[1], "fghij") == 0);

  // Center alignment positions the measured run.
  n = 0;
  style.maxLines = 1;
  style.align = TextAlign::Center;
  layoutText(draw, Rect{0, 0, 100, 20}, "hi", style, collect);
  CHECK_EQ(n, 1);
  CHECK_EQ(rects[0].x, 44);  // (100 - 12) / 2
}


void testTouchToLogical() {
  // Panel-native normalized coords -> logical frame, per the device's
  // touchOrientation transform selector (default Portrait = identity).
  DeviceContext portrait = makeDevice(480, 800);
  Point p = touchToLogical(portrait, 0.5f, 0.25f);
  CHECK_EQ(p.x, 240);
  CHECK_EQ(p.y, 200);

  portrait.touchOrientation = Orientation::PortraitInverted;
  p = touchToLogical(portrait, 0.0f, 0.0f);
  CHECK_EQ(p.x, 479);
  CHECK_EQ(p.y, 799);

  // The WakeInk case: 416x240, CCW transform — fbX = ny*W, fbY = (1-nx)*H.
  DeviceContext landscape = makeDevice(416, 240);
  landscape.touchOrientation = Orientation::LandscapeCounterClockwise;
  p = touchToLogical(landscape, 0.0f, 0.0f);
  CHECK_EQ(p.x, 0);
  CHECK_EQ(p.y, 239);
  p = touchToLogical(landscape, 1.0f, 1.0f);
  CHECK_EQ(p.x, 415);
  CHECK_EQ(p.y, 0);
  p = touchToLogical(landscape, 0.25f, 0.5f);
  CHECK_EQ(p.x, 208);
  CHECK_EQ(p.y, 180);

  landscape.touchOrientation = Orientation::LandscapeClockwise;
  p = touchToLogical(landscape, 0.0f, 0.0f);
  CHECK_EQ(p.x, 415);
  CHECK_EQ(p.y, 0);

  // Mounting mirrors apply in panel space, before the rotation.
  landscape.touchOrientation = Orientation::LandscapeCounterClockwise;
  p = touchToLogical(landscape, 0.0f, 0.0f, /*flipX=*/true, /*flipY=*/false);
  CHECK_EQ(p.x, 0);
  CHECK_EQ(p.y, 0);

  // Out-of-range input clamps inside the screen.
  p = touchToLogical(landscape, 1.0f, 1.0f);
  CHECK(p.x <= 415);
  CHECK(p.y <= 239);

  // touchOrientationFor() picks the transform that inverts a target's render
  // rotation (DisplayTarget's Portrait render rotates 90 CW, so touch maps
  // back through LandscapeClockwise, and so on).
  CHECK(touchOrientationFor(Orientation::Portrait) == Orientation::LandscapeClockwise);
  CHECK(touchOrientationFor(Orientation::PortraitInverted) == Orientation::LandscapeCounterClockwise);
  CHECK(touchOrientationFor(Orientation::LandscapeClockwise) == Orientation::PortraitInverted);
  CHECK(touchOrientationFor(Orientation::LandscapeCounterClockwise) == Orientation::Portrait);
}


void testMeasureWrappedText() {
  FakeDrawTarget draw;  // 6px per char, 12px line height

  // Two wrapped lines: height = 2 * 12, width = widest line.
  TextStyle style;
  style.maxLines = 3;
  Size size = measureWrappedText(draw, "hello world again", style, 72);
  CHECK_EQ(size.height, 24);
  CHECK_EQ(size.width, 66);  // "hello world"

  // maxLines 1 ellipsizes; the measured width includes the ellipsis tail.
  style.maxLines = 1;
  size = measureWrappedText(draw, "hello world again", style, 72);
  CHECK_EQ(size.height, 12);
  CHECK_EQ(size.width, 72);

  // optionDialogHeight: padding + caption + wrapped headline + body + buttons,
  // and a dialog rendered at exactly that height fits all six text ops.
  OptionDialogProps d;
  d.title = "Skip this event?";
  d.headline = "Quarterly planning sync with the hardware and firmware teams";
  d.headlineText.maxLines = 2;
  d.message = "3:30 PM - 4:00 PM";
  const DialogOption options[2] = {
      {"Skip", 20, 0, StateNormal, true},
      {"Cancel", 21, 0, StateNormal, true},
  };
  d.options = options;
  d.optionCount = 2;
  const int16_t h = optionDialogHeight(draw, d, 356);
  // 24 padding + (12 + 8) caption + (24 + 8) headline + 12 message + (8 + 44) buttons
  CHECK_EQ(h, 140);

  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  FakeDrawTarget draw2;
  Frame<8> frame(draw2, device, input, interactions);
  optionDialog(frame, Rect{30, 34, 356, h}, d);
  CHECK_EQ(draw2.countKind(FakeDrawTarget::Op::Text), 6u);
  CHECK_EQ(interactions.count(), 2u);
}


void testOptionDialogWindow() {
  // A vertical dialog showing 4 of 10 options draws (and registers) only that
  // window, sizes itself for 4 buttons, and adds a scroll bar.
  FakeDrawTarget draw;
  DialogOption options[10];
  for (int i = 0; i < 10; ++i) {
    options[i].label = "Option";
    options[i].action = 30;
    options[i].value = static_cast<int16_t>(i);
  }
  OptionDialogProps d;
  d.options = options;
  d.optionCount = 10;
  d.verticalOptions = true;
  d.visibleOptions = 4;
  d.firstOption = 3;
  // 24 padding + (8 + 4 * 44 + 3 * 8) buttons
  const int16_t h = optionDialogHeight(draw, d, 300);
  CHECK_EQ(h, 232);

  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);
  optionDialog(frame, Rect{20, 20, 300, h}, d);
  CHECK_EQ(interactions.count(), 4u);
  CHECK_EQ(interactions.data()[0].value, 3);
  CHECK_EQ(interactions.data()[3].value, 6);
  // The scroll bar's solid thumb sits right of the narrowed option column.
  bool thumb = false;
  for (const auto& op : draw.ops) {
    if (op.kind == FakeDrawTarget::Op::Fill && op.paint == PaintKind::Solid && op.rect.width == 4) thumb = true;
  }
  CHECK(thumb);

  // A first option past the end clamps so the window stays full.
  d.firstOption = 9;
  InteractionBuffer<16> clamped;
  FakeDrawTarget draw2;
  Frame<16> frame2(draw2, device, input, clamped);
  optionDialog(frame2, Rect{20, 20, 300, h}, d);
  CHECK_EQ(clamped.count(), 4u);
  CHECK_EQ(clamped.data()[0].value, 6);

  // visibleOptions 0 keeps the old behavior: every option, no window.
  d.visibleOptions = 0;
  CHECK_EQ(optionDialogShownCount(d), 10);
  // A horizontal row ignores the window.
  d.visibleOptions = 4;
  d.verticalOptions = false;
  CHECK_EQ(optionDialogShownCount(d), 10);
}

void testButtonHitPadding() {
  // hitPadding gives adjacent controls contiguous, non-overlapping tap bands
  // with a single interaction each — no separate band registration.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  device.minTouchSize = 0;
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  // A stepper pair: [-] at x=302 w=52, [+] at x=358 w=52, 4px gap split 2/2.
  ButtonProps minus;
  minus.label = "-";
  minus.action = 100;
  minus.minTouchSize = 0;
  minus.hitPadding = Insets{2, 2, 4, 4};  // top, right, bottom, left
  button(frame, Rect{302, 100, 52, 30}, minus);
  ButtonProps plus = minus;
  plus.action = 101;
  plus.hitPadding = Insets{2, 4, 4, 2};
  button(frame, Rect{358, 100, 52, 30}, plus);

  CHECK_EQ(interactions.count(), 2u);
  // One interaction each, bands contiguous at x=356: [-] owns 298..356,
  // [+] owns 356..414.
  CHECK_EQ(interactions.data()[0].rect.x, 298);
  CHECK_EQ(interactions.data()[0].rect.right(), 356);
  CHECK_EQ(interactions.data()[1].rect.x, 356);
  // A tap in the gap right of the [-] visual resolves to [-], not [+].
  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 355;
  tap.touchY = 115;
  CHECK_EQ(interactions.route(tap).action, 100);

  // hitPadding composes with edge snapping: a button 4px from the bottom
  // bezel reaches it.
  FakeDrawTarget draw2;
  InteractionBuffer<8> interactions2;
  Frame<8> frame2(draw2, device, input, interactions2);
  ButtonProps pager;
  pager.label = "Next";
  pager.action = 102;
  pager.minTouchSize = 0;
  button(frame2, Rect{352, 768, 120, 28}, pager);  // bottom gap 4 < snap 12
  CHECK_EQ(interactions2.data()[0].rect.bottom(), 800);
}

void testInvertedDrawTarget() {
  CHECK(invertedColor(Color::Black) == Color::White);
  CHECK(invertedColor(Color::White) == Color::Black);
  CHECK(invertedColor(Color::LightGray) == Color::DarkGray);
  CHECK(invertedColor(Color::DarkGray) == Color::LightGray);
  CHECK(invertedColor(Color::Transparent) == Color::Transparent);
  CHECK(invertedPaint(Paint::none()).kind == PaintKind::None);
  CHECK(invertedPaint(Paint::dither(Color::LightGray)).color == Color::DarkGray);

  // Render a default-styled button through the inverted target: its white
  // background must come out black and its black label white — with no
  // component-level dark-mode props involved.
  FakeDrawTarget draw;
  InvertedDrawTarget dark(draw);
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(dark, device, input, interactions);

  ButtonProps props;
  props.label = "OK";
  props.action = 1;
  button(frame, Rect{0, 0, 100, 44}, props);
  CHECK(draw.ops[0].kind == FakeDrawTarget::Op::Fill);
  CHECK(draw.ops[0].color == Color::Black);  // default white background, inverted
  bool labelWhite = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Text && draw.ops[i].color == Color::White) labelWhite = true;
  }
  CHECK(labelWhite);

  // Disabled wrapper is a pure passthrough.
  FakeDrawTarget draw2;
  InvertedDrawTarget off(draw2, false);
  Frame<4> frame2(off, device, input, interactions);
  button(frame2, Rect{0, 0, 100, 44}, props);
  CHECK(draw2.ops[0].color == Color::White);

  // Flipping at runtime — the one call that inverts the whole UI next frame.
  off.setEnabled(true);
  FakeDrawTarget draw3;
  InvertedDrawTarget on(draw3, off.enabled());
  Frame<4> frame3(on, device, input, interactions);
  batteryIndicator(frame3, Rect{0, 0, 80, 20}, BatteryIndicatorProps{50});
  bool sawWhiteInk = false;
  for (size_t i = 0; i < draw3.opCount; ++i) {
    if (draw3.ops[i].color == Color::White) sawWhiteInk = true;
  }
  CHECK(sawWhiteInk);  // the battery's default black ink inverted too
}

void testStyleSetUnset() {
  StyleSet styles;
  CHECK(styles.unset());
  styles.normal.border = Paint::solid(Color::Black);  // outline-only style counts as set
  CHECK(!styles.unset());
  StyleSet selectedOnly;
  selectedOnly.selected.background = Paint::solid(Color::Black);
  CHECK(!selectedOnly.unset());
  StyleSet plain = plainStyles();
  CHECK(!plain.unset());
  CHECK(plain.normal.border.kind == PaintKind::None);
  CHECK(plain.normal.borderWidth == 0);
}

void testDefaultStyles() {
  StyleSet button = defaultButtonStyles();
  CHECK(button.normal.border.kind == PaintKind::None);
  CHECK(button.selected.border.kind == PaintKind::None);
  CHECK(button.focused.border.kind == PaintKind::None);
  CHECK(button.active.border.kind == PaintKind::None);
  CHECK(button.disabled.border.kind == PaintKind::None);

  StyleSet row = defaultListRowStyles();
  CHECK(row.normal.border.kind == PaintKind::None);
  CHECK(row.selected.border.kind == PaintKind::None);
  CHECK(row.focused.border.kind == PaintKind::None);

  StyleSet popup = defaultPopupStyles();
  CHECK(popup.normal.border.kind == PaintKind::None);
  CHECK(popup.selected.border.kind == PaintKind::None);

  // Keyboard keys have outlines without changing ordinary buttons.
  StyleSet key = defaultKeyStyles();
  for (const BoxStyle* style : {&key.normal, &key.selected, &key.focused, &key.active, &key.disabled}) {
    CHECK_EQ(style->border.kind, PaintKind::Solid);
    CHECK_EQ(style->border.color, Color::Black);
    CHECK_EQ(style->borderWidth, 1);
  }
}

void testScaledSettingChevron() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);
  SettingRowProps row;
  row.drawChevron = true;
  row.label = "Font";
  settingRow<4, 150>(frame, Rect{0, 0, 240, 60}, row);
  int lines = 0;
  bool labelFits = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Line) {
      ++lines;
      CHECK_EQ(op.rect.height, 8);
      CHECK_EQ(op.radius, 3);
    }
    if (op.kind == FakeDrawTarget::Op::Text) labelFits = op.rect.right() == 240 - row.sidePadding - 24;
  }
  CHECK_EQ(lines, 2);
  CHECK(labelFits);
}

void testEReaderSettingsComponents() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<24> interactions;
  Frame<24> frame(draw, device, input, interactions);

  SettingRowProps row;
  row.label = "Wi-Fi";
  row.value = "On";
  row.action = 300;
  row.valueId = 1;
  row.labelText.maxLines = 1;
  row.valueText.maxLines = 1;
  settingRow(frame, Rect{0, 0, 240, 44}, row);

  ToggleRowProps toggle;
  toggle.row.label = "Dark mode";
  toggle.row.labelText.maxLines = 1;
  toggle.row.action = 301;
  toggle.checked = true;
  toggle.radius = 3;
  toggle.knobRadius = 1;
  toggleRow(frame, Rect{0, 48, 240, 44}, toggle);

  StepperRowProps stepper;
  stepper.row.label = "Font";
  stepper.row.labelText.maxLines = 1;
  stepper.row.valueText.maxLines = 1;
  stepper.value = "12";
  stepper.decrement = 302;
  stepper.increment = 303;
  stepperRow(frame, Rect{0, 96, 240, 44}, stepper);

  const RadioOption options[3] = {{"Small", 1, true}, {"Medium", 2, true}, {"Large", 3, true}};
  RadioGroupProps radio;
  radio.options = options;
  radio.count = 3;
  radio.selectedValue = 2;
  radio.action = 304;
  radioGroup(frame, Rect{0, 144, 240, 40}, radio);

  CHECK_EQ(interactions.count(), 7u);
  CHECK_EQ(interactions.data()[0].action, 300);
  CHECK_EQ(interactions.data()[1].action, 301);
  CHECK_EQ(interactions.data()[2].action, 302);
  CHECK_EQ(interactions.data()[3].action, 303);
  CHECK_EQ(interactions.data()[5].value, 2);
  CHECK(draw.countKind(FakeDrawTarget::Op::Line) >= 3u);
  CHECK(draw.countKind(FakeDrawTarget::Op::Text) >= 7);
  CHECK(draw.countKind(FakeDrawTarget::Op::Stroke) >= 1);
  bool sawToggleRadius = false;
  bool sawInsetStepperPlus = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Stroke && draw.ops[i].radius == 3) sawToggleRadius = true;
    // Stepper sizes derive from the value font (lineH 12): buttons 22h/30w,
    // value slot measure("12") + 12 = 24. Plus button: 240 - 8 - 30 - 6 - 24
    // - 6 - 30... i.e. controlsX 136 + 30 + 6 + 24 + 6 = 202.
    if (draw.ops[i].kind == FakeDrawTarget::Op::Fill && draw.ops[i].rect.x == 202 && draw.ops[i].rect.width == 30) {
      sawInsetStepperPlus = true;
    }
  }
  CHECK(sawToggleRadius);
  CHECK(sawInsetStepperPlus);
}

void testLvglParityControls() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(320, 240);
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);

  CheckboxProps check;
  check.label = "Sync";
  check.checked = true;
  check.action = 610;
  checkbox(frame, Rect{0, 0, 160, 40}, check);

  SliderProps slide;
  slide.value = 50;
  slide.max = 100;
  slide.action = 611;
  slider(frame, Rect{0, 48, 160, 34}, slide);

  DropdownProps drop;
  drop.label = "Font";
  drop.value = "Noto Sans";
  drop.action = 612;
  dropdown(frame, Rect{0, 90, 180, 40}, drop);

  const char* cells[6] = {"Name", "Value", "Battery", "82%", "Wi-Fi", "On"};
  TableProps tableProps;
  tableProps.cells = cells;
  tableProps.rows = 3;
  tableProps.cols = 2;
  tableProps.headerRow = true;
  table(frame, Rect{0, 138, 220, 72}, tableProps);

  CHECK_EQ(interactions.count(), 3u);
  CHECK_EQ(interactions.data()[0].action, 610);
  CHECK_EQ(interactions.data()[1].action, 611);
  CHECK_EQ(interactions.data()[2].action, 612);
  CHECK(draw.countKind(FakeDrawTarget::Op::Line) >= 4u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Triangle), 0u);
  CHECK(draw.countKind(FakeDrawTarget::Op::Text) >= 8u);
}

void testQwertyKeyboardComponent() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<40> interactions;
  Frame<40> frame(draw, device, input, interactions);

  QwertyKeyboardProps keyboard;
  keyboard.keyAction = 400;
  keyboard.shiftAction = 401;
  keyboard.modeAction = 402;
  keyboard.deleteAction = 403;
  keyboard.okAction = 404;
  keyboard.selectedIndex = 5;
  qwertyKeyboard(frame, Rect{0, 0, 480, 160}, keyboard);

  CHECK_EQ(interactions.count(), 31u);
  CHECK_EQ(interactions.data()[0].value, static_cast<int16_t>('q'));
  CHECK_EQ(interactions.data()[19].action, 401);
  CHECK_EQ(interactions.data()[27].action, 403);
  CHECK_EQ(interactions.data()[29].value, QWERTY_KEY_SPACE);
  CHECK_EQ(interactions.data()[30].action, 404);
  // Character keys share one width across rows; controls remain wider.
  CHECK_EQ(interactions.data()[10].rect.width, interactions.data()[0].rect.width);
  CHECK_EQ(interactions.data()[20].rect.width, interactions.data()[0].rect.width);
  CHECK_EQ(interactions.data()[1].rect.x - interactions.data()[0].rect.right(), keyboard.gap);
  CHECK(interactions.data()[10].rect.x > keyboard.padding.left);
  CHECK(interactions.data()[19].rect.width > interactions.data()[20].rect.width);
  CHECK_EQ(interactions.data()[19].rect.width, interactions.data()[27].rect.width);
  Rect normalFill{};
  Rect selectedFill{};
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind != FakeDrawTarget::Op::Fill) continue;
    if (draw.ops[i].color == Color::White && normalFill.empty()) normalFill = draw.ops[i].rect;
    if (draw.ops[i].color == Color::Black && selectedFill.empty()) selectedFill = draw.ops[i].rect;
  }
  CHECK_EQ(draw.ops[0].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(draw.ops[0].paint, PaintKind::Dither);
  CHECK_EQ(draw.ops[0].color, Color::LightGray);
  CHECK_EQ(selectedFill.y, normalFill.y);
  CHECK_EQ(selectedFill.width, normalFill.width);
  CHECK_EQ(selectedFill.height, normalFill.height);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Bitmap), 2u);
  bool sawDelete = false;
  bool sawShift = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind != FakeDrawTarget::Op::Bitmap) continue;
    sawDelete |= draw.ops[i].rect.width == 28 && draw.ops[i].rect.height == 28;
    sawShift |= draw.ops[i].rect.width == 24 && draw.ops[i].rect.height == 24;
  }
  CHECK(sawDelete);
  CHECK(sawShift);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), interactions.count());
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Line), 0u);  // Space has no rule inside its outline.

  InputSnapshot tap;
  tap.touchReleased = true;
  tap.touchX = 250;
  tap.touchY = 145;
  CHECK_EQ(interactions.route(tap).value, QWERTY_KEY_SPACE);

  draw.opCount = 0;
  interactions.clear();
  keyboard.langKey = true;
  keyboard.langAction = 405;
  qwertyKeyboard(frame, Rect{0, 0, 480, 160}, keyboard);

  CHECK_EQ(interactions.count(), 32u);
  CHECK_EQ(interactions.data()[29].value, QWERTY_KEY_LANG);
  CHECK_EQ(interactions.data()[29].action, 405);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Bitmap), 3u);
  size_t compactIconCount = 0;
  bool sawGlobe = false;
  const uint8_t* globeData = lucideGlobeIcon24().data;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind != FakeDrawTarget::Op::Bitmap) continue;
    if (draw.ops[i].rect.width == 24 && draw.ops[i].rect.height == 24) ++compactIconCount;
    sawGlobe |= draw.ops[i].bitmapData == globeData;
  }
  CHECK_EQ(compactIconCount, 2u);  // Shift and globe.
  CHECK(sawGlobe);

  draw.opCount = 0;
  interactions.clear();
  keyboard.spaceLabel = nullptr;
  qwertyKeyboard(frame, Rect{0, 0, 480, 160}, keyboard);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Line), 1u);  // Apps can restore the Space rule.
}

void testKeyboardBlackKeyFlash() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<40> interactions;
  Frame<40> frame(draw, device, input, interactions);

  KeyboardProps props;
  props.layout = &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn);
  props.keyAction = 400;
  props.background = Paint::none();
  keyboard(frame, Rect{0, 0, 480, 160}, props);

  // With no panel fill, the first op is the first key's at-rest background.
  CHECK_EQ(draw.ops[0].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(draw.ops[0].color, Color::White);
  const Rect qRect = draw.ops[0].rect;
  CHECK(qRect.width > 2 * (props.keyRadius + 1));

  const auto overlaps = [](const Rect& a, const Rect& b) {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
  };
  const auto sameRect = [](const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
  };

  // Default flash style: the flashing key paints the focused dither.
  interactions.setFlash(400, 'q');
  draw.opCount = 0;
  interactions.clear();
  keyboard(frame, Rect{0, 0, 480, 160}, props);
  bool focusedDither = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    focusedDither |= op.kind == FakeDrawTarget::Op::Fill && op.paint == PaintKind::Dither && sameRect(op.rect, qRect);
  }
  CHECK(focusedDither);

  // BlackFill flash: a solid black square inset past the border and the
  // corner anti-aliasing, the key at rest underneath, its label drawn
  // white over it, and no dither — a flash cycle must only ever drive
  // black/white pixels.
  draw.opCount = 0;
  interactions.clear();
  keyboard(frame, Rect{0, 0, 480, 160}, props, std::true_type{});
  const int16_t inset = static_cast<int16_t>(props.keyRadius) + 1;
  const Rect want{static_cast<int16_t>(qRect.x + inset), static_cast<int16_t>(qRect.y + inset),
                  static_cast<int16_t>(qRect.width - 2 * inset), static_cast<int16_t>(qRect.height - 2 * inset)};
  bool blackSquare = false;
  bool restFill = false;
  bool ditherLeak = false;
  bool whiteLabel = false;
  size_t otherLabelOverKey = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Fill) {
      if (op.kind == FakeDrawTarget::Op::Text && overlaps(op.rect, qRect)) {
        if (op.color == Color::White && op.align == TextAlign::Center) whiteLabel = true;
        else ++otherLabelOverKey;
      }
      continue;
    }
    blackSquare |= op.paint == PaintKind::Solid && op.color == Color::Black && sameRect(op.rect, want);
    restFill |= op.paint == PaintKind::Solid && op.color == Color::White && sameRect(op.rect, qRect);
    ditherLeak |= op.paint == PaintKind::Dither && sameRect(op.rect, qRect);
  }
  CHECK(blackSquare);
  CHECK(restFill);
  CHECK(!ditherLeak);
  // The label draws once, inverted white over the black square.
  CHECK(whiteLabel);
  CHECK_EQ(otherLabelOverKey, 0u);

  // Only the flashing key gets the square; a same-action neighbour stays clean.
  bool neighborBlack = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    neighborBlack |= op.kind == FakeDrawTarget::Op::Fill && op.paint == PaintKind::Solid &&
                     op.color == Color::Black && !sameRect(op.rect, want) && !overlaps(op.rect, qRect);
  }
  CHECK(!neighborBlack);

  // Frame::isFlashing mirrors the buffer for components that repaint the
  // flash target themselves.
  CHECK(frame.isFlashing(400, 'q'));
  CHECK(!frame.isFlashing(400, 'w'));
  interactions.clearFlash();
  CHECK(!frame.isFlashing(400, 'q'));

  // An icon key (Delete) flashes its glyph white over the black square too,
  // not a bare square: the glyph draws the same icon the resting key shows.
  int16_t deleteValue = 0;
  bool hasDelete = false;
  for (uint8_t r = 0; r < props.layout->rowCount; ++r) {
    for (uint8_t k = 0; k < props.layout->rows[r].count; ++k) {
      const KeyboardKey& key = props.layout->rows[r].keys[k];
      if (key.kind == KeyKind::Delete) {
        deleteValue = key.value;
        hasDelete = true;
      }
    }
  }
  CHECK(hasDelete);
  interactions.setFlash(400, deleteValue);
  draw.opCount = 0;
  interactions.clear();
  keyboard(frame, Rect{0, 0, 480, 160}, props, std::true_type{});
  bool deleteGlyphOverSquare = false;
  size_t blackSquares = 0;
  Rect squareRect{};
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && op.paint == PaintKind::Solid && op.color == Color::Black) {
      ++blackSquares;
      squareRect = op.rect;
    }
    if (op.kind == FakeDrawTarget::Op::Bitmap && op.paint == PaintKind::Solid && op.color == Color::White) {
      deleteGlyphOverSquare = overlaps(squareRect, op.rect);
    }
  }
  CHECK(deleteGlyphOverSquare);
  CHECK_EQ(blackSquares, 1u);

  // A custom Delete mask replaces the default 28px glyph in both states.
  const auto icons = [](KeyKind kind) {
    return kind == KeyKind::Delete ? lucideArrowBigUpIcon32() : DefaultKeyboardIcon{}(kind);
  };
  for (bool flash : {true, false}) {
    if (!flash) interactions.clearFlash();
    draw.opCount = 0;
    interactions.clear();
    keyboard(frame, Rect{0, 0, 720, 400}, props, std::true_type{}, icons);
    bool found = false;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const auto& op = draw.ops[i];
      if (op.kind == FakeDrawTarget::Op::Bitmap && op.rect.width == 32 && op.rect.height == 32) {
        CHECK_EQ(op.color, flash ? Color::White : Color::Black);
        found = true;
      }
    }
    CHECK(found);
  }
}

void testLocalizedKeyboardLayout() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<40> interactions;
  Frame<40> frame(draw, device, input, interactions);

  KeyboardProps props;
  props.layout = &builtinKeyboardLayout(KeyboardLayoutId::SpanishEs);
  props.keyAction = 410;
  props.shiftAction = 411;
  props.deleteAction = 412;
  props.okAction = 413;
  props.labelText.align = TextAlign::Center;
  keyboard(frame, Rect{0, 0, 480, 160}, props);

  CHECK_EQ(interactions.count(), 32u);
  CHECK_EQ(interactions.data()[19].value, 1201);  // Spanish ñ key has a stable non-ASCII key id.
  CHECK_EQ(interactions.data()[28].action, 412);
  CHECK_EQ(interactions.data()[31].action, 413);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), interactions.count());
}

void testGermanAndFrenchLetters() {
  // Null-safe: a missing key must read as a failed check, not a crash.
  const auto same = [](const char* got, const char* want) { return got && std::strcmp(got, want) == 0; };

  // German: every QWERTZ letter is a key, in its printed position, in all
  // eight variants (shift x digit row x language key).
  for (const bool shifted : {false, true}) {
    for (const bool numbers : {false, true}) {
      for (const bool lang : {false, true}) {
        const KeyboardLayout& de = builtinKeyboardLayout(KeyboardLayoutId::QwertzDe, shifted, false, numbers, lang);
        const uint8_t top = numbers ? 1 : 0;
        CHECK_EQ(de.rows[top].count, 11);
        CHECK_EQ(de.rows[top + 1].count, 11);
        if (de.rows[top].count < 11 || de.rows[top + 1].count < 11) continue;  // keep a regression a failure, not a crash
        CHECK_EQ(de.rows[top].keys[10].value, shifted ? 1151 : 1101);      // ü / Ü closes the top row
        CHECK_EQ(de.rows[top + 1].keys[9].value, shifted ? 1153 : 1103);   // ö / Ö
        CHECK_EQ(de.rows[top + 1].keys[10].value, shifted ? 1154 : 1104);  // ä / Ä
        CHECK_EQ(de.rows[top + 2].keys[8].value, 1102);                    // ß has no uppercase
        if (numbers) CHECK(de.rows[0].independentKeyWidth);
      }
    }
  }
  const KeyboardLayout& de = builtinKeyboardLayout(KeyboardLayoutId::QwertzDe);
  const KeyboardLayout& deShift = builtinKeyboardLayout(KeyboardLayoutId::QwertzDe, true);
  CHECK(same(keyboardOutputFor(de, 1103), "\xc3\xb6"));       // ö
  CHECK(same(keyboardOutputFor(de, 1104), "\xc3\xa4"));       // ä
  CHECK(same(keyboardOutputFor(deShift, 1153), "\xc3\x96"));  // Ö
  CHECK(same(keyboardOutputFor(deShift, 1154), "\xc3\x84"));  // Ä

  // Eleven letters are wider than ten digits: the digit row keeps full-size
  // keys, as it does over the Cyrillic layouts, and the letters narrow.
  {
    DeviceContext device = makeDevice(480, 300);
    InputSnapshot input;
    FakeDrawTarget draw;
    InteractionBuffer<64> interactions;
    Frame<64> frame(draw, device, input, interactions);
    KeyboardProps props;
    props.layout = &builtinKeyboardLayout(KeyboardLayoutId::QwertzDe, false, false, true);
    props.keyAction = 1;
    props.padding = Insets{4, 4, 4, 4};
    props.gap = 6;
    props.uniformKeyWidth = true;
    keyboard(frame, Rect{0, 0, 480, 300}, props);
    CHECK_EQ(interactions.data()[0].rect.width, 40);   // digits: as in English
    CHECK_EQ(interactions.data()[9].rect.width, 40);
    CHECK_EQ(interactions.data()[10].rect.width, 36);  // q .. ü
    CHECK_EQ(interactions.data()[20].rect.width, 36);
    CHECK_EQ(interactions.data()[31].rect.width, 36);  // ä
  }

  // French: é keeps its key, the other accents long-press off their base
  // letter, in both cases. Letters without an alternate still flip case.
  const KeyboardLayout& fr = builtinKeyboardLayout(KeyboardLayoutId::AzertyFr);
  const KeyboardLayout& frShift = builtinKeyboardLayout(KeyboardLayoutId::AzertyFr, true);
  const struct {
    int16_t lower, upper;
    const char *alt, *altUpper;
  } frenchAlts[] = {
      {1001, 1051, "\xc3\xa8", "\xc3\x88"},  // é -> è, É -> È
      {'e', 'E', "\xc3\xaa", "\xc3\x8a"},    // ê Ê
      {'a', 'A', "\xc3\xa0", "\xc3\x80"},    // à À
      {'c', 'C', "\xc3\xa7", "\xc3\x87"},    // ç Ç
      {'u', 'U', "\xc3\xb9", "\xc3\x99"},    // ù Ù
      {'i', 'I', "\xc3\xae", "\xc3\x8e"},    // î Î
      {'o', 'O', "\xc3\xb4", "\xc3\x94"},    // ô Ô
  };
  for (const auto& a : frenchAlts) {
    CHECK(same(keyboardAltOutputFor(fr, a.lower), a.alt));
    CHECK(same(keyboardAltOutputFor(frShift, a.upper), a.altUpper));
  }
  CHECK(same(keyboardAltOutputFor(fr, 'z'), "Z"));

  // Through KeyboardEntry, a long-press inserts the alternate's UTF-8 whole.
  char buf[16] = "";
  KeyboardEntry kb;
  kb.layout = KeyboardLayoutId::AzertyFr;
  kb.attach(buf, sizeof buf);
  CHECK(kb.key('e', /*longPress=*/true));
  CHECK(kb.key('t'));
  CHECK(kb.key('r'));
  CHECK(kb.key('e'));
  CHECK(std::strcmp(buf, "\xc3\xaatre") == 0);  // être
}

void testGreekLayout() {
  const KeyboardLayout& lower = builtinKeyboardLayout(KeyboardLayoutId::GreekEl);
  const KeyboardLayout& upper = builtinKeyboardLayout(KeyboardLayoutId::GreekEl, true);
  CHECK(std::strcmp(keyboardOutputFor(lower, 0x3C3), "σ") == 0);
  CHECK(std::strcmp(keyboardAltOutputFor(lower, 0x3C3), "Σ") == 0);   // hold flips case
  CHECK(std::strcmp(keyboardAltOutputFor(upper, 0x3A3), "σ") == 0);
  CHECK(std::strcmp(keyboardAltOutputFor(lower, 0x3B5), "έ") == 0);   // vowels hold to tonos
  CHECK(std::strcmp(keyboardAltOutputFor(lower, 0x3CA), "ΐ") == 0);
  CHECK(keyboardAltOutputFor(lower, 0x3C2) == nullptr);                // ς has no capital
  CHECK(std::strcmp(keyboardOutputFor(upper, ';'), ";") == 0);
  CHECK(std::strcmp(keyboardAltOutputFor(upper, ';'), ":") == 0);     // held, ";" gives ":"
}

// A key labelled with its character draws it whole: a letter wider than the key takes the alternates' face, and one
// wider than that is drawn past the key's edges, centred on it. A target cuts a string wider than its rect to an
// ellipsis, so "whole" is: the label's own text, in a rect at least as wide as the label measures.
void testKeyboardCharacterLabelsAreNeverCut() {
  const Insets keyPadding = ButtonProps{}.padding;  // a key draws through button() with its default padding
  for (const bool narrowSmallFace : {true, false}) {
    for (const KeyboardLayoutId id : {KeyboardLayoutId::ArabicAr, KeyboardLayoutId::CyrillicKk, KeyboardLayoutId::GreekEl}) {
      for (const bool numbers : {false, true}) {
        FakeDrawTarget draw;
        draw.fontCharWidth[FONT_SLOT_BODY] = 8;  // two bytes of a letter: 16 px, wider than a 240 px row's keys
        draw.fontCharWidth[FONT_SLOT_SMALL] = narrowSmallFace ? 3 : 8;
        DeviceContext device = makeDevice(240, 300);
        InputSnapshot input;
        InteractionBuffer<64> interactions;
        Frame<64> frame(draw, device, input, interactions);
        KeyboardLayoutBuffer buffer;
        const KeyboardLayout& layout = buildKeyboardLayout(buffer, id, false, false, numbers);
        KeyboardProps props;
        props.layout = &layout;
        props.keyAction = 1;
        props.altText.font = FONT_SLOT_SMALL;
        keyboard(frame, Rect{0, 0, 240, 300}, props);

        size_t index = 0;
        size_t wide = 0;
        for (uint8_t r = 0; r < layout.rowCount; ++r) {
          for (uint8_t c = 0; c < layout.rows[r].count; ++c, ++index) {
            const KeyboardKey& key = layout.rows[r].keys[c];
            if (key.kind != KeyKind::Normal || !keyboardSingleCharacter(key.label)) continue;
            const Rect hitRect = interactions.data()[index].rect;
            for (const char* character : {key.label, key.alt}) {
              if (!character) continue;
              // The key's text op, and the key itself: the outline its button stroked before it.
              const FakeDrawTarget::Op* drawn = nullptr;
              Rect keyRect{};
              for (size_t i = 0; i < draw.opCount; ++i) {
                const auto& op = draw.ops[i];
                if (op.kind != FakeDrawTarget::Op::Text || std::strcmp(op.text, character) != 0) continue;
                for (size_t k = i; k-- > 0;) {
                  if (draw.ops[k].kind != FakeDrawTarget::Op::Stroke) continue;
                  if (hitRect.contains(draw.ops[k].rect.x, draw.ops[k].rect.y)) {
                    drawn = &op;
                    keyRect = draw.ops[k].rect;
                  }
                  break;
                }
              }
              CHECK(drawn != nullptr);
              if (!drawn) continue;
              CHECK(drawn->rect.width >= draw.measureText(drawn->font, character, TextStyle{}).width);
              if (character == key.label && draw.measureText(FONT_SLOT_BODY, character, TextStyle{}).width >
                                                keyRect.width - keyPadding.left - keyPadding.right) {
                ++wide;
                // The narrower face when there is one; else the body face, centred on the key.
                CHECK_EQ(drawn->font, narrowSmallFace ? FONT_SLOT_SMALL : FONT_SLOT_BODY);
                const int center = keyRect.x + keyRect.width / 2;
                const int drawnCenter = drawn->rect.x + drawn->rect.width / 2;
                CHECK(drawnCenter - center <= 1 && center - drawnCenter <= 1);
              }
            }
          }
        }
        CHECK(wide > 0);  // the case under test happened
      }
    }
  }
  CHECK(keyboardSingleCharacter("\xd8\xb6"));  // ض
  CHECK(!keyboardSingleCharacter("https://"));
  CHECK(!keyboardSingleCharacter(""));
  CHECK(!keyboardSingleCharacter(nullptr));
}

void testCompactLayoutsMatchBuiltin() {
  // buildKeyboardLayout() must be builtinKeyboardLayout() without the tables:
  // every layer of every layout, one id past the last as the unknown-id path,
  // compared field by field. This is what keeps the compact strings and the
  // expanded tables from drifting apart.
  const auto sameText = [](const char* a, const char* b) {
    return a == b || (a && b && std::strcmp(a, b) == 0);
  };
  KeyboardLayoutBuffer buffer;
  size_t keysCompared = 0;
  for (uint8_t raw = 0; raw <= static_cast<uint8_t>(KeyboardLayoutId::GreekEl) + 1; ++raw) {
    const auto id = static_cast<KeyboardLayoutId>(raw);
    for (uint8_t flags = 0; flags < 16; ++flags) {
      const bool shifted = flags & 1, symbols = flags & 2, numbers = flags & 4, lang = flags & 8;
      const KeyboardLayout& want = builtinKeyboardLayout(id, shifted, symbols, numbers, lang);
      const KeyboardLayout& got = buildKeyboardLayout(buffer, id, shifted, symbols, numbers, lang);
      CHECK_EQ(got.rowCount, want.rowCount);
      if (got.rowCount != want.rowCount) continue;
      for (uint8_t r = 0; r < want.rowCount; ++r) {
        const KeyboardRow& wr = want.rows[r];
        const KeyboardRow& gr = got.rows[r];
        CHECK_EQ(gr.count, wr.count);
        CHECK_EQ(gr.insetUnits, wr.insetUnits);
        CHECK_EQ(gr.independentKeyWidth, wr.independentKeyWidth);
        if (gr.count != wr.count) continue;
        for (uint8_t c = 0; c < wr.count; ++c) {
          const KeyboardKey& w = wr.keys[c];
          const KeyboardKey& g = gr.keys[c];
          CHECK(sameText(g.label, w.label));
          CHECK(sameText(g.output, w.output));
          CHECK(sameText(g.alt, w.alt));
          CHECK(g.kind == w.kind);
          CHECK_EQ(g.state, w.state);
          CHECK_EQ(g.value, w.value);
          CHECK_EQ(g.widthUnits, w.widthUnits);
          CHECK_EQ(g.enabled, w.enabled);
          ++keysCompared;
        }
      }
    }
  }
  CHECK(keysCompared > 6000);  // the loops above really ran over every layer

  // Each build owns its buffer: a second buffer leaves the first one's layout
  // untouched, and building into the same buffer again reuses it in place.
  KeyboardLayoutBuffer other;
  const KeyboardLayout& ru = buildKeyboardLayout(buffer, KeyboardLayoutId::CyrillicRu, false, false, true);
  buildKeyboardLayout(other, KeyboardLayoutId::QwertzDe, true);
  CHECK(sameText(keyboardOutputFor(ru, 0x439), "\xd0\xb9"));  // й
  CHECK(sameText(keyboardAltOutputFor(ru, 0x435), "\xd1\x91"));  // е -> ё
  // QwertzDe's ü/ß/ö ids (1101..1103) equal U+044D..U+044F; holding them must
  // not case-flip into Cyrillic.
  for (int16_t id = 1101; id <= 1103; ++id) {
    const char* alt = keyboardAltOutputFor(other.layout, id);
    CHECK(!alt || static_cast<unsigned char>(alt[0]) != 0xD0);
  }
  CHECK(&buildKeyboardLayout(buffer, KeyboardLayoutId::QwertyEn) == &buffer.layout);
}

void testKeyboardUniformRowWidths() {
  DeviceContext device = makeDevice(800, 480);
  InputSnapshot input;
  {
    FakeDrawTarget draw;
    InteractionBuffer<1> interactions;
    Frame<1> frame(draw, device, input, interactions);
    KeyboardKey keys[10];
    for (int16_t i = 0; i < 10; ++i) keys[i].value = i;
    const KeyboardRow row{keys, 10, 0};
    const KeyboardLayout layout{&row, 1};
    KeyboardProps props;
    props.layout = &layout;
    props.padding = Insets{};
    props.gap = 6;
    props.background = Paint::none();
    props.keyStyles = defaultButtonStyles();
    props.uniformKeyWidth = false;

    keyboard(frame, Rect{0, 0, 101, 60}, props);

    CHECK_EQ(draw.ops[0].rect.x, 0);
    CHECK_EQ(draw.ops[0].rect.width, 4);
    CHECK_EQ(draw.ops[9].rect.width, 11);
    CHECK_EQ(draw.ops[9].rect.right(), 101);
  }

  {
    FakeDrawTarget draw;
    InteractionBuffer<1> interactions;
    Frame<1> frame(draw, device, input, interactions);
    KeyboardKey keys[10];
    for (int16_t i = 0; i < 10; ++i) keys[i].value = i;
    const KeyboardRow row{keys, 10, 0};
    const KeyboardLayout layout{&row, 1};
    KeyboardProps props;
    props.layout = &layout;
    props.padding = Insets{};
    props.gap = 6;
    props.background = Paint::none();
    props.keyStyles = defaultButtonStyles();
    props.uniformKeyWidth = true;

    keyboard(frame, Rect{0, 0, 101, 60}, props);

    CHECK_EQ(draw.ops[0].rect.x, 3);
    for (size_t i = 1; i < 10; ++i) {
      CHECK_EQ(draw.ops[i].rect.width, draw.ops[0].rect.width);
    }
    CHECK_EQ(draw.ops[9].rect.right(), 97);
  }

  {
    FakeDrawTarget draw;
    InteractionBuffer<64> interactions;
    Frame<64> frame(draw, device, input, interactions);
    KeyboardProps props;
    props.layout = &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, false, true);
    props.keyAction = 1;
    props.padding = Insets{};
    props.gap = 6;
    props.minTouchSize = 28;
    props.uniformKeyWidth = true;

    keyboard(frame, Rect{100, 0, 600, 300}, props);

    const int16_t characterWidth = interactions.data()[0].rect.width;
    CHECK_EQ(interactions.data()[9].rect.width, characterWidth);   // 0
    CHECK_EQ(interactions.data()[10].rect.width, characterWidth);  // q
    CHECK_EQ(interactions.data()[19].rect.width, characterWidth);  // p
    CHECK_EQ(interactions.data()[20].rect.width, characterWidth);  // a
    CHECK_EQ(interactions.data()[28].rect.width, characterWidth);  // l
    CHECK(interactions.data()[29].rect.width > characterWidth);   // Shift
    CHECK_EQ(interactions.data()[30].rect.width, characterWidth);  // z
    CHECK_EQ(interactions.data()[36].rect.width, characterWidth);  // m
    CHECK_EQ(interactions.data()[37].rect.width, interactions.data()[29].rect.width);  // Delete
  }
}

void testKeyboardOuterControlAlignment() {
  for (const int16_t width : {320, 480, 601, 800}) {
    for (const bool shifted : {false, true}) {
      for (const bool langKey : {false, true}) {
        FakeDrawTarget draw;
        DeviceContext device = makeDevice(width, 400);
        InputSnapshot input;
        InteractionBuffer<64> interactions;
        Frame<64> frame(draw, device, input, interactions);
        KeyboardProps props;
        props.layout = &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, shifted, false, true, langKey);
        props.keyAction = 1;
        keyboard(frame, Rect{0, 0, width, 350}, props);

        Rect keys[42]{};
        size_t count = 0;
        for (size_t i = 0; i < draw.opCount; ++i) {
          if (draw.ops[i].kind == FakeDrawTarget::Op::Stroke && count < 42) keys[count++] = draw.ops[i].rect;
        }
        CHECK_EQ(count, langKey ? 42u : 41u);
        CHECK_EQ(keys[29].x, keys[0].x);                    // Shift / 1
        CHECK_EQ(keys[37].right(), keys[9].right());        // Delete / 0
        CHECK_EQ(keys[38].x, keys[0].x);                    // Mode / 1
        CHECK_EQ(keys[count - 1].right(), keys[9].right()); // OK / 0
        CHECK_EQ(keys[30].x - keys[29].right(), props.gap);
        CHECK_EQ(keys[37].x - keys[36].right(), props.gap);
        CHECK_EQ(keys[39].x - keys[38].right(), props.gap);
        CHECK_EQ(keys[count - 1].x - keys[count - 2].right(), props.gap);
        for (size_t i = 30; i <= 36; ++i) CHECK_EQ(keys[i].width, keys[0].width);
      }
    }
  }
}

void testWideScriptNumberRowWidth() {
  DeviceContext device = makeDevice(480, 300);
  InputSnapshot input;
  for (const KeyboardLayoutId id : {KeyboardLayoutId::CyrillicRu, KeyboardLayoutId::CyrillicUk,
                                    KeyboardLayoutId::CyrillicBe, KeyboardLayoutId::CyrillicKk,
                                    KeyboardLayoutId::ArabicAr}) {
    FakeDrawTarget draw;
    InteractionBuffer<64> interactions;
    Frame<64> frame(draw, device, input, interactions);
    KeyboardProps props;
    props.layout = &builtinKeyboardLayout(id, false, false, true);
    props.keyAction = 1;
    props.padding = Insets{4, 4, 4, 4};
    props.gap = 6;
    props.uniformKeyWidth = true;

    keyboard(frame, Rect{0, 0, 480, 300}, props);

    CHECK_EQ(interactions.data()[0].rect.width, 40);   // Ten digits fill the width, like English.
    CHECK_EQ(interactions.data()[9].rect.width, 40);
    CHECK_EQ(interactions.data()[10].rect.width, 32);  // Twelve letters still fit uniformly.
    CHECK_EQ(interactions.data()[21].rect.width, 32);
    CHECK_EQ(interactions.data()[0].rect.x, 13);
    CHECK_EQ(interactions.data()[9].rect.right(), 467);
  }
}

void testKeyboardBackground() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);
  const KeyboardKey key{"A", "A", KeyKind::Normal, StateNormal, 'A'};
  const KeyboardRow row{&key, 1, 0};
  const KeyboardLayout layout{&row, 1};
  KeyboardProps props;
  props.layout = &layout;
  props.keyAction = 1;
  CHECK_EQ(props.padding.top, 4);
  CHECK_EQ(props.padding.left, 4);
  CHECK_EQ(props.gap, 6);
  CHECK_EQ(props.rowGap, 6);
  CHECK(props.uniformKeyWidth);
  CHECK(props.spaceLabel && props.spaceLabel[0] == '\0');

  const Rect panel{10, 20, 100, 60};
  keyboard(frame, panel, props);
  CHECK_EQ(draw.ops[0].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(draw.ops[0].paint, PaintKind::Dither);
  CHECK_EQ(draw.ops[0].color, Color::LightGray);
  CHECK_EQ(draw.ops[0].rect.x, panel.x);
  CHECK_EQ(draw.ops[1].color, Color::White);
  CHECK_EQ(draw.ops[1].rect.x, panel.x + props.padding.left);

  draw.opCount = 0;
  props.background = Paint::none();
  keyboard(frame, panel, props);

  CHECK_EQ(draw.ops[0].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(draw.ops[0].rect.x, panel.x + props.padding.left);
  CHECK_EQ(draw.ops[0].color, Color::White);

  FakeDrawTarget qwertyDraw;
  InteractionBuffer<40> qwertyInteractions;
  Frame<40> qwertyFrame(qwertyDraw, device, input, qwertyInteractions);
  QwertyKeyboardProps qwertyProps;
  qwertyProps.keyAction = 1;
  CHECK_EQ(qwertyProps.padding.top, 4);
  CHECK_EQ(qwertyProps.gap, 6);
  CHECK(qwertyProps.uniformKeyWidth);
  CHECK(qwertyProps.spaceLabel && qwertyProps.spaceLabel[0] == '\0');
  qwertyKeyboard(qwertyFrame, panel, qwertyProps);
  CHECK_EQ(qwertyDraw.ops[0].kind, FakeDrawTarget::Op::Fill);
  CHECK_EQ(qwertyDraw.ops[0].rect.x, panel.x);
  CHECK_EQ(qwertyDraw.ops[0].rect.y, panel.y);
  CHECK_EQ(qwertyDraw.ops[0].color, Color::LightGray);
}

void testSymbolKeyboardPages() {
  // `shifted` pages the symbols layers: page one ("?123") and page two ("#+=").
  const KeyboardLayout& page1 = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, true);
  const KeyboardLayout& page2 = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, true, true);
  CHECK(&page1 != &page2);
  CHECK(std::strcmp(page1.rows[3].keys[1].label, "#+=") == 0);   // shift slot pages forward
  CHECK(std::strcmp(page2.rows[3].keys[1].label, "123") == 0);   // ...and back
  CHECK(std::strcmp(page1.rows[3].keys[0].label, "ABC") == 0);   // mode slot exits to letters
  CHECK(std::strcmp(page2.rows[3].keys[0].label, "ABC") == 0);

  // The four English layers together cover every printable ASCII character.
  bool covered[128] = {};
  covered[' '] = true;  // the space key emits value 32 (QWERTY_KEY_SPACE)
  const KeyboardLayout* layers[] = {
      &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, false),
      &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, true, false),
      &page1,
      &page2,
  };
  for (const KeyboardLayout* layout : layers) {
    for (uint8_t row = 0; row < layout->rowCount; ++row) {
      for (uint8_t col = 0; col < layout->rows[row].count; ++col) {
        const char* out = layout->rows[row].keys[col].output;
        if (out && out[0] > 0 && out[1] == 0) covered[static_cast<int>(out[0])] = true;
      }
    }
  }
  for (int c = 0x20; c <= 0x7E; ++c) CHECK(covered[c]);
}

void testKeyboardLayoutVariants() {
  for (int id = 0; id <= static_cast<int>(KeyboardLayoutId::GreekEl); ++id) {
    for (int flags = 0; flags < 16; ++flags) {
      const auto layoutId = static_cast<KeyboardLayoutId>(id);
      const bool shifted = flags & 1, symbols = flags & 2, numbers = flags & 4, lang = flags & 8;
      const KeyboardLayout& layout = builtinKeyboardLayout(layoutId, shifted, symbols, numbers, lang);
      const bool hasCase = layoutId != KeyboardLayoutId::HebrewIl && layoutId != KeyboardLayoutId::ArabicAr;
      const bool hasLang = lang || id >= static_cast<int>(KeyboardLayoutId::CyrillicRu);
      CHECK_EQ(layout.rowCount, numbers && !symbols ? 5 : 4);
      CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_BACKSPACE).kind, KeyboardActivationKind::Delete);
      CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_ENTER).kind, KeyboardActivationKind::Submit);
      CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_MODE).kind, KeyboardActivationKind::Mode);
      CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_LANG).kind,
               hasLang ? KeyboardActivationKind::Language : KeyboardActivationKind::None);
      CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_SHIFT).kind,
               hasCase || symbols ? KeyboardActivationKind::Shift : KeyboardActivationKind::None);
      for (int width : {320, 480, 800}) {
        FakeDrawTarget draw;
        DeviceContext device = makeDevice(width, 800);
        InputSnapshot input;
        InteractionBuffer<64> interactions;
        Frame<64> frame(draw, device, input, interactions);
        QwertyKeyboardProps props;
        props.layout = layoutId;
        props.shifted = shifted;
        props.symbols = symbols;
        props.numberRow = numbers;
        props.langKey = lang;
        props.keyAction = 400;
        props.shiftAction = 401;
        props.modeAction = 402;
        props.langAction = 403;
        props.deleteAction = 404;
        props.okAction = 405;
        qwertyKeyboard(frame, Rect{0, 0, static_cast<int16_t>(width), 300}, props);
        size_t index = 0;
        for (uint8_t row = 0; row < layout.rowCount; ++row) {
          CHECK_EQ(layout.rows[row].insetUnits, 0);
          for (uint8_t col = 0; col < layout.rows[row].count; ++col, ++index) {
            const KeyboardKey& key = layout.rows[row].keys[col];
            CHECK(index < interactions.count());
            if (index >= interactions.count()) continue;
            const Interaction& hit = interactions.data()[index];
            CHECK_EQ(hit.value, key.value);
            CHECK(hit.rect.width >= 20);
            CHECK(hit.rect.height >= 28);
            InputSnapshot tap;
            tap.touchReleased = true;
            tap.touchX = hit.rect.x + hit.rect.width / 2;
            tap.touchY = hit.rect.y + hit.rect.height / 2;
            CHECK_EQ(interactions.route(tap).value, key.value);
            KeyboardNavigator nav;
            CHECK(nav.syncToValue(layout, key.value));
            CHECK_EQ(nav.logicalIndex(layout), static_cast<int16_t>(index)); // also catches duplicate IDs
            if (key.kind == KeyKind::Shift) {
              CHECK_EQ(row, symbols ? layout.rowCount - 1 : layout.rowCount - 2);
              if (!symbols) {
                CHECK(hasCase);
                CHECK_EQ(col, 0);
                CHECK_EQ(key.widthUnits, 3);
              } else {
                CHECK_EQ(key.widthUnits, 4);
              }
              CHECK_EQ(hit.action, 401);
            }
            if (key.kind == KeyKind::Lang) {
              CHECK_EQ(row, layout.rowCount - 1);
              CHECK_EQ(col, 1);
              CHECK_EQ(hit.action, 403);
            }
            if (key.kind == KeyKind::Delete) CHECK_EQ(key.widthUnits, 3);
            if (key.kind == KeyKind::Normal) CHECK_EQ(key.widthUnits, 2);
            if (key.kind == KeyKind::Normal || key.kind == KeyKind::Space) {
              char buffer[32] = {};
              KeyboardEntry entry;
              entry.attach(buffer, sizeof buffer);
              entry.layout = layoutId;
              entry.shifted = shifted;
              entry.symbols = symbols;
              entry.numberRow = numbers;
              CHECK(entry.key(key.value));
              CHECK(std::strcmp(buffer, keyboardOutputFor(layout, key.value)) == 0);
              const char* alt = keyboardAltOutputFor(layout, key.value);
              char expected[32];
              std::strcpy(expected, alt ? alt : keyboardOutputFor(layout, key.value));
              entry.clear(shifted);
              entry.symbols = symbols;
              CHECK(entry.key(key.value, true));
              CHECK(std::strcmp(buffer, expected) == 0);
            }
          }
        }
        CHECK_EQ(index, interactions.count());
      }
    }
  }
}

void testKeyboardEntry() {
  char buf[12] = "";
  KeyboardEntry kb;
  kb.attach(buf, sizeof buf, /*startShifted=*/true);

  // Shift auto-releases after one letter.
  CHECK(kb.key('H'));
  CHECK(!kb.shifted);
  CHECK(kb.key('i'));
  CHECK(std::strcmp(buf, "Hi") == 0);
  CHECK_EQ(kb.length(), 2u);

  // Space keys carry KeyKind::Space with a null layout output (they draw a
  // glyph, not a label) but must still insert a space.
  CHECK(kb.key(QWERTY_KEY_SPACE));
  CHECK(std::strcmp(buf, "Hi ") == 0);
  CHECK(kb.backspace());
  CHECK(std::strcmp(buf, "Hi") == 0);

  // Symbols: mode() enters, shift() pages, layers stay sticky across keys.
  kb.mode();
  CHECK(kb.symbols);
  CHECK(kb.key('1'));
  CHECK(kb.symbols);
  kb.shift();  // page two ("#+=")
  CHECK(kb.key('['));
  CHECK(std::strcmp(buf, "Hi1[") == 0);
  kb.mode();  // back to letters
  CHECK(!kb.symbols);
  CHECK(!kb.shifted);

  // Localized keys insert the layout's UTF-8 output, and backspace removes
  // the whole code point — the (char)value cast this replaces corrupted both.
  kb.layout = KeyboardLayoutId::SpanishEs;
  CHECK(kb.key(1201));  // ñ
  CHECK(std::strcmp(buf, "Hi1[\xc3\xb1") == 0);
  CHECK(kb.backspace());
  CHECK(std::strcmp(buf, "Hi1[") == 0);

  // Full buffer: append fails, contents stay intact and terminated.
  kb.attach(buf, 3);  // resumes from "Hi1[" truncated view: len clamps to cap-1
  CHECK_EQ(kb.length(), 2u);
  CHECK(!kb.key('x'));
  CHECK_EQ(kb.length(), 2u);

  // Unknown ids (shift/mode/delete key values) insert nothing.
  kb.attach(buf, sizeof buf);
  CHECK(!kb.key(QWERTY_KEY_MODE));
}

void testNumberRowLayouts() {
  // numberRow prepends a digit row to every letter layer; symbols ignore it.
  const KeyboardLayout& en = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, false, true);
  CHECK_EQ(en.rowCount, 5);
  CHECK(std::strcmp(en.rows[0].keys[0].output, "1") == 0);
  CHECK(std::strcmp(en.rows[0].keys[0].alt, "!") == 0);
  CHECK(std::strcmp(en.rows[1].keys[0].output, "q") == 0);

  // Shifted English swaps the digit/symbol pairs (symbol primary, digit alt).
  const KeyboardLayout& enShift = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, true, false, true);
  CHECK_EQ(enShift.rowCount, 5);
  CHECK(std::strcmp(enShift.rows[0].keys[0].output, "!") == 0);
  CHECK(std::strcmp(enShift.rows[0].keys[0].alt, "1") == 0);
  CHECK(std::strcmp(enShift.rows[1].keys[0].output, "Q") == 0);

  // Localized letter layers gain the same digit row.
  const KeyboardLayout& fr = builtinKeyboardLayout(KeyboardLayoutId::AzertyFr, false, false, true);
  CHECK_EQ(fr.rowCount, 5);
  CHECK(std::strcmp(fr.rows[1].keys[0].output, "a") == 0);

  // Symbols pages already carry digits: numberRow is a no-op there.
  CHECK_EQ(builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, true, true).rowCount, 4);

  // Alt lookup: digit ids resolve to their long-press symbol; letters flip
  // case (see testKeyboardAltCaseFlip); non-normal keys return nullptr.
  CHECK(std::strcmp(keyboardAltOutputFor(en, '1'), "!") == 0);
  CHECK(std::strcmp(keyboardAltOutputFor(en, 'q'), "Q") == 0);
  CHECK(keyboardAltOutputFor(en, QWERTY_KEY_BACKSPACE) == nullptr);
}

void testKeyboardEntryLongPressAlt() {
  char buf[8] = "";
  KeyboardEntry kb;
  kb.numberRow = true;
  kb.attach(buf, sizeof buf);

  CHECK(kb.key('1'));
  CHECK(kb.key('1', /*longPress=*/true));  // alt output
  CHECK(std::strcmp(buf, "1!") == 0);

  // Letters without an explicit alt flip case on long-press.
  CHECK(kb.key('q', /*longPress=*/true));
  CHECK(std::strcmp(buf, "1!Q") == 0);
}

void testKeyboardAltCaseFlip() {
  const KeyboardLayout& en = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn);
  CHECK(std::strcmp(keyboardAltOutputFor(en, 'q'), "Q") == 0);
  const KeyboardLayout& enShift = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, true);
  CHECK(std::strcmp(keyboardAltOutputFor(enShift, 'Q'), "q") == 0);
  // Non-letters without an explicit alt still have none; special keys never do.
  const KeyboardLayout& sym = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, true);
  CHECK(keyboardAltOutputFor(sym, '/') == nullptr);
  CHECK(keyboardAltOutputFor(en, QWERTY_KEY_BACKSPACE) == nullptr);

  // The flip follows the letter a key types, not its id. ü, ß and ö keep ids
  // 1101..1103, the code points of Cyrillic э, ю and я, and a held German key
  // used to type Э, Ю and Я.
  const auto same = [](const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; };
  KeyboardLayoutBuffer buffer;
  for (const bool compact : {false, true}) {
    const KeyboardLayout& de = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::QwertzDe)
                                       : builtinKeyboardLayout(KeyboardLayoutId::QwertzDe);
    CHECK(same(keyboardAltOutputFor(de, 1101), "\xc3\x9c"));  // ü -> Ü
    CHECK(same(keyboardAltOutputFor(de, 1103), "\xc3\x96"));  // ö -> Ö
    CHECK(same(keyboardAltOutputFor(de, 1104), "\xc3\x84"));  // ä -> Ä
    CHECK(keyboardAltOutputFor(de, 1102) == nullptr);          // ß has no capital here
    CHECK(same(keyboardAltOutputFor(de, 'z'), "Z"));
    const KeyboardLayout& deShift = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::QwertzDe, true)
                                            : builtinKeyboardLayout(KeyboardLayoutId::QwertzDe, true);
    CHECK(same(keyboardAltOutputFor(deShift, 1151), "\xc3\xbc"));  // Ü -> ü
    const KeyboardLayout& es = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::SpanishEs)
                                       : builtinKeyboardLayout(KeyboardLayoutId::SpanishEs);
    CHECK(same(keyboardAltOutputFor(es, 1201), "\xc3\x91"));  // ñ -> Ñ
    const KeyboardLayout& ru = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::CyrillicRu)
                                       : builtinKeyboardLayout(KeyboardLayoutId::CyrillicRu);
    CHECK(same(keyboardAltOutputFor(ru, 0x439), "\xd0\x99"));  // й -> Й
    CHECK(same(keyboardAltOutputFor(ru, 0x44F), "\xd0\xaf"));  // я -> Я
    // The Cyrillic letters outside А-я have capitals too: ї, і and є, ў.
    const KeyboardLayout& uk = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::CyrillicUk)
                                       : builtinKeyboardLayout(KeyboardLayoutId::CyrillicUk);
    CHECK(same(keyboardAltOutputFor(uk, 0x457), "\xd0\x87"));  // ї -> Ї
    CHECK(same(keyboardAltOutputFor(uk, 0x456), "\xd0\x86"));  // і -> І
    const KeyboardLayout& beShift = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::CyrillicBe, true)
                                            : builtinKeyboardLayout(KeyboardLayoutId::CyrillicBe, true);
    CHECK(same(keyboardAltOutputFor(beShift, 0x40E), "\xd1\x9e"));  // Ў -> ў
    CHECK(keyboardAltOutputFor(beShift, '\'') == nullptr);          // the apostrophe key has no case
    const KeyboardLayout& el = compact ? buildKeyboardLayout(buffer, KeyboardLayoutId::GreekEl)
                                       : builtinKeyboardLayout(KeyboardLayoutId::GreekEl);
    CHECK(same(keyboardAltOutputFor(el, 0x3C1), "\xce\xa1"));  // ρ -> Ρ
    CHECK(keyboardAltOutputFor(el, 0x3C2) == nullptr);          // ς has no capital
  }
}

void testTouchTapQueue() {
  TouchTapQueue<2> taps;
  CHECK(taps.empty());
  CHECK(taps.push(10, 20));
  CHECK(taps.push(30, 40));
  CHECK_EQ(taps.size(), 2u);

  // Full queues retain current input and report that the oldest tap dropped.
  CHECK(!taps.push(50, 60));
  CHECK(taps.overflowed());
  int16_t x = 0;
  int16_t y = 0;
  CHECK(taps.pop(x, y));
  CHECK_EQ(x, 30);
  CHECK_EQ(y, 40);
  CHECK(taps.pop(x, y));
  CHECK_EQ(x, 50);
  CHECK_EQ(y, 60);
  CHECK(!taps.pop(x, y));

  taps.clear();
  CHECK(taps.empty());
  CHECK(!taps.overflowed());
}

void testKeyboardNavigatorAndActivation() {
  const KeyboardLayout& layout = builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, false, true);
  KeyboardNavigator nav;
  CHECK_EQ(nav.logicalIndex(layout), 0);
  CHECK_EQ(nav.selected(layout)->value, '1');

  nav.moveCol(layout, -1);
  CHECK_EQ(nav.col(), 9);  // wraps within the ten-key digit row
  nav.moveRow(layout, 1);
  CHECK_EQ(nav.row(), 1);
  CHECK_EQ(nav.col(), 9);  // same-width row preserves the column
  nav.moveRow(layout, 1);
  CHECK_EQ(nav.row(), 2);
  CHECK_EQ(nav.col(), 8);  // proportional mapping: ten columns -> nine
  CHECK(nav.syncToValue(layout, QWERTY_KEY_SPACE));
  CHECK_EQ(nav.selected(layout)->kind, KeyKind::Space);
  CHECK(nav.logicalIndex(layout) >= 0);

  KeyboardActivation activation = keyboardActivationFor(layout, 'q');
  CHECK_EQ(activation.kind, KeyboardActivationKind::Text);
  CHECK(std::strcmp(activation.text, "q") == 0);
  activation = keyboardActivationFor(layout, 'q', /*longPress=*/true);
  CHECK_EQ(activation.kind, KeyboardActivationKind::Text);
  CHECK(std::strcmp(activation.text, "Q") == 0);
  CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_SHIFT).kind, KeyboardActivationKind::Shift);
  CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_MODE).kind, KeyboardActivationKind::Mode);
  CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_BACKSPACE).kind, KeyboardActivationKind::Delete);
  CHECK_EQ(keyboardActivationFor(layout, QWERTY_KEY_ENTER).kind, KeyboardActivationKind::Submit);
  CHECK_EQ(keyboardActivationFor(layout, 32000).kind, KeyboardActivationKind::None);

  const char utf8[] = "a\xc3\xb1z";
  CHECK_EQ(utf8NextBoundary(utf8, 4, 0), 1u);
  CHECK_EQ(utf8NextBoundary(utf8, 4, 1), 3u);
  CHECK_EQ(utf8PreviousBoundary(utf8, 4, 3), 1u);
  CHECK_EQ(utf8PreviousBoundary(utf8, 4, 4), 3u);
}

void testTouchHoldRouter() {
  InteractionBuffer<8> interactions;
  const auto rebuild = [&] {
    interactions.clear();
    interactions.addInteraction(Interaction{Rect{10, 10, 40, 40}, 1, 'q',
                                            static_cast<uint16_t>(InputTouch | InputLongPress), StateNormal, 0});
    interactions.addInteraction(Interaction{Rect{60, 10, 40, 40}, 1, QWERTY_KEY_BACKSPACE,
                                            static_cast<uint16_t>(InputTouch | InputLongPress), StateNormal, 0});
  };
  rebuild();

  TouchHoldRouter router;

  // Quick tap: no hold event while down, tap release dispatches once.
  auto r = router.update(interactions, true, 20, 20, false, 0, 0, true, 1000);
  CHECK(!r.event);
  CHECK(r.activeChanged);
  r = router.update(interactions, false, 0, 0, true, 20, 20, false, 1100);
  CHECK_EQ(r.event.value, 'q');
  CHECK(!r.event.longPress);

  // A touch-down repaint can start rebuilding the next frame before the
  // finger releases. The release must continue routing against the complete
  // published table while that rebuild is in progress; callers should not
  // disable input between beginPublishCycle() and publish().
  interactions.publish();
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 1200);
  CHECK(r.activeChanged);
  interactions.beginPublishCycle();
  rebuild();
  r = router.update(interactions, false, 0, 0, true, 20, 20, false, 1300);
  CHECK_EQ(r.event.value, 'q');
  CHECK(!r.event.longPress);
  interactions.publish();

  // Hold past the threshold: long-press fires exactly once at threshold and
  // the timer must NOT re-arm on later frames (the repeat bug), and the real
  // release is swallowed.
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 2000);
  CHECK(!r.event);
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 2360);
  CHECK_EQ(r.event.value, 'q');
  CHECK(r.event.longPress);
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 2800);
  CHECK(!r.event);
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 3300);
  CHECK(!r.event);
  r = router.update(interactions, false, 0, 0, true, 20, 20, false, 3400);
  CHECK(!r.event);  // swallowed

  // Delete key uses the longer threshold.
  r = router.update(interactions, true, 70, 20, false, 0, 0, true, 4000);
  r = router.update(interactions, true, 70, 20, false, 0, 0, true, 4500);
  CHECK(!r.event);  // 500ms < 900ms override
  r = router.update(interactions, true, 70, 20, false, 0, 0, true, 4950);
  CHECK_EQ(r.event.value, QWERTY_KEY_BACKSPACE);
  CHECK(r.event.longPress);
  router.reset();

  // Sliding onto another key restarts the hold timer.
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 6000);
  r = router.update(interactions, true, 70, 20, false, 0, 0, true, 6300);
  CHECK(r.activeChanged);
  r = router.update(interactions, true, 70, 20, false, 0, 0, true, 6500);
  CHECK(!r.event);  // only 200ms on the new key
  router.reset();

  // Contact drifting into a swipe clears the active highlight.
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 7000);
  CHECK(interactions.activeIndex() >= 0);
  r = router.update(interactions, false, 0, 0, false, 0, 0, false, 7100);
  CHECK(r.activeChanged);
  CHECK(interactions.activeIndex() < 0);

  // Release drifting off the pressed key (within tap slop) still dispatches
  // the key the press landed on — finger occlusion drops releases low.
  r = router.update(interactions, true, 20, 20, false, 0, 0, true, 8000);
  r = router.update(interactions, false, 0, 0, true, 20, 55, false, 8100);  // below the key
  CHECK_EQ(r.event.value, 'q');
  CHECK(!r.event.longPress);
}

void testKeyboardBottomHitOverflow() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;

  const auto hitBottomFor = [&](const int16_t overflow, const int16_t value) {
    InteractionBuffer<48> interactions;
    Frame<48> frame(draw, device, input, interactions);
    KeyboardProps props;
    props.layout = &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn);
    props.keyAction = 77;
    props.bottomHitOverflow = overflow;
    keyboard(frame, Rect{0, 0, 480, 200}, props);
    for (size_t i = 0; i < interactions.count(); ++i) {
      const Interaction& it = interactions.data()[i];
      if (it.value == value) return it.rect.bottom();
    }
    return static_cast<int16_t>(-1);
  };

  // The overflow extends only the last row's hit band.
  CHECK_EQ(hitBottomFor(20, QWERTY_KEY_ENTER), hitBottomFor(0, QWERTY_KEY_ENTER) + 20);
  CHECK_EQ(hitBottomFor(20, 'q'), hitBottomFor(0, 'q'));
}

void testHeaderLeadingButton() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  HeaderProps props;
  props.title = "Settings";
  props.centered = true;
  props.borderEdges = EdgeBottom;
  props.leadingIcon = lucideDeleteIcon28();  // any bitmap works as the icon
  props.leadingAction = 500;
  header(frame, Rect{0, 0, 240, 44}, props);

  // The leading button registers its action and draws the icon.
  CHECK_EQ(interactions.count(), 1u);
  CHECK_EQ(interactions.data()[0].action, 500);
  CHECK(interactions.data()[0].rect.width >= 36);
  CHECK(draw.countKind(FakeDrawTarget::Op::Bitmap) >= 1u);

  // Without a leading action the header registers nothing.
  InteractionBuffer<8> plain;
  Frame<8> plainFrame(draw, device, input, plain);
  HeaderProps bare;
  bare.title = "Settings";
  header(plainFrame, Rect{0, 0, 240, 44}, bare);
  CHECK_EQ(plain.count(), 0u);
}

void testScreenKeyboardUsesResponsiveHeight() {
  FakeDrawTarget draw;
  DeviceContext device{800, 480};
  InputSnapshot input;
  InteractionBuffer<40> interactions;
  Frame<40> frame(draw, device, input, interactions);
  ThemeTokens theme;
  Screen<40> screen(frame, theme);

  QwertyKeyboardProps keyboard;
  keyboard.keyAction = 400;
  keyboard.shiftAction = 401;
  keyboard.modeAction = 402;
  keyboard.deleteAction = 403;
  keyboard.okAction = 404;
  screen.qwertyKeyboard(keyboard, 0, LayoutAnchor::Bottom);

  CHECK_EQ(interactions.count(), 31u);
  CHECK_EQ(interactions.data()[0].rect.y, 234);
  CHECK_EQ(interactions.data()[0].rect.height, 56);
  CHECK(interactions.data()[30].rect.bottom() <= device.height);

  FakeDrawTarget numberDraw;
  InteractionBuffer<64> numberInteractions;
  Frame<64> numberFrame(numberDraw, device, input, numberInteractions);
  Screen<64> numberScreen(numberFrame, theme);
  QwertyKeyboardProps numberKeyboard;
  numberKeyboard.keyAction = 400;
  numberKeyboard.numberRow = true;
  numberScreen.qwertyKeyboard(numberKeyboard, 0, LayoutAnchor::Bottom);
  CHECK_EQ(numberInteractions.count(), 41u);
  CHECK_EQ(numberInteractions.data()[0].rect.y, 172);
  CHECK_EQ(numberInteractions.data()[0].rect.height, 56);
}

void testKeyboardFullSizeHighlight() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(480, 800);
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);
  const KeyboardKey key{"1", "1", KeyKind::Normal, StateNormal, '1', 1, true, "!"};
  const KeyboardRow row{&key, 1, 0};
  const KeyboardLayout layout{&row, 1};
  KeyboardProps props;
  props.layout = &layout;
  props.keyAction = 1;
  props.padding = Insets{};
  props.selectedIndex = -1;
  props.background = Paint::none();
  const Rect keyRect{100, 100, 100, 80};
  Rect normalHint{};
  Rect primaryLabel{};
  for (int phase = 0; phase < 3; ++phase) {
    draw.opCount = 0;
    if (phase == 1) props.selectedIndex = 0;
    if (phase == 2) {
      props.selectedIndex = -1;
      InputSnapshot press;
      press.touchPressed = true;
      press.touchX = 150;
      press.touchY = 175; // below the visible highlight, inside the full key
      interactions.routePublished(press);
      CHECK(interactions.activeIndex() >= 0);
    }
    interactions.beginPublishCycle();
    keyboard(frame, keyRect, props);
    interactions.publish();
    CHECK_EQ(interactions.data()[0].rect.height, 80);
    CHECK_EQ(draw.ops[0].kind, FakeDrawTarget::Op::Fill);
    CHECK_EQ(draw.ops[0].color, phase == 0 ? Color::White : Color::Black);
    CHECK_EQ(draw.ops[0].rect.height, 80);
    CHECK_EQ(draw.ops[0].rect.y, keyRect.y);
    CHECK_EQ(draw.ops[0].rect.y + draw.ops[0].rect.height / 2, keyRect.y + keyRect.height / 2);
    CHECK_EQ(draw.ops[0].rect.width, 100);
    int labels = 0;
    for (size_t i = 0; i < draw.opCount; ++i) {
      const auto& op = draw.ops[i];
      if (op.kind != FakeDrawTarget::Op::Text) continue;
      ++labels;
      if (labels == 1) primaryLabel = op.rect;
      if (labels == 2) {
        CHECK_EQ(keyRect.right() - op.rect.right(), 10);
        CHECK_EQ(op.rect.y, keyRect.y + 6);
        CHECK_EQ(op.color, phase == 0 ? Color::Black : Color::White);
        if (phase == 0) normalHint = op.rect;
        CHECK_EQ(op.rect.x, normalHint.x);
        CHECK_EQ(op.rect.y, normalHint.y);
        CHECK_EQ(op.rect.width, normalHint.width);
        CHECK_EQ(op.rect.height, normalHint.height);
      }
    }
    CHECK_EQ(labels, 2);
    CHECK_EQ(primaryLabel.y, static_cast<int16_t>(keyRect.y + (keyRect.height - draw.lineH) / 2));
    CHECK_EQ(primaryLabel.height, draw.lineH);
  }
  InputSnapshot release;
  release.touchReleased = true;
  release.touchX = 150;
  release.touchY = 175;
  CHECK_EQ(interactions.routePublished(release).value, '1');
}

void testCompactKeyboardAltLabelStaysInsideKey() {
  FakeDrawTarget draw;
  draw.lineH = 36;
  draw.fontLineH[FONT_SLOT_SMALL] = 11;
  DeviceContext device = makeDevice(480, 800);
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);
  const KeyboardKey key{"1", "1", KeyKind::Normal, StateNormal, '1', 1, true, "!"};
  const KeyboardRow row{&key, 1, 0};
  const KeyboardLayout layout{&row, 1};
  KeyboardProps props;
  props.layout = &layout;
  props.keyAction = 1;
  props.padding = Insets{};
  props.altText.font = FONT_SLOT_SMALL;

  keyboard(frame, Rect{100, 100, 100, 56}, props);

  Rect primaryLabel{};
  Rect altHint{};
  int labels = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Text) continue;
    if (labels++ == 0) {
      primaryLabel = op.rect;
    } else {
      altHint = op.rect;
    }
  }
  CHECK_EQ(labels, 2);
  CHECK_EQ(primaryLabel.height, draw.lineH);
  CHECK_EQ(primaryLabel.x + primaryLabel.width / 2, 144);
  CHECK(primaryLabel.y >= altHint.bottom() + 4);
  CHECK(primaryLabel.y >= 100);
  CHECK(primaryLabel.bottom() <= 156);

  draw.opCount = 0;
  const KeyboardKey letterKey{"e",  "e", KeyKind::Normal, StateNormal, 'e', 1,
                              true, "é"};
  const KeyboardRow letterRow{&letterKey, 1, 0};
  const KeyboardLayout letterLayout{&letterRow, 1};
  props.layout = &letterLayout;
  keyboard(frame, Rect{100, 100, 100, 56}, props);
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto &op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Text)
      continue;
    CHECK_EQ(op.rect.x + op.rect.width / 2, 150);
    break;
  }

  draw.opCount = 0;
  props.layout = &layout;
  props.altLabelGap = -10;
  keyboard(frame, Rect{100, 100, 100, 56}, props);
  labels = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto &op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Text)
      continue;
    if (labels++ == 0) {
      primaryLabel = op.rect;
    } else {
      altHint = op.rect;
    }
  }
  CHECK_EQ(labels, 2);
  CHECK(primaryLabel.y >= altHint.bottom());
}

void testQwertyKeyboardSpacingOverrides() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(480, 800);
  InputSnapshot input;
  InteractionBuffer<64> interactions;
  Frame<64> frame(draw, device, input, interactions);
  QwertyKeyboardProps props;
  props.keyAction = 1;
  props.numberRow = true;
  props.padding = Insets{};
  props.altHintRightPadding = 6;
  props.altLabelGap = 2;
  props.digitLabelOffsetX = 3;
  props.background = Paint::none();

  qwertyKeyboard(frame, Rect{0, 0, 480, 400}, props);

  Rect firstKey{};
  Rect primaryLabel{};
  Rect altHint{};
  int labels = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto &op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && firstKey.empty())
      firstKey = op.rect;
    if (op.kind != FakeDrawTarget::Op::Text || labels >= 2)
      continue;
    if (labels++ == 0) {
      primaryLabel = op.rect;
    } else {
      altHint = op.rect;
    }
  }
  CHECK_EQ(labels, 2);
  CHECK_EQ(primaryLabel.x + primaryLabel.width / 2,
           firstKey.x + firstKey.width / 2 + 3);
  CHECK_EQ(firstKey.right() - altHint.right(), 6);
  CHECK(primaryLabel.y >= altHint.bottom() + 2);
}

void testKeyboardTypography() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(480, 800);
  InputSnapshot input;
  InteractionBuffer<64> interactions;
  Frame<64> frame(draw, device, input, interactions);
  QwertyKeyboardProps props;
  props.numberRow = true;
  props.labelText.font = FONT_SLOT_TITLE;
  props.controlText.font = FONT_SLOT_BODY;
  props.spaceLabel = "Space";
  props.keyAction = 1;
  qwertyKeyboard(frame, Rect{0, 400, 480, 400}, props);
  int letters = 0, controls = 0, alternates = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Text) continue;
    if (op.font == FONT_SLOT_TITLE) ++letters;
    if (op.font == FONT_SLOT_BODY) ++controls;
    if (op.font == FONT_SLOT_SMALL) ++alternates;
  }
  CHECK_EQ(letters, 36); // 26 letters plus 10 digits
  CHECK_EQ(controls, 3);  // mode, Space, OK; Shift is an icon
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Bitmap), 2u);  // Shift and Delete
  CHECK_EQ(alternates, 10);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), interactions.count());
}

void testResponsiveKeyboardSizing() {
  CHECK_EQ(keyboardPreferredHeight(320, 4), 162);
  CHECK_EQ(keyboardPreferredHeight(480, 4), 250);
  CHECK_EQ(keyboardPreferredHeight(480, 5), 312);
  CHECK_EQ(keyboardPreferredHeight(800, 5), 312);
  CHECK_EQ(keyboardPreferredHeight(480, 5, Insets{4, 4, 4, 4}, 6, 28, 10), 287);
  for (int id = 0; id <= static_cast<int>(KeyboardLayoutId::GreekEl); ++id) {
    for (int flags = 0; flags < 8; ++flags) {
      FakeDrawTarget draw;
      DeviceContext device = makeDevice(480, 800);
      InputSnapshot input;
      InteractionBuffer<64> interactions;
      Frame<64> frame(draw, device, input, interactions);
      ThemeTokens theme;
      Screen<64> screen(frame, theme);
      screen.setContentMargin(Insets{20, 30, 20, 30});
      QwertyKeyboardProps props;
      props.keyAction = 1;
      props.layout = static_cast<KeyboardLayoutId>(id);
      props.shifted = flags & 1;
      props.symbols = flags & 2;
      props.numberRow = flags & 4;
      screen.qwertyKeyboard(props, 0, LayoutAnchor::Bottom);
      const int rows = props.numberRow && !props.symbols ? 5 : 4;
      const int height = rows == 5 ? 312 : 250;
      const int rowHeight = 56;
      CHECK_EQ(screen.contentRect().bottom(), 780 - height);
      CHECK_EQ(screen.contentRect().x, 30); // other content keeps its margins
      CHECK_EQ(screen.contentRect().width, 420);
      CHECK(interactions.data()[0].rect.x >= props.padding.left);
      CHECK_EQ(interactions.data()[0].rect.y, 780 - height + props.padding.top);
      CHECK_EQ(interactions.data()[0].rect.height, rowHeight);
      const auto& layout = builtinKeyboardLayout(props.layout, props.shifted, props.symbols, props.numberRow);
      const auto& secondRow = interactions.data()[layout.rows[0].count];
      CHECK_EQ(secondRow.rect.y - interactions.data()[0].rect.bottom(), 6);
      for (size_t i = 0; i < interactions.count(); ++i) {
        const auto& hit = interactions.data()[i];
        CHECK_EQ(hit.rect.height, rowHeight);
        CHECK(hit.rect.width >= props.minTouchSize);  // including twelve-column international rows
        CHECK(hit.rect.x >= 0 && hit.rect.right() <= 480);
        // The extra vertical space belongs to the key, including near its edges.
        for (int y : {hit.rect.y + 2, hit.rect.bottom() - 3}) {
          InputSnapshot tap;
          tap.touchReleased = true;
          tap.touchX = hit.rect.x + hit.rect.width / 2;
          tap.touchY = static_cast<int16_t>(y);
          CHECK_EQ(interactions.route(tap).value, hit.value);
        }
      }
    }
  }
  // Generic layouts use their actual row count and respect hardware safe areas.
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(500, 820);
  device.safeArea = Insets{10, 10, 10, 10};
  InputSnapshot input;
  InteractionBuffer<64> interactions;
  Frame<64> frame(draw, device, input, interactions);
  ThemeTokens theme;
  Screen<64> screen(frame, theme);
  KeyboardProps props;
  props.layout = &builtinKeyboardLayout(KeyboardLayoutId::QwertyEn, false, false, true);
  props.keyAction = 1;
  screen.keyboard(props, 0, LayoutAnchor::Bottom);
  CHECK_EQ(screen.contentRect().bottom(), 810 - 312);
  CHECK_EQ(interactions.data()[0].rect.height, 56);
  CHECK(interactions.data()[0].rect.x >= 10);
  CHECK(interactions.data()[9].rect.right() <= 490);

  FakeDrawTarget shortDraw;
  DeviceContext shortDevice = makeDevice(800, 300);
  InteractionBuffer<64> shortInteractions;
  Frame<64> shortFrame(shortDraw, shortDevice, input, shortInteractions);
  Screen<64> shortScreen(shortFrame, theme);
  shortScreen.keyboard(props, 0, LayoutAnchor::Bottom);
  CHECK_EQ(shortScreen.contentRect().bottom(), 100);
  CHECK_EQ(shortInteractions.data()[0].rect.height, 33);
}

void testScreenContentMarginCoordinateSpaces() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(100, 100);
  device.safeArea = Insets{10, 8, 6, 4};
  InputSnapshot input;
  InteractionBuffer<1> interactions;
  Frame<1> frame(draw, device, input, interactions);
  ThemeTokens theme;
  Screen<1> screen(frame, theme);

  // Regular content margins remain relative to the safe rectangle.
  screen.setContentMargin(Insets{20, 18, 16, 14});
  Rect content = screen.contentRect();
  CHECK_EQ(content.x, 18);
  CHECK_EQ(content.y, 30);
  CHECK_EQ(content.width, 56);
  CHECK_EQ(content.height, 48);

  // Screen-relative margins reserve the requested physical edge bands without
  // applying the safe-area insets twice.
  screen.setContentMarginFromScreen(Insets{20, 18, 16, 14});
  content = screen.contentRect();
  CHECK_EQ(content.x, 14);
  CHECK_EQ(content.y, 20);
  CHECK_EQ(content.width, 68);
  CHECK_EQ(content.height, 64);

  // Reservations contained entirely under the bezel leave the safe rectangle
  // unchanged.
  screen.setContentMarginFromScreen(Insets{5, 7, 3, 2});
  content = screen.contentRect();
  CHECK_EQ(content.x, 4);
  CHECK_EQ(content.y, 10);
  CHECK_EQ(content.width, 88);
  CHECK_EQ(content.height, 84);
}

void testEReaderChromeMenusAndPanels() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(300, 400);
  InputSnapshot input;
  InteractionBuffer<24> interactions;
  Frame<24> frame(draw, device, input, interactions);

  const TapZone zones[3] = {
      {Rect{0, 0, 100, 400}, 400, -1, InputTouch, StateNormal, true},
      {Rect{100, 0, 100, 400}, 401, 0, InputTouch, StateNormal, true},
      {Rect{200, 0, 100, 400}, 402, 1, InputTouch, StateNormal, true},
  };
  TapZonesProps tapProps;
  tapProps.zones = zones;
  tapProps.count = 3;
  tapProps.swipeLeft = 403;
  tapProps.swipeRight = 404;
  tapZones(frame, Rect{0, 0, 300, 400}, tapProps);

  ReaderChromeProps chrome;
  chrome.top.title = "Chapter";
  chrome.top.text.maxLines = 1;
  chrome.bottom.trailing = "42%";
  chrome.bottom.text.maxLines = 1;
  readerChrome(frame, Rect{0, 0, 300, 400}, chrome);

  const DialogOption options[2] = {{"Open", 405, 0, StateNormal, true}, {"Delete", 406, 0, StateNormal, true}};
  ContextMenuProps menu;
  menu.title = "Book";
  menu.options = options;
  menu.optionCount = 2;
  contextMenu(frame, Rect{40, 80, 220, 140}, menu);

  ToastProps toastProps;
  toastProps.message = "Saved";
  toast(frame, Rect{0, 0, 300, 400}, toastProps);

  MessagePanelProps panel;
  panel.title = "No books";
  panel.message = "Add files to the SD card.";
  panel.actionLabel = "Retry";
  panel.action = 407;
  messagePanel(frame, Rect{30, 120, 240, 160}, panel);

  CHECK_EQ(interactions.count(), 8u);
  CHECK_EQ(interactions.data()[0].action, 400);
  CHECK_EQ(interactions.data()[3].action, 403);
  CHECK_EQ(interactions.data()[4].action, 404);
  CHECK_EQ(interactions.data()[7].action, 407);
  CHECK(draw.countKind(FakeDrawTarget::Op::Fill) > 0);
  CHECK(draw.countKind(FakeDrawTarget::Op::Text) >= 6);
}

void testEReaderBookSurfaces() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(320, 240);
  InputSnapshot input;
  InteractionBuffer<24> interactions;
  Frame<24> frame(draw, device, input, interactions);

  BookCardProps card;
  card.title = "A Long Book Title";
  card.author = "Author";
  card.meta = "42% read";
  card.action = 500;
  card.value = 9;
  card.titleText.maxLines = 2;
  card.authorText.maxLines = 1;
  card.metaText.maxLines = 1;
  card.progress = 42;
  bookCard(frame, Rect{0, 0, 320, 96}, card);

  const CoverGridItem items[4] = {
      {"One", {}, {}, StateNormal, 1, true},
      {"Two", {}, {}, StateNormal, 2, true},
      {"Three", {}, {}, StateNormal, 3, true},
      {"Four", {}, {}, StateNormal, 4, true},
  };
  CoverGridProps grid;
  grid.items = items;
  grid.count = 4;
  grid.action = 501;
  grid.columns = 2;
  grid.rowHeight = 120;
  grid.coverSize = Size{48, 72};
  grid.labelHeight = 18;
  coverGrid(frame, Rect{0, 104, 220, 132}, grid);

  CHECK_EQ(interactions.count(), 3u);  // one card + two visible grid cells
  CHECK_EQ(interactions.data()[0].action, 500);
  CHECK_EQ(interactions.data()[1].action, 501);
  CHECK_EQ(interactions.data()[2].value, 2);
  bool sawLargeCover = false;
  bool sawCoverAlignedProgress = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Fill) continue;
    if (op.rect.x == 8 && op.rect.y == 6 && op.rect.width == 62 && op.rect.height == 84) {
      sawLargeCover = true;
    }
    if (op.rect.x == 84 && op.rect.y == 86 && op.rect.height == 4) {
      sawCoverAlignedProgress = true;
    }
  }
  CHECK(sawLargeCover);
  CHECK(sawCoverAlignedProgress);
  CHECK(draw.countKind(FakeDrawTarget::Op::Text) >= 5);
  CHECK(draw.countKind(FakeDrawTarget::Op::Fill) >= 5);
}

void testBookCardCenteredTextAndProgressLabel() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(320, 240);
  InputSnapshot input;
  InteractionBuffer<24> interactions;
  Frame<24> frame(draw, device, input, interactions);
  BookCardProps card;
  card.title = "Title";
  card.author = "Author";
  card.coverSize = Size{62, 140};
  card.centerTextOnCover = true;
  card.progress = 42;
  card.progressLabel = "42%";
  card.action = 502;
  bookCard(frame, Rect{0, 0, 320, 160}, card);
  int textCount = 0;
  bool sawBar = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Text) {
      CHECK_EQ(op.rect.x, 84);
      if (textCount == 0) CHECK_EQ(op.rect.y, 66);
      if (textCount == 1) CHECK_EQ(op.rect.y, 82);
      if (textCount == 2) {
        CHECK_EQ(op.rect.y, 138);
        CHECK_EQ(op.rect.width, 18);
        CHECK_EQ(op.rect.height, 12);
      }
      ++textCount;
    }
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.x == 110 && op.rect.y == 142 &&
        op.rect.width == 202 && op.rect.height == 4) sawBar = true;
  }
  CHECK_EQ(textCount, 3);
  CHECK(sawBar);
  CHECK_EQ(interactions.count(), 1u);
  CHECK_EQ(interactions.data()[0].action, 502);
}

void testSpaceBetweenLayouts() {
  for (const int width : {300, 301}) {
    for (const int count : {1, 4, 5}) {
      FakeDrawTarget draw;
      DeviceContext device = makeDevice(480, 800);
      InputSnapshot input;
      InteractionBuffer<8> interactions;
      Frame<8> frame(draw, device, input, interactions);
      TabItem items[5]{};
      Rect icons[5]{};
      for (int i = 0; i < count; ++i) items[i].value = 10 + i;
      TabBarProps tabs;
      tabs.tabs = items;
      tabs.count = count;
      tabs.action = 501;
      tabs.layout = TabBarLayout::SpaceBetween;
      tabs.distributedSlotWidth = 44;
      tabs.iconSize = 32;
      tabs.iconPainterUserData = icons;
      tabs.iconPainter = [](DrawTarget&, Rect rect, const TabItem&, uint8_t index, void* user) {
        static_cast<Rect*>(user)[index] = rect;
        return true;
      };
      tabBar(frame, Rect{10, 20, static_cast<int16_t>(width), 56}, tabs);
      CHECK_EQ(interactions.count(), static_cast<size_t>(count));
      for (int i = 0; i < count; ++i) {
        const int x = 10 + (count > 1 ? i * (width - 44) / (count - 1) : (width - 44) / 2);
        CHECK_EQ(icons[i].x, x + 6);
        CHECK_EQ(interactions.data()[i].value, 10 + i);
        InputSnapshot tap;
        tap.touchReleased = true;
        tap.touchX = icons[i].x + 16;
        tap.touchY = icons[i].y + 16;
        CHECK_EQ(interactions.route(tap).value, 10 + i);
      }
    }
    FakeDrawTarget draw;
    DeviceContext device = makeDevice(480, 800);
    InputSnapshot input;
    InteractionBuffer<8> interactions;
    Frame<8> frame(draw, device, input, interactions);
    CoverGridItem items[6]{};
    Rect covers[6]{};
    for (int i = 0; i < 6; ++i) items[i] = coverGridItem(nullptr, i + 1);
    CoverGridProps grid;
    grid.items = items;
    grid.count = 6;
    grid.columns = 3;
    grid.action = 502;
    grid.columnLayout = CoverGridColumnLayout::SpaceBetween;
    grid.coverSize = Size{60, 90};
    grid.cellInset = Insets{6, 6, 6, 6};
    grid.rowHeight = 102;
    grid.rowGap = 8;
    grid.labelHeight = 0;
    grid.coverPainterUserData = covers;
    grid.coverPainter = [](DrawTarget&, Rect rect, const CoverGridItem&, uint16_t index, void* user) {
      static_cast<Rect*>(user)[index] = rect;
      return true;
    };
    coverGrid(frame, Rect{10, 100, static_cast<int16_t>(width), 212}, grid);
    CHECK_EQ(interactions.count(), 6u);
    CHECK_EQ(covers[0].x, 16);
    CHECK_EQ(covers[2].right(), 10 + width - 6);
    CHECK_EQ(covers[3].x, covers[0].x);
    CHECK_EQ(covers[5].right(), covers[2].right());
    CHECK_EQ(covers[3].y - covers[0].y, 110);
    for (int i = 0; i < 6; ++i) CHECK_EQ(interactions.data()[i].value, i + 1);
  }
}

void testCoverGridLabelAlignment() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice(320, 240);
  InputSnapshot input;
  InteractionBuffer<24> interactions;
  Frame<24> frame(draw, device, input, interactions);
  const CoverGridItem items[2] = {coverGridItem("One", 1), coverGridItem("Two", 2)};
  CoverGridProps grid;
  grid.items = items;
  grid.count = 2;
  grid.action = 501;
  grid.columns = 2;
  grid.rowHeight = 120;
  grid.coverSize = Size{48, 72};
  grid.cellInset = Insets{6, 10, 0, 10};
  grid.labelInset = Insets{0, 5, 0, 3};
  grid.titleText.align = TextAlign::Right;
  coverGrid(frame, Rect{10, 20, 220, 120}, grid);
  size_t labels = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Text) continue;
    CHECK_EQ(op.align, TextAlign::Center);
    CHECK_EQ(op.rect.x, 23 + static_cast<int>(labels) * 114);
    CHECK_EQ(op.rect.width, 78);
    ++labels;
  }
  CHECK_EQ(labels, 2u);
  draw.opCount = 0;
  grid.labelAlign = TextAlign::Left;
  grid.labelFollowsCover = true;
  coverGrid(frame, Rect{10, 20, 220, 120}, grid);
  labels = 0;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Text) continue;
    CHECK_EQ(op.align, TextAlign::Left);
    CHECK_EQ(op.rect.x, 42 + static_cast<int>(labels) * 114);
    CHECK_EQ(op.rect.y, 100);
    CHECK_EQ(op.rect.width, 40);
    ++labels;
  }
  CHECK_EQ(labels, 2u);
  CHECK_EQ(interactions.count(), 4u);
  CHECK_EQ(interactions.data()[2].value, 1);
  CHECK_EQ(interactions.data()[3].value, 2);
}

static constexpr ActionId ActionOpen = 101;
static constexpr ActionId ActionBack = 102;

struct AppTestState {
  ListItem items[2] = {{"First", nullptr, nullptr, {}, {}, StateNormal, 7, true, false},
                       {"Second", nullptr, nullptr, {}, {}, StateNormal, 8, true, false}};
  int handled = 0;
  ActionEvent last{};
};

void appTestScreen(Screen<8>& screen, void* user) {
  AppTestState* state = static_cast<AppTestState*>(user);
  screen.header("Home");
  const FooterAction actions[2] = {{"Open", ActionOpen, 1}, {"Back", ActionBack, 2}};
  screen.footer(actions, 2);
  screen.list(state->items, 2, 0, ActionOpen);
}

void appTestHandler(const ActionEvent& event, void* user) {
  AppTestState* state = static_cast<AppTestState*>(user);
  ++state->handled;
  state->last = event;
}

void testHeaderBorderEdges() {
  FakeDrawTarget draw;
  DeviceContext device{200, 120};
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);
  ThemeTokens theme;
  theme.headerHeight = 20;
  Screen<8> screen(frame, theme);

  // The themed header supplies a 1px divider when the theme's popup style has
  // no border of its own. A single (bottom-only) edge draws as a fill band at
  // the bottom of the rect, not a stroke or a centered line() (drawBorderEdges
  // fills partial edges so a thick rule can't leak past the band).
  screen.header("Top");
  bool sawDivider = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.height == 1 &&
        op.rect.width == 200 && op.rect.y == 19)
      sawDivider = true;
  }
  CHECK(sawDivider);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Line), 0u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), 0u);

  FakeDrawTarget boxedDraw;
  InteractionBuffer<8> boxedInteractions;
  Frame<8> boxedFrame(boxedDraw, device, input, boxedInteractions);
  Screen<8> boxedScreen(boxedFrame, theme);
  HeaderProps headerProps;
  headerProps.title = "Top";
  headerProps.styles = defaultPopupStyles();
  headerProps.styles.normal.border = Paint::solid(Color::Black);
  headerProps.styles.normal.borderWidth = 1;
  headerProps.borderEdges = EdgesAll;
  boxedScreen.header(headerProps);
  CHECK_EQ(boxedDraw.countKind(FakeDrawTarget::Op::Stroke), 1u);
}

void testPopupAutoSizeAndAlignment() {
  FakeDrawTarget draw;
  DeviceContext device{240, 320};
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);
  ThemeTokens theme;
  Screen<8> screen(frame, theme);

  PopupProps popupProps;
  popupProps.message = "Saved";
  popupProps.maxWidth = 180;
  popupProps.text.align = TextAlign::Center;
  screen.popup(popupProps);

  CHECK(draw.opCount >= 2);
  CHECK(draw.ops[0].kind == FakeDrawTarget::Op::Fill);
  CHECK(draw.ops[0].rect.width < 180);
  CHECK(draw.ops[0].rect.x > 0);
  CHECK(draw.ops[0].rect.right() < device.width);

  bool sawCenteredText = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Text && draw.ops[i].rect.x > draw.ops[0].rect.x &&
        draw.ops[i].rect.right() < draw.ops[0].rect.right()) {
      sawCenteredText = true;
    }
  }
  CHECK(sawCenteredText);
}

void testScreenAnchoredLayout() {
  FakeDrawTarget draw;
  DeviceContext device{200, 120};
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);
  ThemeTokens theme;
  theme.headerHeight = 20;
  theme.rowHeight = 30;
  theme.footerHeight = 20;
  Screen<8> screen(frame, theme);

  screen.header("Top");
  screen.button("Bottom", ActionBack, 0, StateNormal, LayoutAnchor::Bottom);
  SettingRowProps row;
  row.label = "Middle";
  screen.settingRow(row);

  CHECK_EQ(screen.body().y, 54);
  CHECK_EQ(screen.body().height, 32);

  bool sawBottomButton = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Fill && draw.ops[i].rect.y == 90 &&
        draw.ops[i].rect.height == 30) {
      sawBottomButton = true;
    }
  }
  CHECK(sawBottomButton);

  FakeDrawTarget footerDraw;
  InteractionBuffer<8> footerInteractions;
  Frame<8> footerFrame(footerDraw, device, input, footerInteractions);
  Screen<8> footerScreen(footerFrame, theme);
  const FooterAction actions[2] = {{"Open", ActionOpen, 1}, {"Back", ActionBack, 2}};
  footerScreen.footer(actions, 2);
  bool sawInsetFooterStart = false;
  bool sawInsetFooterEnd = false;
  for (size_t i = 0; i < footerDraw.opCount; ++i) {
    if (footerDraw.ops[i].kind == FakeDrawTarget::Op::Fill && footerDraw.ops[i].rect.x == 8) {
      sawInsetFooterStart = true;
    }
    if (footerDraw.ops[i].kind == FakeDrawTarget::Op::Fill && footerDraw.ops[i].rect.right() == 192) {
      sawInsetFooterEnd = true;
    }
  }
  CHECK(sawInsetFooterStart);
  CHECK(sawInsetFooterEnd);
  CHECK_EQ(footerDraw.countKind(FakeDrawTarget::Op::Line), 0u);
  CHECK_EQ(footerDraw.countKind(FakeDrawTarget::Op::Stroke), 0u);

  FakeDrawTarget boxedFooterDraw;
  InteractionBuffer<8> boxedFooterInteractions;
  Frame<8> boxedFooterFrame(boxedFooterDraw, device, input, boxedFooterInteractions);
  Screen<8> boxedFooterScreen(boxedFooterFrame, theme);
  FooterProps footerProps;
  footerProps.actions = actions;
  footerProps.count = 2;
  footerProps.buttonBorderEdges = EdgesAll;
  boxedFooterScreen.footer(footerProps);
  CHECK_EQ(boxedFooterDraw.countKind(FakeDrawTarget::Op::Stroke), 2u);
}

void testFreeInkAppDispatchesScreenActions() {
  FakeDrawTarget draw;
  DeviceContext device{200, 120};
  AppTestState state;
  FreeInkApp<8, 4> app(draw, device);
  app.setScreen(appTestScreen, &state);
  app.on(ActionBack, appTestHandler, &state);

  CHECK(app.invalidated());
  CHECK(app.refreshHint() == RefreshHint::Full);
  ActionEvent event = app.render();
  CHECK(!event);
  CHECK(app.lastRenderRefreshHint() == RefreshHint::Full);
  CHECK(!app.invalidated());
  CHECK(app.refreshHint() == RefreshHint::None);
  CHECK(draw.opCount > 0);

  InputSnapshot input;
  input.touchReleased = true;
  input.touchX = 150;
  input.touchY = 100;
  event = app.render(input);
  CHECK(event);
  CHECK_EQ(event.action, ActionBack);
  CHECK_EQ(event.value, 2);
  CHECK_EQ(state.handled, 1);
  CHECK_EQ(state.last.action, ActionBack);
  CHECK(app.invalidated());
  CHECK(app.refreshHint() == RefreshHint::Fast);
}

void noopHandler(const ActionEvent&, void*) {}

void testFreeInkAppHandlerOverflowFlag() {
  FakeDrawTarget draw;
  DeviceContext device{100, 100};
  FreeInkApp<4, 1> app(draw, device);
  app.on(1, noopHandler);
  app.on(2, noopHandler);
  CHECK(app.handlerOverflowed());
}

// setThemeRef() takes a pointer to a caller-owned atomic cell (not a raw
// ThemeTokens*) so a caller can atomically swap which instance it points at
// -- every app sharing the cell must pick up the change on its very next
// theme() call, with no re-call to setThemeRef() needed. This is the
// property the fix (avoiding an in-place struct overwrite a render task
// could read mid-write) must preserve.
void testFreeInkAppSharedThemeRefFollowsAtomicSwap() {
  FakeDrawTarget draw;
  DeviceContext device{100, 100};
  FreeInkApp<4, 1> app(draw, device);

  ThemeTokens tokensA;
  tokensA.rowHeight = 30;
  ThemeTokens tokensB;
  tokensB.rowHeight = 60;

  std::atomic<const ThemeTokens *> themeRef{&tokensA};
  app.setThemeRef(&themeRef);
  CHECK_EQ(app.theme().rowHeight, 30);

  // Swap which instance the cell points at (as applySharedUiTheme() does:
  // build the new tokens into a fresh instance, then one atomic store) --
  // no second setThemeRef() call.
  themeRef.store(&tokensB, std::memory_order_release);
  CHECK_EQ(app.theme().rowHeight, 60);

  // nullptr reverts to the owned/default tokens.
  app.setThemeRef(nullptr);
  CHECK(&app.theme() != &tokensA);
  CHECK(&app.theme() != &tokensB);
}

// Editor canvas: wrapping, caret-line tracking, scroll helpers, and the render
// window. FakeDrawTarget is monospace (charWidth 6, lineH 12), so widths are
// exactly 6*strlen — easy to reason about.
void testTextArea() {
  FakeDrawTarget draw;
  const TextStyle style{};

  // Empty buffer is a single line with the caret on it.
  TextAreaMetrics m = textAreaMeasure(draw, 100, "", style, 0);
  CHECK_EQ(m.lineCount, 1u);
  CHECK_EQ(m.caretLine, 0u);

  // Hard newlines split paragraphs; the caret tracks its byte offset.
  const char* doc = "a\nb\nc";  // a=0 \n=1 b=2 \n=3 c=4
  CHECK_EQ(textAreaMeasure(draw, 100, doc, style, 0).lineCount, 3u);
  CHECK_EQ(textAreaMeasure(draw, 100, doc, style, 2).caretLine, 1u);
  CHECK_EQ(textAreaMeasure(draw, 100, doc, style, 5).caretLine, 2u);  // end of buffer

  // A trailing newline yields a final empty line for the caret.
  m = textAreaMeasure(draw, 100, "a\n", style, 2);
  CHECK_EQ(m.lineCount, 2u);
  CHECK_EQ(m.caretLine, 1u);

  // Word wrap at the rect width: 60px / 6px = 10 chars, so it breaks after the
  // second space (offset 10) and "cccc" flows to line 1.
  const char* wrap = "aaaa bbbb cccc";
  CHECK_EQ(textAreaMeasure(draw, 60, wrap, style, 0).lineCount, 2u);
  CHECK_EQ(textAreaMeasure(draw, 60, wrap, style, 12).caretLine, 1u);

  // Scroll helpers mirror the list helpers.
  CHECK_EQ(textAreaVisibleLines(Rect{0, 0, 100, 120}, 12), 10);
  CHECK_EQ(textAreaTopLineFor(12, 0, 5, 20), 8u);
  CHECK_EQ(textAreaTopLineFor(2, 8, 5, 20), 2u);
  CHECK_EQ(textAreaTopLineFor(3, 0, 5, 4), 0u);

  // Render only draws the visible window of lines.
  DeviceContext device = makeDevice();
  InputSnapshot in;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, in, interactions);
  TextAreaProps props;
  props.text = "line0\nline1\nline2\nline3";
  props.cursor = 8;     // inside line1
  props.topLine = 1;    // scrolled so line1 is at the top
  props.style = style;
  draw.opCount = 0;
  textArea(frame, Rect{0, 0, 120, 24}, props);  // 2 lines tall at lineH 12
  int textOps = 0;
  bool sawCaret = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    if (draw.ops[i].kind == FakeDrawTarget::Op::Text) ++textOps;
    if (draw.ops[i].kind == FakeDrawTarget::Op::Fill && draw.ops[i].rect.width == 2) sawCaret = true;
  }
  CHECK_EQ(textOps, 2);  // lines 1 and 2 only
  CHECK(sawCaret);       // caret on the now-visible line 1
}

// Filled-capsule slider: one track fill, a value-proportional stadium fill,
// an outline, and a round handle riding the fill boundary — and a drag-routed
// hit over the whole pill.
void testCapsuleSlider() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  CapsuleSliderProps props;
  props.value = 50;
  props.max = 100;
  props.action = 7;
  capsuleSlider(frame, Rect{0, 0, 200, 56}, props);
  CHECK_EQ(interactions.count(), 1u);
  CHECK_EQ(interactions.data()[0].action, 7);
  CHECK_EQ(interactions.data()[0].inputMask, static_cast<uint16_t>(InputTouch | InputDrag));
  // track + value fill + handle fill; capsule outline + handle outline
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Fill), 3u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Stroke), 2u);
  // stroke 2 -> inner {2,2,196,52}, cap 26, travel 144: at 50% the handle
  // center lands at x=100 and the fill runs to its far edge (x=126).
  CHECK_EQ(draw.ops[1].rect.width, 124);
  CHECK_EQ(draw.ops[1].color, Color::Black);

  // Narrower than the handle: nothing drawn, nothing registered — the step
  // buttons beside it (sliderRow) still drive the value.
  const size_t opsBefore = draw.opCount;
  capsuleSlider(frame, Rect{0, 0, 50, 56}, props);
  CHECK_EQ(interactions.count(), 1u);
  CHECK_EQ(draw.opCount, opsBefore);
}

// Step icons replace the "-"/"+" labels: two bitmaps drawn, no glyph text.
void testSliderRowStepIcons() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  static const uint8_t pixels[4] = {0xFF, 0xFF, 0xFF, 0xFF};
  SliderRowProps props;
  props.sliderValue = 50;
  props.sliderAction = 1;
  props.decrement = 2;
  props.increment = 2;
  props.decrementIcon = BitmapRef{pixels, 8, 4};
  props.incrementIcon = BitmapRef{pixels, 8, 4};
  sliderRow(frame, Rect{0, 0, 300, 76}, props);

  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 0u);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Bitmap), 2u);
  CHECK_EQ(interactions.count(), 3u);
}

// Caption + [-][capsule][+][toggle]: caption texts drawn, all four hits
// registered, and the capsule spanning the gap between the step buttons.
void testSliderRow() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  SliderRowProps props;
  props.label = "Brightness";
  props.value = "62%";
  props.sliderValue = 62;
  props.sliderAction = 1;
  props.decrement = 2;
  props.increment = 2;
  props.decrementValue = -1;
  props.incrementValue = 1;
  props.toggleAction = 3;
  sliderRow(frame, Rect{0, 0, 300, 76}, props);

  // label + value readout (step glyphs are also text ops)
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 4u);
  CHECK_EQ(interactions.count(), 4u);
  int sawMinus = 0, sawPlus = 0, sawToggle = 0, sawDrag = 0;
  for (size_t i = 0; i < interactions.count(); ++i) {
    const Interaction &it = interactions.data()[i];
    if (it.action == 2 && it.value == -1) ++sawMinus;
    if (it.action == 2 && it.value == 1) ++sawPlus;
    if (it.action == 3) ++sawToggle;
    if (it.action == 1 && (it.inputMask & InputDrag)) {
      ++sawDrag;
      // caption is 12px + 8 gap: band y=20, height 56. Track spans the gap
      // between the 56px step buttons: x 64..172 (plus at 180, toggle 244).
      CHECK_EQ(it.rect.x, 64);
      CHECK_EQ(it.rect.width, 108);
    }
  }
  CHECK_EQ(sawMinus, 1);
  CHECK_EQ(sawPlus, 1);
  CHECK_EQ(sawToggle, 1);
  CHECK_EQ(sawDrag, 1);
}

// Tile grid: one hit per tile carrying the item's id and state, checked tiles
// filled solid, and the height helper matching the laid-out rows.
void testTileGrid() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<8> interactions;
  Frame<8> frame(draw, device, input, interactions);

  TileGridItem items[3];
  items[0].label = "Night mode";
  items[0].value = 10;
  items[1].label = "Refresh";
  items[1].value = 11;
  items[1].state = StateChecked;
  items[2].label = "Sleep";
  items[2].value = 12;

  TileGridProps props;
  props.items = items;
  props.count = 3;
  props.action = 5;
  props.tileHeight = 84;
  CHECK_EQ(tileGridHeight(props.count, props.columns, props.tileHeight, props.gap), 180);
  CHECK_EQ(tileGridHeight(0, props.columns, props.tileHeight, props.gap), 0);

  tileGrid(frame, Rect{0, 0, 212, 180}, props);
  CHECK_EQ(interactions.count(), 3u);
  CHECK_EQ(interactions.data()[1].value, 11);
  CHECK(hasState(interactions.data()[1].state, StateChecked));
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Text), 3u);
  // Checked tile (row 0, col 1: x=112, w=100) draws filled black; its
  // neighbors stay white cards.
  bool checkedFilled = false, normalWhite = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const FakeDrawTarget::Op &op = draw.ops[i];
    if (op.kind != FakeDrawTarget::Op::Fill) continue;
    if (op.rect.x == 112 && op.rect.y == 0) checkedFilled = op.color == Color::Black;
    if (op.rect.x == 0 && op.rect.y == 0) normalWhite = op.color == Color::White;
  }
  CHECK(checkedFilled);
  CHECK(normalWhite);
  // Second row starts below the first plus the gap.
  CHECK_EQ(interactions.data()[2].rect.y, 96);
}

// Sheet chrome: body fill with corners rounded on the free edge, a rule and a
// centered grabber along that edge, a dismiss hit over the rest of the
// screen, and a content rect that excludes the grabber band.
void testSheet() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<4> interactions;
  Frame<4> frame(draw, device, input, interactions);

  SheetProps props;
  props.dismissAction = 9;
  const Rect rect{0, 0, 480, 300};
  sheet(frame, rect, props);
  CHECK_EQ(draw.countKind(FakeDrawTarget::Op::Fill), 3u);  // body + rule + grabber
  CHECK_EQ(draw.ops[0].corners, static_cast<uint8_t>(CornersBottom));
  CHECK_EQ(draw.ops[1].rect.y, 298);  // 2px rule hugging the free edge
  CHECK_EQ(draw.ops[1].rect.height, 2);
  CHECK_EQ(draw.ops[2].rect.x, 204);  // 72px grabber, centered
  CHECK_EQ(draw.ops[2].rect.y, 279);  // inset 16 above the free edge
  CHECK_EQ(interactions.count(), 1u);
  CHECK_EQ(interactions.data()[0].action, 9);
  CHECK_EQ(interactions.data()[0].rect.y, 300);
  CHECK_EQ(interactions.data()[0].rect.height, 500);

  const Rect content = sheetContentRect(rect, props);
  CHECK_EQ(content.height, 271);  // minus margin 8 + grabber 5 + inset 16

  // Bottom-anchored: rule and grabber flip to the sheet's top edge, dismiss
  // covers the screen above it.
  FakeDrawTarget draw2;
  InteractionBuffer<4> interactions2;
  Frame<4> frame2(draw2, device, input, interactions2);
  SheetProps bottom = props;
  bottom.anchor = SheetEdge::Bottom;
  sheet(frame2, Rect{0, 500, 480, 300}, bottom);
  CHECK_EQ(draw2.ops[0].corners, static_cast<uint8_t>(CornersTop));
  CHECK_EQ(draw2.ops[1].rect.y, 500);
  CHECK_EQ(draw2.ops[2].rect.y, 516);
  CHECK_EQ(interactions2.data()[0].rect.y, 0);
  CHECK_EQ(interactions2.data()[0].rect.height, 500);
}

// The themed Screen wrappers for the control-center pieces: sheet() clamps
// the content area to the sheet's usable part, and sliderRow()/tileGrid()
// reserve exactly the bands their content needs.
void testScreenControlCenterWrappers() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> interactions;
  Frame<16> frame(draw, device, input, interactions);
  ThemeTokens theme;
  Screen<16> screen(frame, theme);

  SheetProps panel;
  const Rect content = screen.sheet(panel, 400);
  // Free-edge band: margin 8 + grabber 5 + inset 16.
  CHECK_EQ(content.height, 371);
  CHECK_EQ(screen.body().y, 0);
  CHECK_EQ(screen.body().height, 371);

  SliderRowProps row;
  row.label = "Brightness";
  row.value = "62%";
  row.sliderValue = 62;
  row.sliderAction = 1;
  row.decrement = 2;
  row.increment = 2;
  screen.sliderRow(row);
  // capsule (drag) + two step buttons
  CHECK_EQ(interactions.count(), 3u);
  // caption line (12) + spaceMd + control band (minTouchSize 44 + 12) + gap
  CHECK_EQ(screen.body().y, 12 + 8 + 56 + 8);

  TileGridItem items[2];
  items[0].label = "Night mode";
  items[0].value = 0;
  items[1].label = "Refresh";
  items[1].value = 1;
  TileGridProps grid;
  grid.items = items;
  grid.count = 2;
  grid.action = 3;
  const int16_t before = screen.body().y;
  screen.tileGrid(grid);
  CHECK_EQ(interactions.count(), 5u);
  // one 84px row (2*minTouchSize-4) + spaceSm gap
  CHECK_EQ(screen.body().y, static_cast<int16_t>(before + 84 + 4));

  CapsuleSliderProps capsule;
  capsule.value = 30;
  capsule.action = 4;
  screen.capsuleSlider(capsule, 56);
  CHECK_EQ(interactions.count(), 6u);
}

}  // namespace

void testPublicationStylingAndButtons() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  device.width = 480;
  device.height = 800;
  device.hasTouch = false;
  device.hasButtons = true;
  InputSnapshot input;
  InteractionBuffer<16> hits;
  Frame<16> frame(draw, device, input, hits);
  PublicationPageProps props;
  props.book.title = "Title";
  props.book.action = 94;
  props.availability.status = "Available";
  props.availability.action = 95;
  props.primary.label = "Borrow";
  props.primary.action = 91;
  props.primary.value = 7;
  props.primary.radius = 9;
  props.primary.padding = Insets{10, 20, 10, 20};
  props.primary.minTouchSize = 64;
  props.secondary.label = "Sample";
  props.secondary.action = 92;
  props.more.label = "Full description";
  props.more.action = 93;
  props.radius = 12;
  props.styles = outlinedButtonStyles();
  props.padding = Insets{24, 26, 28, 30};
  publicationPage(frame, device.screen(), props);
  CHECK_EQ(hits.count(), 5u);
  CHECK_EQ(draw.ops[0].radius, 12);
  CHECK_EQ(hits.data()[0].rect.x, 30);
  CHECK_EQ(hits.data()[0].rect.height, 64);
  CHECK_EQ(hits.data()[0].rect.bottom(), 772);
  bool paddedLabel = false;
  bool roundedAction = false;
  for (size_t i = 0; i < draw.opCount; ++i) {
    const auto& op = draw.ops[i];
    if (op.kind == FakeDrawTarget::Op::Text && op.rect.y == 718) {
      paddedLabel = op.rect.x == 50 && op.rect.height == 44;
    }
    if (op.kind == FakeDrawTarget::Op::Fill && op.rect.y == 708 && op.radius == 9)
      roundedAction = true;
  }
  CHECK(paddedLabel);
  CHECK(roundedAction);

  // Every actionable section is reachable without touch, with wraparound.
  InputSnapshot next, previous, confirm;
  next.focusNext = true;
  previous.focusPrev = true;
  confirm.confirm = true;
  const ActionId expected[] = {91, 92, 93, 94, 95, 91};
  for (ActionId action : expected) {
    hits.route(next);
    CHECK_EQ(hits.route(confirm).action, action);
  }
  CHECK_EQ(hits.route(confirm).value, 7);
  hits.route(previous);
  CHECK_EQ(hits.route(confirm).action, 95);

  // Focus survives a redraw and uses the caller's focused style.
  props.availability.styles = defaultListRowStyles();
  props.availability.styles.focused.background = Paint::solid(Color::Black);
  props.availability.styles.focused.foreground = Paint::solid(Color::White);
  props.availability.radius = 7;
  hits.clear();
  draw.opCount = 0;
  publicationPage(frame, device.screen(), props);
  CHECK_EQ(hits.route(confirm).action, 95);
  bool focusPainted = false;
  for (size_t i = 0; i < draw.opCount; ++i)
    if (draw.ops[i].kind == FakeDrawTarget::Op::Fill && draw.ops[i].radius == 7 &&
        draw.ops[i].color == Color::Black) focusPainted = true;
  CHECK(focusPainted);

  // Disabled controls and touch-only controls cannot be focused/confirmed.
  hits.clear();
  props.primary.enabled = false;
  props.secondary.state = StateDisabled;
  props.book.inputMask = InputTouch;
  publicationPage(frame, device.screen(), props);
  hits.setFocusedIndex(-1);
  hits.route(next);
  CHECK_EQ(hits.route(confirm).action, 93);
  hits.route(next);
  CHECK_EQ(hits.route(confirm).action, 95);
  hits.route(next);
  CHECK_EQ(hits.route(confirm).action, 93);
  hits.route(previous);
  CHECK_EQ(hits.route(confirm).action, 95);
  hits.clear();
  props.enabled = false;
  publicationPage(frame, device.screen(), props);
  CHECK_EQ(hits.count(), 0u);
  CHECK_EQ(hits.route(confirm).action, NO_ACTION);

  // Standalone sections honor padding, border, radius and foreground.
  hits.clear();
  draw.opCount = 0;
  PublicationAvailabilityProps av;
  av.status = "Ready";
  av.padding = Insets{17, 19, 13, 23};
  av.divider = Paint::none();
  av.radius = 8;
  av.styles = outlinedButtonStyles();
  av.styles.normal.foreground = Paint::solid(Color::White);
  av.styles.normal.background = Paint::solid(Color::Black);
  publicationAvailability(frame, Rect{10, 20, 300, 100}, av);
  CHECK_EQ(draw.ops[0].radius, 8);
  CHECK_EQ(draw.ops[1].kind, FakeDrawTarget::Op::Stroke);
  CHECK_EQ(draw.ops[2].kind, FakeDrawTarget::Op::Text);
  CHECK_EQ(draw.ops[2].rect.x, 33);
  CHECK_EQ(draw.ops[2].rect.y, 37);
  CHECK_EQ(draw.ops[2].color, Color::White);
  draw.opCount = 0;
  PublicationHeaderProps book;
  book.title = "Title";
  book.coverSize = Size{0, 0};
  book.padding = Insets{11, 12, 13, 14};
  book.radius = 6;
  book.styles = outlinedButtonStyles();
  publicationHeader(frame, Rect{10, 20, 300, 100}, book);
  CHECK_EQ(draw.ops[0].radius, 6);
  CHECK_EQ(draw.ops[2].kind, FakeDrawTarget::Op::Text);
  CHECK_EQ(draw.ops[2].rect.x, 24);
  CHECK_EQ(draw.ops[2].rect.y, 31);
}

struct CatalogTestSource {
  uint16_t calls = 0;
  uint16_t first = 0;
  uint16_t last = 0;
};
CatalogItem catalogTestItem(uint16_t index, void* user) {
  auto& source = *static_cast<CatalogTestSource*>(user);
  if (source.calls == 0) source.first = index;
  ++source.calls;
  source.last = index;
  CatalogItem item;
  item.title = "Book title";
  item.author = "Author";
  item.value = static_cast<int16_t>(1000 + index);
  return item;
}

void testCatalogShelves() {
  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  device.width = 480;
  device.height = 800;
  device.hasTouch = false;
  InputSnapshot input;
  InteractionBuffer<32> hits;
  Frame<32> frame(draw, device, input, hits);
  CatalogTestSource source;
  CatalogWindow horizontal[3];
  CoverShelfProps shelves[3];
  for (int i = 0; i < 3; ++i) {
    shelves[i].title = "Popular books";
    shelves[i].count = 100;
    shelves[i].itemProvider = catalogTestItem;
    shelves[i].itemProviderUserData = &source;
    shelves[i].window = &horizontal[i];
    shelves[i].card.action = 101;
    shelves[i].next.label = ">";
    shelves[i].next.action = 102;
    shelves[i].next.value = i;
    shelves[i].previous.label = "<";
    shelves[i].previous.action = 103;
    shelves[i].previous.value = i;
    shelves[i].seeAll.label = "See all";
    shelves[i].seeAll.action = 104;
    shelves[i].seeAll.value = i;
  }
  CatalogWindow vertical;
  CatalogPageProps page;
  page.shelves = shelves;
  page.count = 3;
  page.window = &vertical;
  page.next.label = "More groups";
  page.next.action = 105;
  page.previous.label = "Previous groups";
  page.previous.action = 106;
  page.activeShelf = 1;
  catalogPage(frame, device.screen(), page);
  CHECK_EQ(vertical.visibleCount, 2);
  CHECK_EQ(horizontal[0].visibleCount, 3);
  CHECK_EQ(horizontal[1].visibleCount, 3);
  CHECK_EQ(source.calls, 6);  // only visible cards, no expanded group list
  CHECK(!hits.overflowed());
  InputSnapshot swipe;
  swipe.swipeLeft = true;
  CHECK_EQ(hits.route(swipe).action, 102);
  CHECK_EQ(hits.route(swipe).value, 1); // only the active group claims the gesture

  // Next/Previous/Confirm alone reaches paging, see-all, and every visible book.
  InputSnapshot next, previous, confirm;
  next.focusNext = true;
  previous.focusPrev = true;
  confirm.confirm = true;
  hits.setFocusedIndex(-1);
  hits.route(next);
  CHECK_EQ(hits.route(confirm).action, 102);
  CHECK_EQ(hits.route(confirm).value, 0);
  horizontal[0].next();
  CHECK_EQ(horizontal[0].firstIndex, 3);
  CHECK_EQ(horizontal[1].firstIndex, 0);
  hits.clear();
  draw.opCount = 0;
  source = {};
  catalogPage(frame, device.screen(), page);
  CHECK_EQ(source.first, 3);
  CHECK_EQ(source.calls, 6);
  bool sawBook = false, sawAll = false, sawMoreGroups = false;
  for (size_t i = 0; i < hits.count() + 1; ++i) {
    hits.route(next);
    const ActionEvent event = hits.route(confirm);
    sawBook |= event.action == 101 && event.value == 1003;
    sawAll |= event.action == 104;
    sawMoreGroups |= event.action == 105;
  }
  CHECK(sawBook && sawAll && sawMoreGroups);
  hits.route(previous);
  CHECK(hits.route(confirm).action != NO_ACTION);
  horizontal[0].previous();
  CHECK_EQ(horizontal[0].firstIndex, 0);
  vertical.next();
  CHECK_EQ(vertical.firstIndex, 1);
  hits.clear();
  catalogPage(frame, device.screen(), page);
  CHECK_EQ(vertical.firstIndex, 1);
  CHECK(!vertical.canNext());
  CHECK(vertical.canPrevious());

  // Stable item IDs also route from taps after horizontal paging.
  hits.clear();
  horizontal[0].firstIndex = 97;
  coverShelf(frame, Rect{0, 0, 480, 252}, shelves[0]);
  CHECK(!horizontal[0].canNext());
  bool tapped = false;
  for (size_t i = 0; i < hits.count(); ++i) {
    const auto& hit = hits.data()[i];
    if (hit.action != 101) continue;
    InputSnapshot tap;
    tap.touchReleased = true;
    tap.touchX = hit.rect.x + hit.rect.width / 2;
    tap.touchY = hit.rect.y + hit.rect.height / 2;
    CHECK_EQ(hits.route(tap).value, hit.value);
    tapped = true;
  }
  CHECK(tapped);
  shelves[0].count = 1;
  hits.clear();
  source = {};
  coverShelf(frame, Rect{0, 0, 480, 252}, shelves[0]);
  CHECK_EQ(horizontal[0].firstIndex, 0);
  CHECK_EQ(source.calls, 1);
  shelves[0].enabled = false;
  hits.clear();
  coverShelf(frame, Rect{0, 0, 480, 252}, shelves[0]);
  CHECK_EQ(hits.count(), 0u);
  shelves[0].count = 0;
  source = {};
  coverShelf(frame, Rect{0, 0, 480, 252}, shelves[0]);
  CHECK_EQ(source.calls, 0);
  CHECK(!horizontal[0].canNext() && !horizontal[0].canPrevious());

  // Narrow surfaces still render bounded geometry and skip hidden providers.
  for (Size size : {Size{240, 480}, Size{120, 160}, Size{0, 0}}) {
    hits.clear();
    draw.opCount = 0;
    source = {};
    catalogPage(frame, Rect{0, 0, size.width, size.height}, page);
    for (size_t i = 0; i < draw.opCount; ++i) {
      const Rect r = draw.ops[i].rect;
      CHECK(r.width > 0 && r.height > 0);
      CHECK(r.x >= 0 && r.y >= 0 && r.right() <= size.width && r.bottom() <= size.height);
    }
  }
}

void testPublicationPage() {
  for (const Size size : {Size{480, 800}, Size{240, 480}, Size{800, 480}, Size{120, 160}}) {
    FakeDrawTarget draw;
    DeviceContext device;
    device.width = size.width;
    device.height = size.height;
    InputSnapshot input;
    InteractionBuffer<16> hits;
    Frame<16> frame(draw, device, input, hits);
    PublicationPageProps props;
    props.book.title = "A very long publication title that wraps across multiple lines";
    props.book.author = "Author name";
    props.availability.status = "Unavailable";
    props.availability.holds = "You are #3 in line";
    props.description = "A long description should never cover an acquisition control.";
    props.primary.label = "Place hold";
    props.primary.action = 91;
    props.secondary.label = "Read sample";
    props.secondary.action = 92;
    publicationPage(frame, device.screen(), props);
    CHECK(hits.count() >= 1);
    CHECK_EQ(hits.data()[0].action, 91);
    InputSnapshot tap;
    tap.touchReleased = true;
    tap.touchX = hits.data()[0].rect.x + 4;
    tap.touchY = hits.data()[0].rect.y + 4;
    CHECK_EQ(hits.route(tap).action, 91);
    for (size_t i = 0; i < draw.opCount; ++i) {
      const Rect r = draw.ops[i].rect;
      CHECK(r.width > 0 && r.height > 0);
      CHECK(r.x >= 0 && r.y >= 0 && r.right() <= size.width && r.bottom() <= size.height);
    }
    for (size_t i = 1; i < hits.count(); ++i) {
      CHECK(hits.data()[i].rect.bottom() <= hits.data()[i - 1].rect.y);
    }
    hits.clear();
    props.primary.enabled = false;
    props.secondary.label = nullptr;
    publicationPage(frame, device.screen(), props);
    CHECK_EQ(hits.count(), 0u);
    hits.clear();
    publicationPage(frame, Rect{0, 0, 0, 0}, props);
    CHECK_EQ(hits.count(), 0u);
  }
}

void testPublicationPageDescriptionPainter() {
  struct Painted {
    Rect rect{};
    bool claim = true;
  };
  FakeDrawTarget draw;
  DeviceContext device;
  device.width = 480;
  device.height = 800;
  InputSnapshot input;
  InteractionBuffer<16> hits;
  Frame<16> frame(draw, device, input, hits);
  PublicationPageProps props;
  props.book.title = "Title";
  props.description = "must-not-measure";
  props.primary.label = "Install";
  props.primary.action = 91;
  Painted painted;
  props.descriptionPainterUserData = &painted;
  props.descriptionPainter = [](DrawTarget&, Rect rect, const PublicationPageProps&, void* user) {
    auto* p = static_cast<Painted*>(user);
    p->rect = rect;
    return p->claim;
  };
  publicationPage(frame, device.screen(), props);
  CHECK(!draw.drewForbiddenLabel);
  CHECK(painted.rect.height > 0 && painted.rect.width > 0);
  CHECK(painted.rect.bottom() <= hits.data()[0].rect.y);  // never under the action button

  // Declining falls back to the plain-text description.
  painted.claim = false;
  hits.clear();
  publicationPage(frame, device.screen(), props);
  CHECK(draw.drewForbiddenLabel);

  // A painter alone (no text description) still gets the area.
  props.description = nullptr;
  painted = Painted{};
  hits.clear();
  publicationPage(frame, device.screen(), props);
  CHECK(painted.rect.height > 0);
}

void testComponentStyleOverrides() {
  ComponentStyle style;
  style.text.fields = TextStyleOverride::Bold | TextStyleOverride::Alignment;
  style.text.value.bold = false;
  style.text.value.align = TextAlign::Center;
  style.selected.fields =
      BoxStyleOverride::Background | BoxStyleOverride::BorderWidth;
  style.selected.background = Color::Transparent;
  style.selected.borderWidth = 0;
  TextStyle text;
  text.bold = true;
  text.maxLines = 3;
  style.text.apply(text);
  CHECK(!text.bold);
  CHECK_EQ(text.maxLines, 3);
  CHECK(text.align == TextAlign::Center);
  {
    static_assert(sizeof(TextStyle) == 8, "TextStyle must remain 8 bytes");
    static_assert(std::is_trivially_copyable<TextStyle>::value, "TextStyle must stay trivially copyable");
    TextStyle italicText;
    CHECK(textStyleUnset(italicText));
    italicText.italic = true;
    CHECK(!textStyleUnset(italicText));
    TextStyleOverride ov;
    ov.fields = TextStyleOverride::Italic;
    ov.value.italic = false;
    ov.apply(italicText);
    CHECK(!italicText.italic);
  }
  StyleSet styles = defaultListRowStyles();
  styles.selected.borderWidth = 3;
  style.apply(styles);
  CHECK(styles.normal.background.color == Color::White);
  CHECK(styles.selected.background.kind == PaintKind::None);
  CHECK_EQ(styles.selected.borderWidth, 0);
  style.contentAlign = Align::Center;
  CHECK_EQ(style.alignContent(Rect{0, 10, 100, 200}, 60).y, 80);
  CHECK_EQ(style.alignContent(Rect{0, 10, 100, 200}, 300).height, 200);

  FakeDrawTarget draw;
  DeviceContext device = makeDevice();
  InputSnapshot input;
  InteractionBuffer<16> hits;
  Frame<16> frame(draw, device, input, hits);
  ThemeTokens theme = defaultThemeTokens();
  Screen<16> screen(frame, theme);
  screen.setComponentStyle(&style);
  ListProps props;
  auto resolved = screen.resolveListProps(props);
  CHECK(resolved.labelText.align == TextAlign::Center);
  CHECK(resolved.rowStyles.selected.background.kind == PaintKind::None);
  screen.setComponentStyle(nullptr);
  resolved = screen.resolveListProps(props);
  CHECK(resolved.labelText.align == theme.bodyText.align);
  CHECK(resolved.rowStyles.selected.background.kind == PaintKind::Solid);
  ListItem item{};
  item.label = "title";
  item.subtitle = "aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa aaaaaaaaa";
  props.items = &item;
  props.count = 1;
  props.rowHeight = 30;
  props.subtitleText.maxLines = 2;
  props.sidePadding = 0;
  props.scrollIndicator = false;
  CHECK_EQ(listContentHeight(draw, nullptr, Rect{0, 0, 180, 200}, props), 42);
  CHECK(listContentHeight(draw, nullptr, Rect{0, 0, 180, 40}, props) >= 40);
}

void testRuntimeGridSpans() {
  LayoutNode children[2];
  children[0].id = "wide";
  children[0].columnSpan = 2;
  children[1].id = "side";
  children[1].column = 2;
  children[1].rowSpan = 2;
  LayoutNode grid;
  grid.kind = LayoutKind::Grid;
  grid.columns = 3;
  grid.rows = 2;
  grid.gap = 4;
  grid.children = children;
  grid.childCount = 2;
  int emitted = 0;
  layoutTree(grid, LayoutRect{10, 20, 308, 204},
             [&](const char *id, LayoutRect rect) {
               ++emitted;
               if (std::strcmp(id, "wide") == 0) {
                 CHECK_EQ(rect.x, 10);
                 CHECK_EQ(rect.width, 204);
                 CHECK_EQ(rect.height, 100);
               } else {
                 CHECK_EQ(rect.x, 218);
                 CHECK_EQ(rect.width, 100);
                 CHECK_EQ(rect.height, 204);
               }
             });
  CHECK_EQ(emitted, 2);
}

int main() {
  testComponentStyleOverrides();
  testRuntimeGridSpans();
  testRect();
  testDisplayTarget();
  testDisplayTargetAlphaFont();
#if FREEINK_UI_GRAY16
  testDisplayTargetGray16();
#endif
  testCenteredDigitInk();
  testStackFillsExactly();
  testStackFlexRemainderWithTrailingFixed();
  testStackGaps();
  testEnsureMinTouchRect();
  testKeyGridReadoutLayout();
  testTouchRouting();
  testDisabledSkipsTouch();
  testLongPressRouting();
  testDragRouting();
  testFocusNavigationWrapsAndSkips();
  testConfirmIgnoresStaleFocus();
  testConfirmRespectsInputMask();
  testEdgeButtonsAndSwipes();
  testPublishCycleIsolatesReaders();
  testListHelpers();
  testListVirtualization();
  testListRevealActionTargetsOneRow();
  testListClampsBadTopIndex();
  testListItemsWindow();
  testListRowProvider();
  testListItemsWindowStopsBeforePastEndMeasurement();
  testListItemsWindowSkipsUnavailablePartialPreview();
  testListInlineSectionHeadingWindow();
  testListSectionHeadingAction();
  testListSectionSubheading();
  testListInlineSectionHeadingDoesNotOrphan();
  testListMeasuredHeadersAndUnsupportedPreview();
  testListDeferredInput();
  testListConcurrentScrollRequests();
  testListSectionHeadingPreview();
  testScreenListContentSizing();
  testScreenListThemeMinimum();
  testListMixedFontTouchDensity();
  testListExactFitAndPreviewGeometry();
  testListPreviewPixels();
  testListNavLayoutFeedback();
  testListNavConvergesThroughRealList();
  testListNavScrollsClippedListWithinRowEstimate();
  testListNavFittingListKeepsFullWidthTouchRects();
  testListCanUseFullTitleWidthWithShortValue();
  testListLongValueGivesWayToLabel();
  testListRtlMirrorsIconAndValueSides();
  testListRtlMirrorsToggleSide();
  testListValueIconSlot();
  testButtonRegistersExpandedHit();
  testProgressBarClamps();
  testBatteryIndicator();
  testMetricCard();
  testOptionDialog();
  testCrossInkKeyboardComposition();
  testCrossInkStatusBarAndXtcOverlay();
  testCrossInkReaderMenuList();
  testCrossInkReadingStatsSurfaces();
  testInteractionOverflowFlag();
  testContentWidthTabBarLayout();
  testTabBarTrailingIndicatorLayout();
  testRoundedRaffSurfaces();
  testThemePrimitiveParity();
  testRotationAndBitmapSampling();
  testListSectionHeaders();
  testListBoldLabels();
  testListWrappedLabelHeights();
  testCrossInkSleepScreenComposition();
  testCoverCarousel();
  testLayoutTextWrapping();
  testTouchToLogical();
  testMeasureWrappedText();
  testOptionDialogWindow();
  testButtonHitPadding();
  testInvertedDrawTarget();
  testStyleSetUnset();
  testDefaultStyles();
  testScaledSettingChevron();
  testEReaderSettingsComponents();
  testLvglParityControls();
  testQwertyKeyboardComponent();
  testKeyboardBlackKeyFlash();
  testLocalizedKeyboardLayout();
  testGermanAndFrenchLetters();
  testKeyboardCharacterLabelsAreNeverCut();
  testCompactLayoutsMatchBuiltin();
  testGreekLayout();
  testKeyboardUniformRowWidths();
  testKeyboardOuterControlAlignment();
  testWideScriptNumberRowWidth();
  testKeyboardBackground();
  testSymbolKeyboardPages();
  testKeyboardLayoutVariants();
  testKeyboardEntry();
  testNumberRowLayouts();
  testKeyboardEntryLongPressAlt();
  testKeyboardAltCaseFlip();
  testTouchTapQueue();
  testKeyboardNavigatorAndActivation();
  testTouchHoldRouter();
  testKeyboardBottomHitOverflow();
  testHeaderLeadingButton();
  testScreenKeyboardUsesResponsiveHeight();
  testResponsiveKeyboardSizing();
  testKeyboardTypography();
  testKeyboardFullSizeHighlight();
  testCompactKeyboardAltLabelStaysInsideKey();
  testQwertyKeyboardSpacingOverrides();
  testScreenContentMarginCoordinateSpaces();
  testEReaderChromeMenusAndPanels();
  testEReaderBookSurfaces();
  testSpaceBetweenLayouts();
  testCoverGridLabelAlignment();
  testBookCardCenteredTextAndProgressLabel();
  testHeaderBorderEdges();
  testPopupAutoSizeAndAlignment();
  testScreenAnchoredLayout();
  testFreeInkAppDispatchesScreenActions();
  testFreeInkAppHandlerOverflowFlag();
  testFreeInkAppSharedThemeRefFollowsAtomicSwap();
  testTextArea();
  testCapsuleSlider();
  testSliderRow();
  testSliderRowStepIcons();
  testPublicationPage();
  testPublicationPageDescriptionPainter();
  testCatalogShelves();
  testPublicationStylingAndButtons();
  testTileGrid();
  testSheet();
  testScreenControlCenterWrappers();

  std::printf("%d checks, %d failed\n", checksRun, checksFailed);
  return checksFailed == 0 ? 0 : 1;
}
