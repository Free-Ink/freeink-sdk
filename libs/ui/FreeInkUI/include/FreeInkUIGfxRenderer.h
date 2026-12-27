#pragma once

// Optional adapter: FreeInkUI DrawTarget backed by the GfxRenderer used in
// CrossPoint and CrossInk (the same class in both forks). Header-only and
// include-driven like FreeInkUIInputManager.h — FreeInkUI itself stays
// dependency-free, and this header only compiles in firmwares that provide
// <GfxRenderer.h>.
//
// Components draw through this class so the firmware's fonts, bidi,
// truncation, dithering, and framebuffer management stay centralized in
// GfxRenderer. FreeInkUI font ids are small slots (FONT_SMALL/BODY/TITLE);
// setFont() binds each slot to a real GfxRenderer font id.

#include <FreeInkUI.h>

// Only compile the adapter when the firmware actually provides GfxRenderer.
// Without this guard, merely including this header (directly or transitively)
// in an SDK app that has no GfxRenderer hard-fails the build. Apps that don't
// use CrossPoint should draw through FreeInkUIDisplayTarget.h instead.
#if __has_include(<GfxRenderer.h>)
#define FREEINK_HAVE_GFX_RENDERER 1
#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace freeink {
namespace ui {

namespace detail {
template <typename Renderer, typename = void>
struct HasUiScale : std::false_type {};
template <typename Renderer>
struct HasUiScale<Renderer, std::void_t<decltype(std::declval<const Renderer&>().uiScale())>> : std::true_type {};

// The renderer's UI scale: the factor between its glyph metrics (physical
// pixels) and the units its rects use. A GfxRenderer without uiScale() draws
// unscaled, so its factor is 1.
template <typename Renderer>
float uiScaleOf(const Renderer& renderer) {
  if constexpr (HasUiScale<Renderer>::value) {
    return renderer.uiScale();
  } else {
    (void)renderer;
    return 1.0f;
  }
}
}  // namespace detail

class GfxRendererTarget final : public DrawTarget {
 public:
  static constexpr FontId FONT_SMALL = 0;
  static constexpr FontId FONT_BODY = 1;
  static constexpr FontId FONT_TITLE = 2;
  // Status/label chrome (header battery percent, clock). Follows FONT_SMALL
  // unless bound explicitly, so apps whose FONT_SMALL scales with the UI can
  // pin chrome to a fixed size without touching list subtitles.
  static constexpr FontId FONT_LABEL = 3;
  // Optional fixed Noto Sans sizes. Slots 0-3 retain their existing IDs.
  static constexpr FontId FONT_NOTOSANS_12 = 4;
  static constexpr FontId FONT_NOTOSANS_14 = 5;
  static constexpr FontId FONT_NOTOSANS_16 = 6;
  static constexpr FontId FONT_NOTOSANS_18 = 7;
  // User-configured reader body font (e.g. CrossPoint's reader font & size).
  // Follows FONT_BODY unless bound explicitly.
  static constexpr FontId FONT_READER = 8;
  static constexpr size_t FONT_SLOTS = 9;

  explicit GfxRendererTarget(const GfxRenderer& renderer, const bool hasTouch = false)
      : renderer(renderer), hasTouch_(hasTouch) {
    for (size_t i = 0; i < FONT_SLOTS; ++i) fonts[i] = 0;
  }

  Rect clipRect() const override { return clip_; }
  bool setClipRect(Rect rect) override {
    if (!trySetClip(renderer, rect, 0)) return false;
    clip_ = rect;
    return true;
  }

  template <typename R>
  static auto trySetClip(const R& r, Rect rect, int)
      -> decltype(r.setClipRect(rect.x, rect.y, rect.width, rect.height), true) {
    r.setClipRect(rect.x, rect.y, rect.width, rect.height);
    return true;
  }
  template <typename R>
  static bool trySetClip(const R&, Rect, long) { return false; }

  void setFont(const FontId slot, const int gfxFontId) {
    if (slot < FONT_SLOTS) fonts[slot] = gfxFontId;
  }

