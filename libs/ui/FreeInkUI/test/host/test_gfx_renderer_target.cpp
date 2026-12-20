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
  if (failures == 0) printf("GfxRendererTarget text: all passed\n");
  return failures != 0;
}
