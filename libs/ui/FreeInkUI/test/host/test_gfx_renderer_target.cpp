// Text through GfxRendererTarget (the CrossPoint adapter) must break lines the
// way layoutText(), and so every other DrawTarget, does.
#include <FreeInkUIGfxRenderer.h>

#include <cstdio>

using namespace freeink::ui;

static int failures = 0;

static void check(const char* text, const int width, const uint8_t maxLines) {
  GfxRenderer renderer;
  GfxRendererTarget target(renderer);
  TextStyle style;
  style.font = GfxRendererTarget::FONT_BODY;
  style.maxLines = maxLines;
  const Rect rect{0, 0, static_cast<int16_t>(width), 200};

  std::string want, got;
  layoutText(target, rect, text, style, [&](const char* line, const Rect r) {
    if (*line) want += std::to_string(r.y) + ":" + line + "|";
  });
  target.text(rect, text, style);
  for (const auto& run : renderer.runs)
    if (!run.text.empty()) got += std::to_string(run.y) + ":" + run.text + "|";
  if (want == got) return;
  ++failures;
  printf("FAIL width=%d lines=%d\n  want %s\n  got  %s\n", width, maxLines, want.c_str(), got.c_str());
}

static void checkReaderFontAndItalic() {
  GfxRenderer renderer;
  renderer.lineHeights[101] = 24;
  renderer.lineHeights[202] = 30;
  GfxRendererTarget target(renderer);
  target.setFont(GfxRendererTarget::FONT_BODY, 101);

  // Unbound FONT_READER falls back to FONT_BODY.
  if (target.lineHeight(GfxRendererTarget::FONT_READER) != 24) {
    ++failures;
    printf("FAIL unbound FONT_READER lineHeight: got %d want 24\n",
           target.lineHeight(GfxRendererTarget::FONT_READER));
  }
  TextStyle style;
  style.font = GfxRendererTarget::FONT_READER;
  target.text(Rect{0, 0, 200, 40}, "unbound", style);
  if (renderer.runs.empty() || renderer.runs.back().fontId != 101 ||
      renderer.runs.back().style != EpdFontFamily::REGULAR) {
    ++failures;
    printf("FAIL unbound FONT_READER dispatch\n");
  }

  // Bound FONT_READER dispatches to its bound font id and maps bold/italic styles.
  target.setFont(GfxRendererTarget::FONT_READER, 202);
  if (target.lineHeight(GfxRendererTarget::FONT_READER) != 30) {
    ++failures;
    printf("FAIL bound FONT_READER lineHeight: got %d want 30\n",
           target.lineHeight(GfxRendererTarget::FONT_READER));
  }
  struct Case {
    bool bold;
    bool italic;
    EpdFontFamily::Style want;
  };
  const Case cases[] = {
      {false, false, EpdFontFamily::REGULAR},
      {true, false, EpdFontFamily::BOLD},
      {false, true, EpdFontFamily::ITALIC},
      {true, true, EpdFontFamily::BOLD_ITALIC},
  };
  for (const Case& c : cases) {
    renderer.runs.clear();
    TextStyle st;
    st.font = GfxRendererTarget::FONT_READER;
    st.bold = c.bold;
    st.italic = c.italic;
    target.text(Rect{0, 0, 200, 40}, "styled", st);
    if (renderer.runs.size() != 1 || renderer.runs[0].fontId != 202 ||
        renderer.runs[0].style != c.want) {
      ++failures;
      printf("FAIL bold=%d italic=%d: got font=%d style=%d\n", c.bold, c.italic,
             renderer.runs.empty() ? -1 : renderer.runs[0].fontId,
             renderer.runs.empty() ? -1 : static_cast<int>(renderer.runs[0].style));
    }
  }
}

int main() {
  for (const char* text : {
           "hello",                         // no breaks: unchanged
           "hello world again",             //
           "one\ntwo",                      // short enough for one line
           "one\n\ntwo",                    // a blank line is kept
           "one\ntwo\n",                    // none after the last one
           "\none",                         //
           "hello world again\nand more",   // wrapped and broken
           "abcdefghijklmnopqrstuv\nxyz",   // a word wider than the box
           "caf\xC3\xA9 au lait\nth\xC3\xA9",  //
       }) {
    for (const int width : {120, 200, 460})
      for (const uint8_t maxLines : {1, 2, 3, 8}) check(text, width, maxLines);
  }
  checkReaderFontAndItalic();
  if (failures == 0) printf("GfxRendererTarget text: all passed\n");
  return failures != 0;
}