  DeviceContext deviceContext() const {
    DeviceContext device;
    device.width = static_cast<int16_t>(renderer.getScreenWidth());
    device.height = static_cast<int16_t>(renderer.getScreenHeight());
    device.orientation = static_cast<Orientation>(renderer.getOrientation());
    // Same inverse-of-render-rotation selector as DisplayTarget: this makes
    // touchToLogical() agree case-for-case with GfxRenderer::tapToLogical, so
    // FreeInkUI components and the firmware's own tap path map taps identically.
    device.touchOrientation = touchOrientationFor(device.orientation);
    device.hasButtons = true;
    device.hasTouch = hasTouch_;
    // Board viewable insets (bezel / rounded-corner clearance), oriented to the
    // current rotation, become the fui safe area — so every fui screen's body,
    // list, and popups lay out inside the bezel automatically. Zero on
    // rectangular panels. Insets order is {top, right, bottom, left}.
    int viTop = 0, viRight = 0, viBottom = 0, viLeft = 0;
    renderer.getOrientedViewableTRBL(&viTop, &viRight, &viBottom, &viLeft);
    device.safeArea = Insets{static_cast<int16_t>(viTop), static_cast<int16_t>(viRight),
                             static_cast<int16_t>(viBottom), static_cast<int16_t>(viLeft)};
    return device;
  }

  Size measureText(const FontId font, const char* text, const TextStyle style) const override {
    if (!text) return {};
    const int fontId = gfxFont(font);
    return Size{static_cast<int16_t>(renderer.getTextWidth(fontId, text, fontStyle(style))),
                static_cast<int16_t>(renderer.getLineHeight(fontId))};
  }

  int16_t lineHeight(const FontId font) const override {
    return static_cast<int16_t>(renderer.getLineHeight(gfxFont(font)));
  }

  // Ink from glyph metrics: drawText puts the baseline `ascender` below the
  // line top, and a glyph's ink starts `top` above the baseline.
  // ASCII only (status labels, clocks); other text keeps the line box.
  Rect inkBounds(const FontId font, const char* text, const TextStyle style) const override {
    const Rect lineBox = DrawTarget::inkBounds(font, text, style);
    const int fontId = gfxFont(font);
    const auto it = renderer.getFontMap().find(fontId);
    if (!text || it == renderer.getFontMap().end()) return lineBox;
    // Glyph metrics are physical pixels; work in physical, return logical.
    const float scale = detail::uiScaleOf(renderer);
    const int ascender = it->second.getData(EpdFontFamily::REGULAR)->ascender;
    int top = static_cast<int>(lroundf(lineBox.height * scale));
    int bottom = 0;
    for (const char* p = text; *p; ++p) {
      if (static_cast<unsigned char>(*p) >= 0x80) return lineBox;
      const auto glyph = it->second.getGlyph(static_cast<uint32_t>(*p), fontStyle(style));
      if (!glyph || glyph->height <= 0) continue;
      top = std::min(top, ascender - static_cast<int>(glyph->top));
      bottom = std::max(bottom, ascender - static_cast<int>(glyph->top) + static_cast<int>(glyph->height));
    }
    if (top >= bottom) return lineBox;
    const int logicalTop = static_cast<int>(lroundf(top / scale));
    const int logicalBottom = static_cast<int>(lroundf(bottom / scale));
    return Rect{0, static_cast<int16_t>(logicalTop), lineBox.width, static_cast<int16_t>(logicalBottom - logicalTop)};
  }

  void fill(const Rect rect, const Paint paint, const uint8_t radius = 0,
            const uint8_t corners = CornersAll) override {
    if (rect.empty()) return;
    switch (paint.kind) {
      case PaintKind::Solid:
      case PaintKind::Dither:
        if (paint.color == Color::Transparent) break;
        if (radius > 0) {
          // fillRoundedRect dithers through the same Color levels.
          if (corners == CornersAll) {
            renderer.fillRoundedRect(rect.x, rect.y, rect.width, rect.height, radius, gfxColor(paint.color));
          } else {
            renderer.fillRoundedRect(rect.x, rect.y, rect.width, rect.height, radius, (corners & CornerTopLeft) != 0,
                                     (corners & CornerTopRight) != 0, (corners & CornerBottomLeft) != 0,
                                     (corners & CornerBottomRight) != 0, gfxColor(paint.color));
          }
        } else if (paint.kind == PaintKind::Solid && (paint.color == Color::Black || paint.color == Color::White)) {
          renderer.fillRect(rect.x, rect.y, rect.width, rect.height, paint.color == Color::Black);
        } else {
          renderer.fillRectDither(rect.x, rect.y, rect.width, rect.height, gfxColor(paint.color));
        }
        break;
      case PaintKind::Bitmap:
        bitmap(rect, paint.bitmap.bitmap, paint.bitmap.mode, Paint::solid(Color::Black));
        break;
      case PaintKind::None:
      default:
        break;
    }
  }

