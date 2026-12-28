#pragma once

// Which fonts to build in. The default is all of them. For less, set one of these in the build
// flags, with the same value for every file:
//
//   FREEINK_NOTO_PARTIAL=1   without Serif and the Indic scripts, saves about 660 KB
//   FREEINK_NOTO_SLIM=1      also without Chinese, Japanese and Korean, saves about 1.1 MB
//
// Add FREEINK_NOTO_LATIN_SERIF=1 to the partial build for compact Sans and Latin Serif.
// Add FREEINK_NOTO_COMPACT=1 instead to keep only compact Sans.
// Or choose each group with the macros below.

#ifndef FREEINK_NOTO_SLIM
#define FREEINK_NOTO_SLIM 0
#endif
#ifndef FREEINK_NOTO_PARTIAL
#define FREEINK_NOTO_PARTIAL FREEINK_NOTO_SLIM
#endif

// Serif in all four styles.
#ifndef FREEINK_NOTO_SERIF
#define FREEINK_NOTO_SERIF !FREEINK_NOTO_PARTIAL
#endif

// With the full Serif family omitted, keep its Latin letters, figures, punctuation and ligatures.
#ifndef FREEINK_NOTO_LATIN_SERIF
#define FREEINK_NOTO_LATIN_SERIF 0
#endif
// Compact records are also available for Sans alone.
#ifndef FREEINK_NOTO_COMPACT
#define FREEINK_NOTO_COMPACT FREEINK_NOTO_LATIN_SERIF
#endif
#if FREEINK_NOTO_LATIN_SERIF && !FREEINK_NOTO_COMPACT
#error "FREEINK_NOTO_LATIN_SERIF requires FREEINK_NOTO_COMPACT"
#endif
#if FREEINK_NOTO_SERIF && FREEINK_NOTO_COMPACT
#error "For compact letters, disable FREEINK_NOTO_SERIF and choose Sans or FREEINK_NOTO_LATIN_SERIF"
#endif

namespace freeink::noto {
inline constexpr bool hasSerif = FREEINK_NOTO_SERIF || FREEINK_NOTO_LATIN_SERIF;
}  // namespace freeink::noto

// The Indic scripts, their layout tables and the dotted circle.
#ifndef FREEINK_NOTO_INDIC
#define FREEINK_NOTO_INDIC !FREEINK_NOTO_PARTIAL
#endif

// Han, kana, Hangul, full-width forms and the signs of Japanese print.
#ifndef FREEINK_NOTO_CJK
#define FREEINK_NOTO_CJK !FREEINK_NOTO_SLIM
#endif

// Phonetic letters and marks (IPA), for the pronunciations in dictionaries. About 9 KB.
#ifndef FREEINK_NOTO_IPA
#define FREEINK_NOTO_IPA 1
#endif
