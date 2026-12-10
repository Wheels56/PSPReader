#pragma once

// Splits a word into runs that each need one font, and tells right-to-left
// (Hebrew) words apart. Pure functions with no SDL dependency, so the host
// tests can cover them.

#include <stdint.h>
#include <vector>

// Which font a run is drawn with.
enum ScriptFont {
  SCRIPT_PRIMARY = 0, // the reading font (PT Serif, Inter or custom)
  SCRIPT_EXTRA,       // Noto Serif subset: Greek, extended Latin
  SCRIPT_HEBREW,      // Noto Serif Hebrew, drawn right-to-left
  SCRIPT_FRAKTUR,     // Noto Sans Math: Mathematical Fraktur letters
  SCRIPT_CJK,         // Droid Sans Fallback
  SCRIPT_FONT_COUNT
};

struct ScriptRun {
  int start; // byte offset into the word
  int len;   // byte length
  int font;  // ScriptFont
};

namespace ScriptRuns {

// Decodes one UTF-8 code point at s, storing its byte length in *len.
// Malformed bytes decode as U+FFFD with length 1. Never reads past a NUL.
uint32_t Decode(const char *s, int *len);

bool IsHebrew(uint32_t cp);
bool IsFraktur(uint32_t cp);
bool IsCjk(uint32_t cp);
// Letters, digits and combining marks: everything that is not spacing
// punctuation or a symbol shared by every script.
bool IsNeutral(uint32_t cp);

// Picks a font for every code point of text: the primary font when it has
// the glyph (primaryHas), else the script font for its block. Punctuation
// between two characters of the same script font joins their run, so
// Hebrew "x"y or a maqaf stays inside the right-to-left run.
// Returns false (runs left empty) when the whole word uses the primary font.
bool Split(const char *text, bool (*primaryHas)(uint32_t cp, void *ctx),
           void *ctx, std::vector<ScriptRun> &runs);

// True when a word reads right-to-left: it has a Hebrew letter and no Latin
// letter or digit. Runs of such words on a line are drawn right to left.
bool IsRtlWord(const char *text);

// Left-to-right drawing order of the runs of text. In a right-to-left word,
// runs between its first and last Hebrew run are reversed and their
// brackets must be mirrored (mirror[i]); runs before and after stay put, as
// edge punctuation is already in display order. Otherwise order is 0..n-1.
void VisualOrder(const char *text, const std::vector<ScriptRun> &runs,
                 std::vector<int> &order, std::vector<bool> &mirror);

// Swaps ( ) [ ] { } < > in place, for a bracket in right-to-left text.
void MirrorBrackets(char *s);

} // namespace ScriptRuns
