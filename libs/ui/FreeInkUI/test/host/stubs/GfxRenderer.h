#pragma once
// Stand-in for CrossPoint's GfxRenderer: every character is 10 px wide, lines
// are 20 px high, and drawText() records what it was asked to draw.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

enum class Color { Clear, White, LightGray, DarkGray, Black };

struct EpdFontFamily {
  enum Style { REGULAR = 0, BOLD = 1, ITALIC = 2, BOLD_ITALIC = 3, SUP = 4, SUB = 8 };
  struct Glyph {
    int width, height, left, top;
  };
  struct Data {
    int ascender;
  };
  const Glyph* getGlyph(uint32_t, Style) const { return nullptr; }
  const Data* getData(Style) const { return nullptr; }
};

class GfxRenderer {
 public:
  struct Run {
    int fontId;
    int x, y;
    std::string text;
    EpdFontFamily::Style style;
  };
  mutable std::vector<Run> runs;
  std::map<int, int> lineHeights;

  int getScreenWidth() const { return 480; }
  int getScreenHeight() const { return 800; }
  int getOrientation() const { return 0; }
  void getOrientedViewableTRBL(int* t, int* r, int* b, int* l) const { *t = *r = *b = *l = 0; }
  const std::map<int, EpdFontFamily>& getFontMap() const { return fonts; }
  int getLineHeight(int fontId) const {
    const auto it = lineHeights.find(fontId);
    return it != lineHeights.end() ? it->second : 20;
  }
  int getFontAscenderSize(int) const { return 15; }

  int getTextWidth(int, const char* text, EpdFontFamily::Style = EpdFontFamily::REGULAR) const {
    int n = 0;
    for (; *text; ++text) n += (*text & 0xC0) != 0x80;
    return n * 10;
  }
  void drawText(int fontId, int x, int y, const char* text, bool = true,
                EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    runs.push_back({fontId, x, y, text, style});
  }
  void drawTextRotated90CW(int, int, int, const char*, bool = true,
                           EpdFontFamily::Style = EpdFontFamily::REGULAR) const {}

  std::string truncatedText(int font, const char* text, int width,
                            EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    std::string s = text;
    if (getTextWidth(font, text, style) <= width) return s;
    while (!s.empty() && getTextWidth(font, (s + "\xE2\x80\xA6").c_str(), style) > width) {
      while ((s.back() & 0xC0) == 0x80) s.pop_back();
      s.pop_back();
    }
    return s + "\xE2\x80\xA6";
  }
  // Breaks at spaces only, as the real one does: '\n' stays inside a word.
  std::vector<std::string> wrappedText(int font, const char* text, int width, int maxLines,
                                       EpdFontFamily::Style style = EpdFontFamily::REGULAR) const {
    std::vector<std::string> lines;
    std::string rest = text, line;
    while (!rest.empty()) {
      if (static_cast<int>(lines.size()) == maxLines - 1) {
        lines.push_back(truncatedText(font, (line.empty() ? rest : line + " " + rest).c_str(), width, style));
        return lines;
      }
      const size_t space = rest.find(' ');
      const std::string word = rest.substr(0, space);
      rest = space == std::string::npos ? "" : rest.substr(space + 1);
      const std::string longer = line.empty() ? word : line + " " + word;
      if (getTextWidth(font, longer.c_str(), style) <= width) {
        line = longer;
      } else if (!line.empty()) {
        lines.push_back(line);
        line.clear();
        rest = rest.empty() ? word : word + " " + rest;
      } else {
        const size_t fit = static_cast<size_t>(width / 10);
        lines.push_back(word.substr(0, fit));
        rest = rest.empty() ? word.substr(fit) : word.substr(fit) + " " + rest;
      }
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
  }

  void drawPixel(int, int, bool = true) const {}
  void drawLine(int, int, int, int, int, bool) const {}
  void drawRect(int, int, int, int, int, bool) const {}
  void fillRect(int, int, int, int, bool = true) const {}
  void fillRectDither(int, int, int, int, Color) const {}
  void drawRoundedRect(int, int, int, int, int, int, bool) const {}
  void drawRoundedRect(int, int, int, int, int, int, bool, bool, bool, bool, bool) const {}
  void fillRoundedRect(int, int, int, int, int, Color) const {}
  void fillRoundedRect(int, int, int, int, int, bool, bool, bool, bool, Color) const {}
  void fillPolygon(const int*, const int*, int, bool = true) const {}

 private:
  std::map<int, EpdFontFamily> fonts;
};
