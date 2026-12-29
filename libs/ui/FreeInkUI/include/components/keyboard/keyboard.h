#pragma once

#include <type_traits>

#include "../../FreeInkUICore.h"
#include "../controls/button.h"
#include "../keyboard/key-grid.h"

namespace freeink {
namespace ui {

constexpr int16_t QWERTY_KEY_SHIFT = -1;
constexpr int16_t QWERTY_KEY_MODE = -2;
// -3 is taken by app-defined keys downstream (CrossPoint's URL panel toggle),
// so the script switch takes -4.
constexpr int16_t QWERTY_KEY_LANG = -4;
constexpr int16_t QWERTY_KEY_BACKSPACE = 8;
constexpr int16_t QWERTY_KEY_ENTER = 13;
constexpr int16_t QWERTY_KEY_SPACE = 32;

// Layouts are grouped by script. A build ships all of them in flash; which ones
// a user can reach is the app's decision, so nothing here assumes a pairing
// between UI language and available layouts.
enum class KeyboardLayoutId : uint8_t {
  QwertyEn,
  AzertyFr,
  QwertzDe,
  SpanishEs,
  // ЙЦУКЕН family. Each ships as two explicit layers (shift picks between them)
  // because Cyrillic has no single-key case toggle the way the Latin layouts
  // do; the long-press case flip is handled by keyboardAltOutputFor.
  //
  // The four differ only in which letters occupy a handful of slots. Ukrainian
  // reaches ґ, and Kazakh its nine extra letters, by long-press rather than
  // dedicated keys — a 480px panel has no room for a wider grid.
  CyrillicRu,
  CyrillicUk,
  CyrillicBe,
  CyrillicKk,
  // Hebrew: no letter case, so a single layer and no shift key. Right-to-left
  // is the renderer's job -- the layout inserts code points in logical order.
  HebrewIl,
  // Arabic: same shape as Hebrew -- no case, one layer, no shift, RTL left to
  // the renderer. Standard 101 arrangement; alef madda long-presses off أ.
  ArabicAr,
  // Greek: the standard Greek arrangement on the QWERTY grid, two explicit
  // layers like Cyrillic. Vowels long-press to their tonos form, and ι/υ have
  // their own dialytika keys, so every monotonic letter is reachable.
  GreekEl,
};

struct KeyboardKey {
  const char* label = nullptr;   // UTF-8 visual label; null on keys drawn as a glyph.
  const char* output = nullptr;  // UTF-8 text the app may insert for normal keys.
  KeyKind kind = KeyKind::Normal;
  State state = StateNormal;
  int16_t value = 0;       // Stable key id returned in ActionEvent::value.
  uint8_t widthUnits = 1;  // Relative visual width within the row.
  bool enabled = true;
  // UTF-8 alternate output for normal keys: drawn as a small corner hint and
  // inserted on long-press (ActionEvent::longPress; see keyboardAltOutputFor).
  const char* alt = nullptr;
};

struct KeyboardRow {
  const KeyboardKey* keys = nullptr;
  uint8_t count = 0;
  uint8_t insetUnits = 0;
  // Keep this row's character keys uniform, but size them independently of
  // wider rows in the same layout (for example, ten digits above twelve letters).
  bool independentKeyWidth = false;
};

struct KeyboardLayout {
  const KeyboardRow* rows = nullptr;
  uint8_t rowCount = 0;
};

struct KeyboardProps {
  const KeyboardLayout* layout = nullptr;
  ActionId keyAction = NO_ACTION;
  ActionId shiftAction = NO_ACTION;
  ActionId modeAction = NO_ACTION;
  ActionId langAction = NO_ACTION;
  ActionId deleteAction = NO_ACTION;
  ActionId okAction = NO_ACTION;
  // Optional localized labels for KeyKind::Ok / Shift / Mode keys. Layout
  // tables are static (built before any locale is loaded), so the app supplies
  // the translated string per frame; nullptr keeps the table label. The mode
  // key's label depends on the active layer ("?123" vs "abc"), so the app
  // passes the one matching the layout it is rendering.
  const char* okLabel = nullptr;
  const char* shiftLabel = nullptr;
  const char* modeLabel = nullptr;
  uint16_t inputMask = InputDefault;
  int16_t selectedIndex = -1;
  // Use the body font for primary labels; alternates retain the small font.
  TextStyle labelText{FONT_SLOT_BODY};
  // Style for the small corner hint drawn on keys that define `alt`. The
  // color follows the key's resolved foreground; set the font here (typically
  // the small slot).
  TextStyle altText{};
  StyleSet keyStyles{};
  Insets padding{4, 4, 4, 4};
  int16_t gap = 6;
  int16_t minTouchSize = 28;
  uint8_t keyRadius = 3;
  // Extra hit area below the last row's keys. Fingers occlude the key being
  // pressed and land low, and the last row has no key beneath it to catch the
  // miss — extend its hit band down to whatever sits below (hints bar, screen
  // edge). Visual rects are unchanged.
  int16_t bottomHitOverflow = 0;
  bool inactiveSelection = false;
  // Optional smaller type for localized Shift/Mode/OK labels; unset inherits labelText.
  TextStyle controlText{};
  // Vertical separation is independent of the horizontal key gap.
  int16_t rowGap = 6;
  // Geometry for keys with alternate hints. digitLabelOffsetX is signed:
  // negative moves a primary digit left, positive moves it right.
  int16_t altHintRightPadding = 10;
  int16_t altLabelGap = 4;
  int16_t digitLabelOffsetX = -6;
  // Appended fields preserve positional aggregate initialization.
  // Optional panel fill drawn behind the keys. The gaps and padding expose
  // this paint, allowing keys to stand apart from the surrounding screen.
  Paint background = Paint::dither(Color::LightGray);
  // An empty label leaves the outlined Space key clear; null draws its rule glyph.
  const char* spaceLabel = "";
  // Give every character key the same width across rows. Rows containing
  // letters, numbers, or symbols use the narrowest unit that fits any such
  // row, while control-only rows continue to fill their available width.
  bool uniformKeyWidth = true;
};

// Preferred total height for touch entry. Match the height of a character key
// to roughly 4/3 of a key in a ten-key row, capped at 56px (the normal reader
// keyboard height). A dedicated number row adds height instead of compressing
// the other rows. Callers using the low-level Rect API can reserve this height.
inline int16_t keyboardPreferredHeight(int16_t width, uint8_t rowCount, Insets padding = Insets{4, 4, 4, 4},
                                       int16_t rowGap = 6, int16_t minRowHeight = 28, int16_t keyGap = 6) {
  if (rowCount == 0) return 0;
  const int32_t usableWidth = static_cast<int32_t>(width) - padding.left - padding.right -
                              (keyGap > 0 ? keyGap : 0) * 9;
  int32_t rowHeight = usableWidth > 0 ? (usableWidth * 4 + 15) / 30 : 0;
  if (rowHeight < minRowHeight) rowHeight = minRowHeight;
  const int16_t maxRowHeight = minRowHeight > 56 ? minRowHeight : 56;
  if (rowHeight > maxRowHeight) rowHeight = maxRowHeight;
  if (rowHeight < 1) rowHeight = 1;
  const int32_t height =
      rowHeight * rowCount + (rowGap > 0 ? rowGap : 0) * (rowCount - 1) + padding.top + padding.bottom;
  return static_cast<int16_t>(height > 32767 ? 32767 : (height > 0 ? height : 1));
}

// `numberRow` prepends a dedicated digit row (with shift-symbol alternates on
// long-press) to the letter layers — for entry fields where digits must stay
// one tap away (passwords, hosts, ports). The symbol layers already carry
// digits, so they ignore the flag. Shift swaps the row to symbols-primary on
// Latin and Cyrillic layouts and picks their uppercase letter layer. Hebrew
// and Arabic have no case and keep the digit row unchanged.
//
// `langKey` puts a KeyKind::Lang key in the bottom row, for apps that let the
// user reach more than one script. It costs a slot in that row, so it is off by
// default. The non-Latin
// layouts ignore the flag and always carry the key: a keyboard with no Latin
// letters cannot type a Wi-Fi password or a URL, so there always has to be a
// way back.
const KeyboardLayout& builtinKeyboardLayout(KeyboardLayoutId id, bool shifted = false, bool symbols = false,
                                            bool numberRow = false, bool langKey = false);

// Caller-owned storage for buildKeyboardLayout(): one layer of a built-in
// layout, expanded on demand. Keep it for as long as the keyboard is on screen
// -- a member of the screen that owns the keyboard, say -- and build into it
// again whenever the layer changes (shift, symbols, script). A layout built
// into it stays valid until the next build into the same buffer.
//
// Only the character rows are copied in; the bottom control rows point at
// shared tables. About 1.2 KB on a 32-bit target.
struct KeyboardLayoutBuffer {
  // The widest built-in layer: a digit row over Arabic's 12/11/12 letters.
  static constexpr uint8_t MAX_KEYS = 48;
  static constexpr uint8_t MAX_ROWS = 5;
  // NUL-terminated label and alternate text for those keys.
  static constexpr uint16_t TEXT_BYTES = 256;