  void stroke(const Rect rect, const Paint paint, const uint8_t width, const uint8_t radius = 0,
              const uint8_t corners = CornersAll) override {
    if (rect.empty() || width == 0 || paint.kind == PaintKind::None) return;
    if (paint.kind == PaintKind::Dither && radius == 0) {
      // Square dithered border as four edge bands; drawRect() is 1-bit only.
      const int inner = rect.height > 2 * width ? rect.height - 2 * width : 0;
      renderer.fillRectDither(rect.x, rect.y, rect.width, width, gfxColor(paint.color));
      renderer.fillRectDither(rect.x, rect.y + rect.height - width, rect.width, width, gfxColor(paint.color));
      if (inner > 0) {
        renderer.fillRectDither(rect.x, rect.y + width, width, inner, gfxColor(paint.color));
        renderer.fillRectDither(rect.x + rect.width - width, rect.y + width, width, inner, gfxColor(paint.color));
      }
      return;
    }
    const bool black = paint.color != Color::White;
    if (radius > 0) {
      if (corners == CornersAll) {
        renderer.drawRoundedRect(rect.x, rect.y, rect.width, rect.height, width, radius, black);
      } else {
        renderer.drawRoundedRect(rect.x, rect.y, rect.width, rect.height, width, radius,
                                 (corners & CornerTopLeft) != 0, (corners & CornerTopRight) != 0,
                                 (corners & CornerBottomLeft) != 0, (corners & CornerBottomRight) != 0, black);
      }
    } else {
      renderer.drawRect(rect.x, rect.y, rect.width, rect.height, width, black);
    }
  }

  void line(const Point from, const Point to, const uint8_t width, const Paint paint) override {
    if (paint.kind == PaintKind::None) return;
    renderer.drawLine(from.x, from.y, to.x, to.y, width, paint.color != Color::White);
  }

  void triangle(const Point a, const Point b, const Point c, const Paint paint) override {
    if (paint.kind == PaintKind::None) return;
    const int xs[3] = {a.x, b.x, c.x};
    const int ys[3] = {a.y, b.y, c.y};
    renderer.fillPolygon(xs, ys, 3, paint.color != Color::White);
  }

  // Dithered (gray) text needs GfxRenderer::drawTextDither /
  // drawTextRotated90CWDither. Firmwares that predate them still compile:
  // each helper's method-calling overload only instantiates when the renderer
  // has the method (the int/long parameter breaks the tie in its favor);
  // otherwise the fallback overload wins, returns false, and the caller draws
  // solid ink -- the old collapse-to-black behavior. The renderer type must
  // arrive as a template parameter so the lookup is dependent; naming
  // GfxRenderer directly would hard-require the newer API again.
  template <typename R>
  static auto tryDrawTextDither(const R& r, const int fontId, const int x, const int y, const char* line,
                                const ::Color color, const EpdFontFamily::Style st, int)
      -> decltype(r.drawTextDither(fontId, x, y, line, color, st), true) {
    r.drawTextDither(fontId, x, y, line, color, st);
    return true;
  }
  template <typename R>
  static bool tryDrawTextDither(const R&, int, int, int, const char*, ::Color, EpdFontFamily::Style, long) {
    return false;
  }
  template <typename R>
  static auto tryDrawTextRotatedDither(const R& r, const int fontId, const int x, const int y, const char* line,
                                       const ::Color color, const EpdFontFamily::Style st, int)
      -> decltype(r.drawTextRotated90CWDither(fontId, x, y, line, color, st), true) {
    r.drawTextRotated90CWDither(fontId, x, y, line, color, st);
    return true;
  }
  template <typename R>
  static bool tryDrawTextRotatedDither(const R&, int, int, int, const char*, ::Color, EpdFontFamily::Style, long) {
    return false;
  }

