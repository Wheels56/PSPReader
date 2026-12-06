#pragma once

#include "text_renderer.h"
#include <stdint.h>

// Per-word formatting flags written by ExtractWords (optional output).
// Inline styles (bold/italic/underline/strike) come from <b>/<i>/<u>/...
// tags and from simple inline CSS / class-name hints. The layout uses
// the spacing flags to glue fragments of one visual word together and
// the block flags for paragraph indent, centering and quotes.
enum WordFlags : uint16_t {
  WF_BOLD = 0x0001,
  WF_ITALIC = 0x0002,
  WF_UNDERLINE = 0x0004,
  WF_STRIKE = 0x0008,
  WF_NOSPACE = 0x0010, // no space before this word (CJK, style splits)
  WF_NOBREAK = 0x0020, // no line break before this word (style splits)
  WF_PARA = 0x0040,    // first word of a paragraph (<p>/<div>)
  WF_CENTER = 0x0080,  // inside a centered block
  WF_QUOTE = 0x0100,   // inside a <blockquote> (indented)
};

// Mask of the flags that change how a word is drawn (font face/lines).
static const uint16_t WF_STYLE_MASK =
    WF_BOLD | WF_ITALIC | WF_UNDERLINE | WF_STRIKE;

// Simple HTML-to-text extractor for EPUB chapters with style detection
// Optimized for PSP-1000 (32MB RAM)

class HtmlTextExtractor {
public:
  HtmlTextExtractor();
  ~HtmlTextExtractor();

  // Extract words from HTML with style flags.
  // Returns the number of words found.
  //
  // Contract with the layout (processLayout in src/core/main.cpp):
  // - words[] entries [0, return value) point into wordBuffer. A single
  //   "\n" word is a line terminator; a run of two or more consecutive
  //   "\n" words renders as exactly one visible blank line.
  // - When the return value equals maxWords, no nullptr sentinel is
  //   written (it would be out of bounds). Bound iteration by maxWords,
  //   never by a sentinel.
  // - flags (optional, may be nullptr) receives WordFlags per word.
  int ExtractWords(const char *html, char **words, TextStyle *styles,
                   int *wordLens, int maxWords, char *wordBuffer,
                   int bufferSize, uint16_t *flags = nullptr);

private:
  bool IsWhitespace(char c);
};