  // Every member starts initialised, like the key and row structs it holds:
  // a buffer is only ever read after a build, but a type that leaves 256 bytes
  // indeterminate is a static-analysis finding in every app that embeds it.
  KeyboardKey keys[MAX_KEYS];
  KeyboardRow rows[MAX_ROWS];
  KeyboardLayout layout;
  char text[TEXT_BYTES] = {};
};

// Exactly the layout builtinKeyboardLayout() returns for the same arguments --
// the same rows, keys, ids, widths and alternates -- built into `buffer`.
//
// builtinKeyboardLayout() keeps every layer of every layout expanded in flash,
// about 16 KB of tables on a 32-bit target. This keeps one compact
// description of each layout (about 2 KB) and expands only the layer asked
// for. An app that builds its layers here and never reaches
// builtinKeyboardLayout() -- directly, or through KeyboardEntry or
// FreeInkApp's qwertyKeyboard -- does not link the expanded tables at all.
const KeyboardLayout& buildKeyboardLayout(KeyboardLayoutBuffer& buffer, KeyboardLayoutId id, bool shifted = false,
                                          bool symbols = false, bool numberRow = false, bool langKey = false);

// The UTF-8 text a key id inserts under the given layout (nullptr for
// shift/mode/delete/OK and unknown ids). Keys report stable ids in
// ActionEvent::value — ASCII keys their code point, localized keys (é, ñ, ß)
// ids above 1000 — so casting the value to char corrupts non-ASCII layouts;
// always insert through this lookup.
const char* keyboardOutputFor(const KeyboardLayout& layout, int16_t value);

// The UTF-8 alternate a key id inserts on long-press. Explicit KeyboardKey::alt
// wins; letter keys without one fall back to the opposite case of the letter
// they type (the phone-keyboard hold-for-capital convention) — ASCII, Latin-1
// (but not ß), Greek Α-Ω/α-ω (but not ς) and Cyrillic U+0400..U+045F. Returns
// nullptr when the key has no alternate. The case-flip result lives in a
// static buffer — call from one task (the UI loop), and consume before the
// next call.
const char* keyboardAltOutputFor(const KeyboardLayout& layout, int16_t value);

enum class KeyboardActivationKind : uint8_t {
  None,
  Text,
  Shift,
  Mode,
  Language,
  Delete,
  Submit,
};

// Resolve a rendered key value into the semantic operation it represents.
// Text points into the layout (or keyboardAltOutputFor's short-lived static
// buffer) and must be consumed before the next alternate-output lookup.
struct KeyboardActivation {
  KeyboardActivationKind kind = KeyboardActivationKind::None;
  const char* text = nullptr;
  int16_t value = 0;
  bool longPress = false;