  // GfxRenderer::wrappedText() breaks at spaces only and would draw '\n' as a
  // missing glyph, so wrap each paragraph by itself. Same rules as layoutText():
  // blank lines are kept, and an ellipsis marks text past the last line.
  std::vector<std::string> wrappedParagraphs(const int fontId, const char* text, const int width,
                                             const size_t maxLines, const EpdFontFamily::Style epdStyle) const {
    std::vector<std::string> lines;
    while (*text != '\0' && lines.size() < maxLines) {
      const std::string paragraph(text, strcspn(text, "\n"));
      text += paragraph.size();
      if (*text == '\n') ++text;
      if (paragraph.empty()) {
        lines.emplace_back();
        continue;
      }
      for (auto& line : renderer.wrappedText(fontId, paragraph.c_str(), width,
                                             static_cast<int>(maxLines - lines.size()), epdStyle)) {
        lines.push_back(std::move(line));
      }
    }
    if (*text != '\0' && !lines.empty()) {
      static constexpr char ELLIPSIS[] = "\xE2\x80\xA6";
      std::string& last = lines.back();
      if (last.size() < 3 || last.compare(last.size() - 3, 3, ELLIPSIS) != 0) {
        last = renderer.truncatedText(fontId, (last + ELLIPSIS).c_str(), width, epdStyle);
      }
    }
    return lines;
  }