  explicit operator bool() const { return kind != KeyboardActivationKind::None; }
};

inline KeyboardActivation keyboardActivationFor(const KeyboardLayout& layout, const int16_t value,
                                                const bool longPress = false) {
  for (uint8_t row = 0; row < layout.rowCount; ++row) {
    for (uint8_t col = 0; col < layout.rows[row].count; ++col) {
      const KeyboardKey& key = layout.rows[row].keys[col];
      if (key.value != value || !key.enabled || key.kind == KeyKind::Disabled) continue;
      switch (key.kind) {
        case KeyKind::Normal:
        case KeyKind::Space: {
          const char* text = longPress ? keyboardAltOutputFor(layout, value) : nullptr;
          if (!text) text = keyboardOutputFor(layout, value);
          return KeyboardActivation{text ? KeyboardActivationKind::Text : KeyboardActivationKind::None, text, value,
                                    longPress};
        }
        case KeyKind::Shift:
          return KeyboardActivation{KeyboardActivationKind::Shift, nullptr, value, longPress};
        case KeyKind::Mode:
          return KeyboardActivation{KeyboardActivationKind::Mode, nullptr, value, longPress};
        case KeyKind::Lang:
          return KeyboardActivation{KeyboardActivationKind::Language, nullptr, value, longPress};
        case KeyKind::Delete:
          return KeyboardActivation{KeyboardActivationKind::Delete, nullptr, value, longPress};
        case KeyKind::Ok:
          return KeyboardActivation{KeyboardActivationKind::Submit, nullptr, value, longPress};
        case KeyKind::Disabled:
          break;
      }
    }
  }
  return KeyboardActivation{};
}

// Row/column focus model for irregular keyboard grids. Vertical movement maps
// the column proportionally between rows with different key counts; horizontal
// movement wraps within the current row.
class KeyboardNavigator {
 public:
  void reset(const int16_t row = 0, const int16_t col = 0) {
    row_ = row;
    col_ = col;
  }

  void clamp(const KeyboardLayout& layout) {
    if (!layout.rows || layout.rowCount == 0) {
      reset();
      return;
    }
    if (row_ < 0) row_ = 0;
    if (row_ >= layout.rowCount) row_ = static_cast<int16_t>(layout.rowCount - 1);
    const int16_t cols = layout.rows[row_].count;
    if (col_ < 0) col_ = 0;
    if (col_ >= cols) col_ = cols > 0 ? static_cast<int16_t>(cols - 1) : 0;
  }

  void moveRow(const KeyboardLayout& layout, const int16_t delta) {
    if (!layout.rows || layout.rowCount == 0) return;
    clamp(layout);
    const int16_t oldCols = layout.rows[row_].count;
    int16_t next = static_cast<int16_t>((row_ + delta) % layout.rowCount);
    if (next < 0) next = static_cast<int16_t>(next + layout.rowCount);
    row_ = next;
    const int16_t newCols = layout.rows[row_].count;
    if (oldCols > 0 && newCols > 0 && oldCols != newCols) {
      col_ = static_cast<int16_t>(col_ * newCols / oldCols);
    }
    clamp(layout);
  }

  void moveCol(const KeyboardLayout& layout, const int16_t delta) {
    if (!layout.rows || layout.rowCount == 0) return;
    clamp(layout);
    const int16_t cols = layout.rows[row_].count;
    if (cols <= 0) return;
    int16_t next = static_cast<int16_t>((col_ + delta) % cols);
    if (next < 0) next = static_cast<int16_t>(next + cols);
    col_ = next;
  }

  bool syncToValue(const KeyboardLayout& layout, const int16_t value) {
    if (!layout.rows) return false;
    for (uint8_t rowIndex = 0; rowIndex < layout.rowCount; ++rowIndex) {
      for (uint8_t colIndex = 0; colIndex < layout.rows[rowIndex].count; ++colIndex) {
        if (layout.rows[rowIndex].keys[colIndex].value == value) {
          row_ = rowIndex;
          col_ = colIndex;
          return true;
        }
      }
    }
    return false;
  }

  const KeyboardKey* selected(const KeyboardLayout& layout) const {
    if (!layout.rows || row_ < 0 || row_ >= layout.rowCount) return nullptr;
    const KeyboardRow& selectedRow = layout.rows[row_];
    if (!selectedRow.keys || col_ < 0 || col_ >= selectedRow.count) return nullptr;
    return &selectedRow.keys[col_];
  }

  int16_t logicalIndex(const KeyboardLayout& layout) const {
    if (!selected(layout)) return -1;
    int16_t index = 0;
    for (int16_t rowIndex = 0; rowIndex < row_; ++rowIndex) {
      index = static_cast<int16_t>(index + layout.rows[rowIndex].count);
    }
    return static_cast<int16_t>(index + col_);
  }

  int16_t row() const { return row_; }
  int16_t col() const { return col_; }