  void text(const Rect rect, const char* text, const TextStyle style) override {
    if (!text || rect.empty()) return;
    const int fontId = gfxFont(style.font);
    const EpdFontFamily::Style epdStyle = fontStyle(style);
    // A solid foreground maps to the legacy 1-bit `black` flag; a dithered
    // foreground (a disabled row's dither(LightGray)) is passed through to the
    // renderer's dithered text path so it renders gray instead of solid black.
    // `inverted` marks paper-colored text (textStyleWithForeground sets it
    // alongside a White color for labels on filled elements); honor it as
    // "draw paper", NOT as a color flip -- flipping the White-and-inverted
    // pair lands back on black and paints filled tiles' labels invisible.
    const Color inkColor = style.inverted ? Color::White : style.color;
    const bool black = inkColor == Color::Black;
    const bool dithered = inkColor != Color::Black && inkColor != Color::White;
    const int lh = renderer.getLineHeight(fontId);
    const uint8_t maxLines = style.maxLines > 0 ? style.maxLines : 1;

    if (style.rotation != Rotation::None) {
      // Single-line rotated text. This renderer natively supports CW90 (text
      // flows top-to-bottom along the rect's left edge); other rotations draw
      // unrotated, horizontally centered, as a visible-but-degraded fallback.
      if (style.rotation == Rotation::CW90) {
        // drawTextRotated90CW renders upward from the given y (the y is the
        // bottom end of the run), so alignment offsets place that end.
        const std::string textLine = renderer.truncatedText(fontId, text, rect.height, epdStyle);
        const int textLen = renderer.getTextWidth(fontId, textLine.c_str(), epdStyle);
        int y = rect.y + textLen;  // Left = run starts at the rect top
        if (style.align == TextAlign::Center) y = rect.y + (rect.height + textLen) / 2;
        if (style.align == TextAlign::Right) y = rect.bottom();
        const int x = rect.x + std::max(0, (rect.width - lh) / 2);
        if (dithered && tryDrawTextRotatedDither(renderer, fontId, x, y, textLine.c_str(), gfxColor(inkColor),
                                                 epdStyle, 0)) {
          return;
        }
        renderer.drawTextRotated90CW(fontId, x, y, textLine.c_str(), black || dithered, epdStyle);
        return;
      }
    }

    const auto drawAligned = [&](const char* textLine, const int y) {
      int x = rect.x;
      int drawY = y;
      if (style.align != TextAlign::Left) {
        const int textW = renderer.getTextWidth(fontId, textLine, epdStyle);
        x = style.align == TextAlign::Center ? rect.x + (rect.width - textW) / 2 : rect.x + rect.width - textW;
        if (x < rect.x) x = rect.x;
      }
      // Single digits need ink centering: getTextWidth includes the left
      // bearing, while drawText adds it again to the pen origin. Line-box
      // centering also leaves the numeral low when the font has tall ascenders.
      if (style.align == TextAlign::Center && textLine[0] >= '0' && textLine[0] <= '9' && textLine[1] == '\0' &&
          (epdStyle & (EpdFontFamily::SUP | EpdFontFamily::SUB)) == 0) {
        const auto& fonts = renderer.getFontMap();
        const auto font = fonts.find(fontId);
        // `auto` and a scoped if, rather than naming the type and comparing a ternary against
        // nullptr, so this compiles whatever getGlyph() returns. Some consumers hand back a
        // `const EpdGlyph*`; others a resolved value type, because a font may store its glyph
        // records in more than one shape and no single pointer can then serve them all. Both
        // spellings are testable for presence and read their metrics through `->`.
        if (font != fonts.end()) {
          const auto glyph = font->second.getGlyph(static_cast<uint32_t>(textLine[0]), epdStyle);
          // Glyph metrics are physical pixels; rect and the ascender are logical.
          const float scale = detail::uiScaleOf(renderer);
          const auto logical = [scale](const int v) { return static_cast<int>(lroundf(v / scale)); };
          const int glyphW = glyph ? logical(glyph->width) : 0;
          const int glyphH = glyph ? logical(glyph->height) : 0;
          if (glyphW > 0 && glyphH > 0 && glyphW <= rect.width && glyphH <= rect.height) {
            x = rect.x + (rect.width - glyphW) / 2 - logical(glyph->left);
            drawY = rect.y + (rect.height - glyphH) / 2 + logical(glyph->top) - renderer.getFontAscenderSize(fontId);
          }
        }
      }
      if (dithered && tryDrawTextDither(renderer, fontId, x, drawY, textLine, gfxColor(inkColor), epdStyle, 0)) {
        return;
      }
      renderer.drawText(fontId, x, drawY, textLine, black || dithered, epdStyle);
    };

    // Fast path for the common case: text that already fits on one line draws
    // straight from the caller's buffer after a single measure — no truncation
    // string, and for maxLines > 1 no word-splitting wrap walk (whose per-word
    // re-measures made every wrapped-capable label pay for wrapping it never
    // needed). Matters on e-paper list screens that rebuild every row per
    // repaint.
    const bool hardBreaks = strchr(text, '\n') != nullptr;
    if (!hardBreaks && renderer.getTextWidth(fontId, text, epdStyle) <= rect.width) {
      drawAligned(text, rect.y + std::max(0, (rect.height - lh) / 2));
      return;
    }

    if (!hardBreaks && maxLines == 1) {
      const std::string textLine = renderer.truncatedText(fontId, text, rect.width, epdStyle);
      drawAligned(textLine.c_str(), rect.y + std::max(0, (rect.height - lh) / 2));
      return;
    }

    const std::vector<std::string> lines = hardBreaks
                                               ? wrappedParagraphs(fontId, text, rect.width, maxLines, epdStyle)
                                               : renderer.wrappedText(fontId, text, rect.width, maxLines, epdStyle);
    const int blockH = static_cast<int>(lines.size()) * lh;
    int y = rect.y + std::max(0, (rect.height - blockH) / 2);
    for (const auto& textLine : lines) {
      drawAligned(textLine.c_str(), y);
      y += lh;
    }
  }