 private:
  int16_t row_ = 0;
  int16_t col_ = 0;
};

inline size_t utf8PreviousBoundary(const char* text, const size_t length, size_t position) {
  if (!text || position == 0) return 0;
  if (position > length) position = length;
  --position;
  while (position > 0 && (static_cast<uint8_t>(text[position]) & 0xC0) == 0x80) --position;
  return position;
}

inline size_t utf8NextBoundary(const char* text, const size_t length, size_t position) {
  if (!text || position >= length) return length;
  ++position;
  while (position < length && (static_cast<uint8_t>(text[position]) & 0xC0) == 0x80) ++position;
  return position;
}

// Touch hold routing for e-paper keyboards: fires the long-press at the
// threshold while the finger is still down (waiting for the release feels
// broken next to a 1s panel refresh) and swallows the eventual release.
//
// Feed one update() per loop pass from the app's level-triggered touch state:
//   pressedDown  — a tap-candidate contact is currently on the screen
//                  (true EVERY pass while held, not just the first)
//   tapped       — a tap release was reported this pass
//   inContact    — any contact is present (ungated; catches swipe drift)
// The router latches transitions itself — feeding level-triggered signals is
// the point, since getting that latch wrong (restarting the hold timer every
// pass) is the natural bug every hand-rolled version hits.
//
// Returns the dispatched ActionEvent (tap or threshold long-press) plus an
// activeChanged flag for touch-down highlight repaints.
class TouchHoldRouter {
 public:
  uint16_t holdMs = 350;
  // Keys with this value use the longer threshold (delete's clear-all hold).
  uint16_t overrideHoldMs = 900;
  int16_t overrideValue = QWERTY_KEY_BACKSPACE;

  struct Result {
    ActionEvent event{};
    bool activeChanged = false;

    explicit operator bool() const { return static_cast<bool>(event); }
  };

  // Reads via routePublished()/publishedData() rather than route()/data():
  // for a caller that never opts into InteractionBuffer's publish cycle
  // (beginPublishCycle()/publish()), published_ stays pinned at the same
  // generation building_ does, so this is behaviourally identical to the
  // plain route()/data() calls it replaces. For a caller that does opt in
  // (a render task rebuilding the table on one task while this update() runs
  // on another), it reads the last complete, published generation instead
  // of one that may be mid-rebuild.
  template <size_t MaxInteractions>
  Result update(InteractionBuffer<MaxInteractions>& interactions, const bool pressedDown, const int16_t px,
                const int16_t py, const bool tapped, const int16_t tx, const int16_t ty, const bool inContact,
                const uint32_t nowMs) {
    Result result;

    // Release first: if a tap report ever coincides with a press frame, the
    // press path returning early must not eat the release.
    if (tapped) {
      const bool swallow = longFired_;  // the long-press already dispatched at threshold
      const int16_t heldActive = interactions.activeIndex();
      held_ = false;
      longFired_ = false;
      if (!swallow) {
        InputSnapshot release{};
        release.touchReleased = true;
        release.touchX = tx;
        release.touchY = ty;
        result.event = interactions.routePublished(release);
        // Tap slop means the release can land off the pressed key (fingers
        // occlude and slide low on e-paper). A tap is bounded by the slop
        // radius, so dispatching the key the press landed on is what the
        // user meant — a >slop drag is a swipe and never reaches here.
        if (!result.event && heldActive >= 0 && static_cast<size_t>(heldActive) < interactions.publishedCount()) {
          const Interaction& held = interactions.publishedData()[heldActive];
          if (!hasState(held.state, StateDisabled) && acceptsInput(held.inputMask, InputTouch)) {
            result.event = ActionEvent{held.action, held.value, held.state};
          }
        }
      }
      return result;
    }

    if (pressedDown) {
      // A long-press already dispatched for this contact: hold everything
      // (including the timer — the synthesized release cleared the active
      // index, which must not read as a key change) until the finger lifts.
      if (longFired_) return result;

      const int16_t prevActive = interactions.activeIndex();
      InputSnapshot press{};
      press.touchPressed = true;
      press.touchX = px;
      press.touchY = py;
      interactions.routePublished(press);
      const int16_t active = interactions.activeIndex();

      // New contact, or the finger slid onto a different key: restart the
      // hold timer and repaint the highlight.
      if (!held_ || active != prevActive) {
        held_ = true;
        startMs_ = nowMs;
        result.activeChanged = active != prevActive;
      }

      if (active >= 0) {
        const uint32_t threshold =
            interactions.publishedData()[active].value == overrideValue ? overrideHoldMs : holdMs;
        if (nowMs - startMs_ >= threshold) {
          longFired_ = true;
          InputSnapshot release{};
          release.touchReleased = true;
          release.longPress = true;
          release.touchX = px;
          release.touchY = py;
          result.event = interactions.routePublished(release);
        }
      }
      return result;
    }

    if (held_ && !inContact) {
      // Contact ended without a tap (drifted into a swipe): reset and clear
      // the active highlight. The empty release lands at (0,0); interaction
      // tables that place a target there would mis-dispatch, so keep the
      // origin corner target-free when using this router.
      held_ = false;
      longFired_ = false;
      InputSnapshot cancel{};
      cancel.touchReleased = true;
      interactions.routePublished(cancel);
      result.activeChanged = true;
    }
    return result;
  }

  void reset() {
    held_ = false;
    longFired_ = false;
    startMs_ = 0;
  }

 private:
  bool held_ = false;
  bool longFired_ = false;
  uint32_t startMs_ = 0;
};

// The editing state every on-screen-keyboard consumer otherwise hand-rolls:
// the shift/symbols layers, layout-correct UTF-8 append, and multi-byte-aware
// backspace over a caller-owned buffer. Bind a buffer with attach(), route the
// keyboard's key/shift/mode/delete actions to the matching methods, and mirror
// the flags into the keyboard props each frame (QwertyKeyboardProps takes
// layout/shifted/symbols verbatim; see applyEntry() in qwerty-keyboard.h).
class KeyboardEntry {
 public:
  KeyboardLayoutId layout = KeyboardLayoutId::QwertyEn;
  bool shifted = false;
  bool symbols = false;
  bool numberRow = false;

  // Point the entry at a NUL-terminated buffer (capacity includes the NUL).
  // Editing resumes from the buffer's current contents.
  void attach(char* buffer, size_t capacity, bool startShifted = false) {
    buf_ = buffer;
    cap_ = buffer ? capacity : 0;
    len_ = 0;
    if (buf_) {
      while (len_ + 1 < cap_ && buf_[len_]) ++len_;
      buf_[len_] = 0;
    }
    shifted = startShifted;
    symbols = false;
  }

  // Insert the key's layout output (ActionEvent::value from the key action).
  // Shift auto-releases after one letter; symbol pages are sticky. Pass
  // ActionEvent::longPress to insert the key's alternate output when it has
  // one (falls back to the normal output otherwise).
  bool key(int16_t value, bool longPress = false) {
    const KeyboardLayout& current = builtinKeyboardLayout(layout, shifted, symbols, numberRow);
    const KeyboardActivation activation = keyboardActivationFor(current, value, longPress);
    const char* out = activation.kind == KeyboardActivationKind::Text ? activation.text : nullptr;
    if (!symbols) shifted = false;
    if (!out || !buf_) return false;
    size_t n = 0;
    while (out[n]) ++n;
    if (len_ + n + 1 > cap_) return false;
    for (size_t i = 0; i < n; ++i) buf_[len_ + i] = out[i];
    len_ += n;
    buf_[len_] = 0;
    return true;
  }

  // Remove the last character (one code point, not one byte).
  bool backspace() {
    if (!buf_ || len_ == 0) return false;
    len_ = utf8PreviousBoundary(buf_, len_, len_);
    buf_[len_] = 0;
    return true;
  }

  // The shift slot: letter case in the letter layers, page one/two in symbols.
  void shift() { shifted = !shifted; }

  // The mode slot ("?123"/"ABC"): enter or leave the symbol layers.
  void mode() {
    symbols = !symbols;
    shifted = false;
  }

  void clear(bool startShifted = false) {
    if (buf_ && cap_) buf_[0] = 0;
    len_ = 0;
    shifted = startShifted;
    symbols = false;
  }

  const char* text() const { return buf_ ? buf_ : ""; }
  size_t length() const { return len_; }
  bool empty() const { return len_ == 0; }