  void bitmap(const Rect rect, const BitmapRef bitmap, const BitmapMode mode,
              const Paint foreground = Paint::solid(Color::Black),
              const Rotation rotation = Rotation::None) override {
    if (!bitmap || rect.empty()) return;

    // BW1 (set bit = ink) and Mask1 (Icon convention: bit 0 = ink), both
    // row-major natural orientation — same contract as DisplayTarget, so one
    // BitmapRef renders identically on either target. The SDK's shared
    // sampling helper folds the Mask1 polarity and handles every BitmapMode
    // (including Stretch/Contain/Cover scaling and tiling); each ink pixel
    // lands via drawPixel — adequate for icons and pattern fills on a 1-bit
    // panel. Note: GfxRenderer::drawIcon's pre-rotated asset layout is NOT
    // this contract; convert such assets before wrapping them in a BitmapRef.
    if (bitmap.format != BitmapFormat::BW1 && bitmap.format != BitmapFormat::Mask1) return;
    const bool black = foreground.color != Color::White;
#ifdef GFX_RENDERER_HAS_DRAW_MASK
    // A renderer with drawMask() scales the bitmap itself, which stays smooth
    // under a UI scale where per-pixel plotting would repeat each source pixel
    // as a block. Same placement as forEachBitmapPixel; tiles, rotations and
    // Cover overflow keep the per-pixel path.
    if (rotation == Rotation::None && mode != BitmapMode::Tile && mode != BitmapMode::TileX &&
        mode != BitmapMode::TileY) {
      int dstW = bitmap.width;
      int dstH = bitmap.height;
      if (mode == BitmapMode::Stretch) {
        dstW = rect.width;
        dstH = rect.height;
      } else if (mode == BitmapMode::Contain || mode == BitmapMode::Cover) {
        const int32_t byW = (static_cast<int32_t>(rect.width) << 8) / bitmap.width;
        const int32_t byH = (static_cast<int32_t>(rect.height) << 8) / bitmap.height;
        const int32_t scale = mode == BitmapMode::Contain ? (byW < byH ? byW : byH) : (byW > byH ? byW : byH);
        dstW = static_cast<int>((bitmap.width * scale) >> 8);
        dstH = static_cast<int>((bitmap.height * scale) >> 8);
      }
      if (dstW > 0 && dstH > 0 && dstW <= rect.width && dstH <= rect.height) {
        renderer.drawMask(bitmap.data, bitmap.width, bitmap.height, bitmap.format == BitmapFormat::Mask1,
                          rect.x + (rect.width - dstW) / 2, rect.y + (rect.height - dstH) / 2, dstW, dstH, black);
        return;
      }
    }
#endif
    forEachBitmapPixel(
        rect, bitmap, mode, [&](const int16_t px, const int16_t py) { renderer.drawPixel(px, py, black); },
        rotation);
  }

 private:
  Rect clip_{0, 0, 32767, 32767};
  const GfxRenderer& renderer;
  bool hasTouch_ = false;
  int fonts[FONT_SLOTS];

  int gfxFont(const FontId slot) const {
    // FONT_LABEL follows FONT_SMALL until an app binds it explicitly.
    if (slot == FONT_LABEL && fonts[FONT_LABEL] == 0) return fonts[FONT_SMALL];
    // FONT_READER follows FONT_BODY until a firmware binds the reader font.
    if (slot == FONT_READER && fonts[FONT_READER] == 0) return fonts[FONT_BODY];
    return slot < FONT_SLOTS ? fonts[slot] : fonts[FONT_BODY];
  }

  // FreeInkUI colors map onto GfxRenderer's Bayer dither levels.
  static ::Color gfxColor(const Color color) {
    switch (color) {
      case Color::White:
        return ::Color::White;
      case Color::LightGray:
        return ::Color::LightGray;
      case Color::DarkGray:
        return ::Color::DarkGray;
      case Color::Black:
        return ::Color::Black;
      case Color::Transparent:
      default:
        return ::Color::Clear;
    }
  }

  static EpdFontFamily::Style fontStyle(const TextStyle& style) {
    if (style.bold && style.italic) return EpdFontFamily::BOLD_ITALIC;
    if (style.bold) return EpdFontFamily::BOLD;
    if (style.italic) return EpdFontFamily::ITALIC;
    return EpdFontFamily::REGULAR;
  }
};

template <size_t MaxInteractions = 1>
class GfxRendererFrame {
 public:
  explicit GfxRendererFrame(const GfxRenderer& renderer, const int smallFontId = 0, const int bodyFontId = 0,
                            const int titleFontId = 0)
      // Frame stores a const DeviceContext&; keep the context as a member so
      // it outlives the frame (a deviceContext() temporary would dangle and
      // corrupt every registered hit rect).
      : target(renderer), device(target.deviceContext()), frame(target, device, input, interactions) {
    target.setFont(GfxRendererTarget::FONT_SMALL, smallFontId);
    target.setFont(GfxRendererTarget::FONT_BODY, bodyFontId);
    target.setFont(GfxRendererTarget::FONT_TITLE, titleFontId);
    target.setFont(GfxRendererTarget::FONT_LABEL, smallFontId);
  }

  GfxRendererTarget target;
  DeviceContext device;
  InputSnapshot input{};
  InteractionBuffer<MaxInteractions> interactions;
  Frame<MaxInteractions> frame;
};

}  // namespace ui
}  // namespace freeink

#endif  // __has_include(<GfxRenderer.h>)