 private:
  char* buf_ = nullptr;
  size_t cap_ = 0;
  size_t len_ = 0;
};

// Whether `label` is one character: one UTF-8 sequence. A key labelled with its character never has the label cut to an
// ellipsis (keyboard()).
inline bool keyboardSingleCharacter(const char* label) {
  if (!label || !*label) return false;
  size_t i = 1;
  while (label[i] && (static_cast<uint8_t>(label[i]) & 0xC0) == 0x80) ++i;
  return label[i] == '\0';
}

// Supply a callable as the fifth argument to use display-specific masks for
// both the resting key and its flash. The default needs no per-key storage.
struct DefaultKeyboardIcon {
  BitmapRef operator()(KeyKind kind) const {
    if (kind == KeyKind::Delete) return lucideDeleteIcon28();
    return kind == KeyKind::Lang ? lucideGlobeIcon24() : lucideArrowBigUpIcon24();
  }
};

template <size_t MaxInteractions, bool BlackFlash = false, typename IconForKey = DefaultKeyboardIcon>
void keyboard(Frame<MaxInteractions>& frame, Rect rect, const KeyboardProps& props,
              std::integral_constant<bool, BlackFlash> = {}, IconForKey iconForKey = {}) {
  if (!props.layout || !props.layout->rows || props.layout->rowCount == 0) return;
  StyleSet styles = props.keyStyles.unset() ? defaultKeyStyles() : props.keyStyles;
  if (props.keyRadius > 0) setStyleRadius(styles, props.keyRadius);
  TextStyle keyText = props.labelText;
  keyText.align = TextAlign::Center;
  keyText.maxLines = 1;
  const Rect panelRect = rect;
  rect = rect.inset(props.padding);
  if (rect.empty() || rect.width < 10 || rect.height < 10) return;
  if (props.background.kind != PaintKind::None) frame.target().fill(panelRect, props.background);
  const int16_t gap = props.gap < 0 ? 0 : props.gap;
  const int16_t rowGap = props.rowGap < 0 ? 0 : props.rowGap;
  const int16_t rowH =
      static_cast<int16_t>((rect.height - rowGap * (props.layout->rowCount - 1)) / props.layout->rowCount);
  int16_t logicalIndex = 0;

  int16_t uniformUnitW = 0;
  if (props.uniformKeyWidth) {
    for (uint8_t row = 0; row < props.layout->rowCount; ++row) {
      const KeyboardRow& layoutRow = props.layout->rows[row];
      if (!layoutRow.keys || layoutRow.count == 0) continue;
      bool hasCharacterKey = false;
      uint16_t units = static_cast<uint16_t>(layoutRow.insetUnits * 2);
      for (uint8_t col = 0; col < layoutRow.count; ++col) {
        const KeyboardKey& key = layoutRow.keys[col];
        hasCharacterKey |= key.kind == KeyKind::Normal;
        units = static_cast<uint16_t>(units + (key.widthUnits ? key.widthUnits : 1));
      }
      if (!hasCharacterKey || units == 0 || layoutRow.independentKeyWidth) continue;
      const int16_t candidate = static_cast<int16_t>((rect.width - gap * (layoutRow.count - 1)) / units);
      if (uniformUnitW == 0 || candidate < uniformUnitW) uniformUnitW = candidate;
    }
  }

  auto actionFor = [&](KeyKind kind) {
    if (kind == KeyKind::Shift && props.shiftAction != NO_ACTION) return props.shiftAction;
    if (kind == KeyKind::Mode && props.modeAction != NO_ACTION) return props.modeAction;
    if (kind == KeyKind::Lang && props.langAction != NO_ACTION) return props.langAction;
    if (kind == KeyKind::Delete && props.deleteAction != NO_ACTION) return props.deleteAction;
    if (kind == KeyKind::Ok && props.okAction != NO_ACTION) return props.okAction;
    return props.keyAction;
  };

  // A character drawn as a key's label or its alternate is drawn whole: a letter wider than `area` in `style` (an Arabic
  // isolated form on a twelve-key row) takes the alternates' smaller face, and one still wider is drawn past the
  // area's edges, centred on it (or kept to the edge a right-aligned hint keeps), rather than cut to an ellipsis.
  const auto drawCharacter = [&](Rect area, const char* character, TextStyle style) {
    style.maxLines = 1;
    int16_t width = frame.target().measureText(style.font, character, style).width;
    if (width > area.width && props.altText.font != style.font) {
      TextStyle narrow = style;
      narrow.font = props.altText.font;
      const int16_t narrowWidth = frame.target().measureText(narrow.font, character, narrow).width;
      if (narrowWidth < width) {
        style = narrow;
        width = narrowWidth;
      }
    }
    if (width > area.width) {
      const int16_t extra = static_cast<int16_t>(width - area.width);
      if (style.align == TextAlign::Center) area.x = static_cast<int16_t>(area.x - extra / 2);
      if (style.align == TextAlign::Right) area.x = static_cast<int16_t>(area.x - extra);
      area.width = width;
    }
    frame.target().text(area, character, style);
  };

  int16_t rowHitOverflow = 0;  // set per row: bottomHitOverflow on the last row
  auto drawKey = [&](Rect keyRect, const KeyboardKey& key, int16_t selectedIndex) {
    State state = StateNormal;
    if (props.selectedIndex == selectedIndex) state |= props.inactiveSelection ? StateFocused : StateSelected;
    if (!key.enabled || key.kind == KeyKind::Disabled) state |= StateDisabled;
    const ActionId action = actionFor(key.kind);
    const bool hasAltHint = key.kind == KeyKind::Normal && key.alt;
    ButtonProps bp;
    const char* label =
        (key.kind == KeyKind::Space || key.kind == KeyKind::Delete || key.kind == KeyKind::Lang) ? nullptr : key.label;
    // A button centers its label, which makes a digit collide visually with
    // its upper-corner alternate. Draw this label below the hint instead.
    bp.label = hasAltHint ? nullptr : label;
    // A character too wide for the key is drawn below, whole, rather than by the button, which would cut it.
    const bool characterKey = key.kind == KeyKind::Normal && keyboardSingleCharacter(label);
    bool wideCharacter = false;
    if (characterKey && !hasAltHint) {
      const int16_t contentWidth = static_cast<int16_t>(keyRect.width - bp.padding.left - bp.padding.right);
      wideCharacter = frame.target().measureText(keyText.font, label, keyText).width > contentWidth;
      if (wideCharacter) bp.label = nullptr;
    }
    if (key.kind == KeyKind::Space) bp.label = props.spaceLabel;
    if (key.kind == KeyKind::Ok && props.okLabel) bp.label = props.okLabel;
    if (key.kind == KeyKind::Shift && props.shiftLabel) bp.label = props.shiftLabel;
    if (key.kind == KeyKind::Mode && props.modeLabel) bp.label = props.modeLabel;
    bp.action = action;
    bp.value = key.value;
    bp.inputMask = props.inputMask;
    bp.state = state;
    bp.text = keyText;
    if ((key.kind == KeyKind::Shift || key.kind == KeyKind::Mode || key.kind == KeyKind::Ok ||
         key.kind == KeyKind::Space) &&
        !textStyleUnset(props.controlText)) {
      bp.text = props.controlText;
      bp.text.align = TextAlign::Center;
      bp.text.maxLines = 1;
    }
    bp.styles = styles;
    bp.minTouchSize = props.minTouchSize;
    bp.hitPadding.bottom = rowHitOverflow;
    bp.radius = props.keyRadius;
    bp.enabled = key.enabled && key.kind != KeyKind::Disabled;
    int16_t altHintTopInset = 0;
    if (hasAltHint) {
      // Preserve the alternate hint's vertical position independently of the
      // full-size selected background.
      const int16_t labelHeight = frame.target().lineHeight(bp.text.font);
      const int16_t spareHeight = static_cast<int16_t>(keyRect.height - labelHeight - 8);
      const int16_t desiredTrim = static_cast<int16_t>(keyRect.height / 5);
      int16_t trim = spareHeight > 0 ? (desiredTrim < spareHeight ? desiredTrim : spareHeight) : 0;
      trim = static_cast<int16_t>(trim > 8 ? trim - 8 : 0);
      altHintTopInset = static_cast<int16_t>(trim / 2);
    }
    // Delete, Shift, and the script switch use universal glyphs. Symbol-page
    // Shift keys keep their explicit "#+=" / "123" labels. Hoisted above the
    // flash block so a BlackFill flash can draw the same glyph inverted.
    const bool iconShift = key.kind == KeyKind::Shift && !key.label && !props.shiftLabel;
    const bool iconKey = key.kind == KeyKind::Delete || key.kind == KeyKind::Lang || iconShift;
    // BlackFill flash: the key draws at rest with a solid black square inset
    // past the border and the corner anti-aliasing on top, and its content
    // (label or icon) drawn white over the square. The focused style must not
    // paint under it — a flash cycle that touches gray pixels cannot be
    // converged by the fast black/white refresh paths some panels run
    // between full passes.
    const bool blackFlash = BlackFlash && frame.isFlashing(action, key.value);
    const char* flashLabel = nullptr;
    BitmapRef flashIcon{};
    if (blackFlash) {
      // The key's content re-draws inverted (white) over the black square:
      // its core pixels stay pure black/white, so the flash cycle keeps that
      // property. Alt-hint keys lose their tiny corner hint for the flash.
      flashLabel = bp.label && bp.label[0] ? bp.label : (hasAltHint || wideCharacter ? label : nullptr);
      if (iconKey) flashIcon = iconForKey(key.kind);
      bp.label = nullptr;
      bp.icon = {};
      bp.iconAsset = {};
      bp.styles.focused = styles.normal;
    }
    button(frame, keyRect, bp);
    if (blackFlash) {
      const int16_t inset = static_cast<int16_t>(props.keyRadius) + 1;
      if (keyRect.width > 2 * inset && keyRect.height > 2 * inset) {
        frame.target().fill(Rect{static_cast<int16_t>(keyRect.x + inset), static_cast<int16_t>(keyRect.y + inset),
                             static_cast<int16_t>(keyRect.width - 2 * inset),
                             static_cast<int16_t>(keyRect.height - 2 * inset)},
                            Paint::solid(Color::Black));
        if (flashIcon) {
          const int16_t maxSize =
              static_cast<int16_t>((keyRect.height < keyRect.width ? keyRect.height : keyRect.width) - 2 * inset);
          const int16_t nativeSize = static_cast<int16_t>(flashIcon.width < flashIcon.height ? flashIcon.width : flashIcon.height);
          const int16_t iconSize = nativeSize < maxSize ? nativeSize : maxSize;
          frame.target().bitmap(centeredRect(keyRect, Size{iconSize, iconSize}), flashIcon, BitmapMode::Contain,
                                Paint::solid(Color::White));
        } else if (flashLabel) {
          TextStyle flashText = bp.text;
          flashText.align = TextAlign::Center;
          flashText.maxLines = 1;
          flashText.color = Color::White;
          if (wideCharacter) {
            drawCharacter(keyRect.inset(bp.padding), flashLabel, flashText);
            return;
          }
          const int16_t lh = frame.target().lineHeight(flashText.font);
          const Size ts = frame.target().measureText(flashText.font, flashLabel, flashText);
          const int16_t availW = static_cast<int16_t>(keyRect.width - 2 * inset);
          const int16_t availH = static_cast<int16_t>(keyRect.height - 2 * inset);
          if (ts.width > 0 && availW >= ts.width && availH >= lh) {
            frame.target().text(Rect{static_cast<int16_t>(keyRect.x + (keyRect.width - ts.width) / 2),
                                     static_cast<int16_t>(keyRect.y + (keyRect.height - lh) / 2), ts.width, lh},
                                flashLabel, flashText);
          }
        }
      }
      return;
    }

    if (wideCharacter) {
      const State resolvedState = frame.stateFor(action, key.value, state);
      TextStyle labelStyle = textStyleWithForeground(keyText, styles.resolve(resolvedState).foreground);
      labelStyle.align = TextAlign::Center;
      drawCharacter(keyRect.inset(bp.padding), label, labelStyle);
      return;
    }

    if (iconKey) {
      const BitmapRef kindIcon = iconForKey(key.kind);
      const Paint ink = styles.resolve(frame.stateFor(action, key.value, state)).foreground;
      const int16_t maxSize = keyRect.height < keyRect.width ? keyRect.height : keyRect.width;
      const int16_t nativeSize = static_cast<int16_t>(kindIcon.width < kindIcon.height ? kindIcon.width : kindIcon.height);
      const int16_t iconSize = nativeSize < maxSize ? nativeSize : maxSize;
      frame.target().bitmap(centeredRect(keyRect, Size{iconSize, iconSize}), kindIcon, BitmapMode::Contain, ink);
      return;
    }

    if (hasAltHint) {
      // Corner hint for the long-press alternate. Ink follows the key's
      // resolved foreground so the hint stays legible on selected/active keys.
      TextStyle altStyle = props.altText;
      altStyle.align = TextAlign::Right;
      altStyle.maxLines = 1;
      const State resolvedState = frame.stateFor(action, key.value, state);
      altStyle.color = styles.resolve(resolvedState).foreground.color;
      const int16_t rightPadding = props.altHintRightPadding > 0 ? props.altHintRightPadding : 0;
      const int32_t availableHintWidth = static_cast<int32_t>(keyRect.width) - 2 - rightPadding;
      const int16_t hintWidth = static_cast<int16_t>(availableHintWidth > 0 ? availableHintWidth : 1);
      const int16_t altLh = frame.target().lineHeight(altStyle.font);
      const int16_t hintTop = static_cast<int16_t>(keyRect.y + 2 + altHintTopInset);

      // Keep a fixed gap below the hint before the primary label. This is
      // especially important for the number row, where `$`, `%`, and similar
      // alternates otherwise overlap their digit. Keep the label's full line
      // box inside compact keys; a shorter box makes renderers draw the glyph
      // from its top and lets the digit escape below the key.
      const bool hasDigitLabel = label && label[0] >= '0' && label[0] <= '9' && label[1] == '\0';
      const int32_t labelContentWidth = static_cast<int32_t>(keyRect.width) - 4;
      const int32_t maxLabelOffset = labelContentWidth > 1 ? (labelContentWidth - 1) / 2 : 0;
      int32_t labelOffsetX = hasDigitLabel ? props.digitLabelOffsetX : 0;
      if (labelOffsetX < -maxLabelOffset) labelOffsetX = -maxLabelOffset;
      if (labelOffsetX > maxLabelOffset) labelOffsetX = maxLabelOffset;
      const int32_t labelOffsetMagnitude = labelOffsetX < 0 ? -labelOffsetX : labelOffsetX;
      const int16_t labelX = static_cast<int16_t>(keyRect.x + 2 + (labelOffsetX > 0 ? labelOffsetX * 2 : 0));
      const int16_t labelLh = frame.target().lineHeight(keyText.font);
      const int16_t centeredLabelTop = static_cast<int16_t>(keyRect.y + (keyRect.height - labelLh) / 2);
      const int16_t lowestLabelTop = static_cast<int16_t>(keyRect.bottom() - 2 - labelLh);
      const int16_t labelWidth = static_cast<int16_t>(labelContentWidth - labelOffsetMagnitude * 2);
      const int16_t labelGap = props.altLabelGap > 0 ? props.altLabelGap : 0;
      int32_t labelTop = static_cast<int32_t>(hintTop) + altLh + labelGap;
      if (labelTop < centeredLabelTop) labelTop = centeredLabelTop;
      if (labelTop > lowestLabelTop) labelTop = lowestLabelTop;
      if (labelTop < keyRect.y + 2) labelTop = static_cast<int16_t>(keyRect.y + 2);
      if (label && labelLh > 0 && labelWidth > 0) {
        TextStyle labelStyle = textStyleWithForeground(keyText, styles.resolve(resolvedState).foreground);
        labelStyle.align = TextAlign::Center;
        labelStyle.maxLines = 1;
        const Rect labelRect{labelX, static_cast<int16_t>(labelTop), labelWidth, labelLh};
        if (characterKey) {
          drawCharacter(labelRect, label, labelStyle);
        } else {
          frame.target().text(labelRect, label, labelStyle);
        }
      }
      const Rect hintRect{static_cast<int16_t>(keyRect.x + 2), hintTop, hintWidth, altLh};
      if (keyboardSingleCharacter(key.alt)) {
        drawCharacter(hintRect, key.alt, altStyle);
      } else {
        frame.target().text(hintRect, key.alt, altStyle);
      }
      return;
    }

    if (key.kind != KeyKind::Space || props.spaceLabel) return;
    // The default glyph is a rule sized to the key. Apps can replace it with
    // localized text through spaceLabel.
    const Paint ink = styles.resolve(frame.stateFor(action, key.value, state)).foreground;
    const int16_t cx = static_cast<int16_t>(keyRect.x + keyRect.width / 2);
    const int16_t cy = static_cast<int16_t>(keyRect.y + keyRect.height / 2);
    const int16_t half = static_cast<int16_t>(keyRect.width * 9 / 20);
    frame.target().line(Point{static_cast<int16_t>(cx - half), static_cast<int16_t>(cy + 3)},
                        Point{static_cast<int16_t>(cx + half), static_cast<int16_t>(cy + 3)}, 3, ink);
  };

  Rect topRowBounds{};
  for (uint8_t row = 0; row < props.layout->rowCount; ++row) {
    const KeyboardRow& layoutRow = props.layout->rows[row];
    if (!layoutRow.keys || layoutRow.count == 0) continue;
    rowHitOverflow = row == props.layout->rowCount - 1 ? props.bottomHitOverflow : 0;
    bool hasCharacterKey = false;
    uint16_t units = static_cast<uint16_t>(layoutRow.insetUnits * 2);
    for (uint8_t col = 0; col < layoutRow.count; ++col) {
      hasCharacterKey |= layoutRow.keys[col].kind == KeyKind::Normal;
      units = static_cast<uint16_t>(units + (layoutRow.keys[col].widthUnits ? layoutRow.keys[col].widthUnits : 1));
    }
    const int16_t gapWidth = static_cast<int16_t>(gap * (layoutRow.count - 1));
    const int16_t ownUnitW = static_cast<int16_t>((rect.width - gapWidth) / units);
    const bool useUniformWidth =
        props.uniformKeyWidth && hasCharacterKey && (layoutRow.independentKeyWidth ? ownUnitW > 0 : uniformUnitW > 0);
    const int16_t unitW = useUniformWidth && !layoutRow.independentKeyWidth ? uniformUnitW : ownUnitW;
    const int16_t usedWidth = static_cast<int16_t>(unitW * units + gapWidth);
    const int16_t y = static_cast<int16_t>(rect.y + row * (rowH + rowGap));
    int16_t x = static_cast<int16_t>(rect.x + layoutRow.insetUnits * unitW);
    const int16_t rowRight = static_cast<int16_t>(rect.right() - layoutRow.insetUnits * unitW);
    if (useUniformWidth) x = static_cast<int16_t>(x + (rect.width - usedWidth) / 2);
    if (row == 0 && useUniformWidth) {
      topRowBounds = Rect{x, y, static_cast<int16_t>(usedWidth - 2 * layoutRow.insetUnits * unitW), rowH};
    }
    for (uint8_t col = 0; col < layoutRow.count; ++col) {
      const KeyboardKey& key = layoutRow.keys[col];
      const uint8_t keyUnits = key.widthUnits ? key.widthUnits : 1;
      const int16_t w = !useUniformWidth && col + 1 == layoutRow.count ? static_cast<int16_t>(rowRight - x)
                                                                       : static_cast<int16_t>(unitW * keyUnits);
      Rect keyRect{x, y, w, rowH};
      // Align outer controls with the top row without moving the inner keys.
      if (!topRowBounds.empty() && layoutRow.insetUnits == 0) {
        if (col == 0 && (key.kind == KeyKind::Shift || key.kind == KeyKind::Mode)) {
          keyRect.width = static_cast<int16_t>(keyRect.right() - topRowBounds.x);
          keyRect.x = topRowBounds.x;
        }
        if (col + 1 == layoutRow.count && (key.kind == KeyKind::Delete || key.kind == KeyKind::Ok)) {
          keyRect.width = static_cast<int16_t>(topRowBounds.right() - keyRect.x);
        }
      }
      drawKey(keyRect, key, logicalIndex++);
      x = static_cast<int16_t>(x + w + gap);
    }
  }
}

}  // namespace ui
}  // namespace freeink
