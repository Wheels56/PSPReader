#include "blank_line_layout.h"
#include "cover_renderer.h"
#include "debug_logger.h"
#include "epub_cfi.h"
#include "epub_reader.h"
#include "font_catalog.h"
#include "html_text_extractor.h"
#include "hyphenator.h"
#include "input_handler.h"
#include "library_manager.h"
#include "net.h"
#include "power_utils.h"
#include "settings_manager.h"
#include "text_renderer.h"
#include "library_screen.h"
#include "plugin.h"
#include "plugins_screen.h"
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <pspwlan.h>
#include <psppower.h>
#include <psprtc.h>
#include <string>
#include <strings.h>
#include <vector>

// How much user memory to leave outside the C heap, for the Wi-Fi modules
// and the threads the app and the system create (0x800200D9, "memory
// block alloc failed", when it runs out). With a negative heap size the
// SDK's libcglue ignores the number itself and leaves the threshold below
// free (512 KB if it is not set, which is too little), so the threshold
// is what counts. The emulator does not really load the Wi-Fi modules, so
// it never shows the problem.
#ifndef PSPREADER_LITE
PSP_HEAP_SIZE_KB(-1);
PSP_HEAP_THRESHOLD_SIZE_KB(4096);
#endif

// PSP Screen Dimensions
#define SCREEN_WIDTH 480
#define SCREEN_HEIGHT 272

// Reader Constraints
#define MAX_CHAPTER_LINES 6000
#define MAX_WORDS 20000
#define WORD_BUFFER_SIZE 262144

static uint32_t lastInputTicks = 0;
static PowerMode currentPowerMode = POWER_MODE_BALANCED;

// ---------------------------------------------------------------------------
// Chapter text (output of HtmlTextExtractor)
// ---------------------------------------------------------------------------

static char *words[MAX_WORDS];
static int wordLens[MAX_WORDS];
static TextStyle wordStyles[MAX_WORDS];
static uint16_t wordFlags[MAX_WORDS];
static int wordWidths[MAX_WORDS]; // Cached widths for O(N) layout, -1 = unmeasured
static char wordBuffer[WORD_BUFFER_SIZE];
static int chapterWordCount = 0;

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

enum LineAlign : uint8_t { ALIGN_LEFT = 0, ALIGN_JUSTIFY = 1, ALIGN_CENTER = 2 };

// One laid-out line. Lines don't copy their text: they reference the
// chapter's words [startWordIdx, endWordIdx), which stay in memory for
// the whole chapter. That is what lets every word keep its own style.
struct LineInfo {
  TextStyle style;
  int startWordIdx; // Used for anchor tracking during reflow
  int endWordIdx;   // exclusive
  bool isBlank;     // True only for slots written by the blank-line path
  uint8_t align;
  int16_t xOffset;    // from the text area's left edge
  int16_t avail;      // width available to this line
  int16_t naturalW;   // width with plain spaces
  int16_t gaps;       // stretchable gaps (for justification)
  int16_t height;     // vertical advance
  int16_t spaceBefore;
  int16_t startOff; // > 0: line starts inside its first word (after a hyphen)
  int16_t endOff;   // > 0: last word is cut here and drawn with a hyphen
};

static LineInfo chapterLines[MAX_CHAPTER_LINES];
static int totalLines = 0;

// Pages are runs of lines that fit the text area's height (lines can have
// different heights: headings, paragraph gaps).
static std::vector<int> pageStarts; // first line index of each page
static int pageUsedHeight = 0;      // height used on the last page so far
static int currentPageIdx = 0;

struct LayoutState {
  int chapterIndex = -1;
  int wordIdx = 0;
  bool complete = true;
  int targetWordIdx = -1; // Resume at this word after reflow
  int charOff = 0;        // bytes of words[wordIdx] already laid out
} layoutState;

struct Geometry {
  int pageW, pageH;  // logical page (portrait when rotated)
  int marginX;       // left/right margin
  int textTop, textBottom;
  int textW;
  int stepNormal;    // line advance for body text
  int fontHNormal;
  int paraIndent;
  int quoteIndent;
  int spaceW[kStyleCount];
};

static Geometry geo;
static bool geoDirty = true;

static int layoutMargin = 24;
static float readerFontScale = 1.0f;
static bool isRotated = false;

// ---------------------------------------------------------------------------
// App state
// ---------------------------------------------------------------------------

enum AppState {
  STATE_LIBRARY,
  STATE_READER,
  STATE_SETTINGS,
  STATE_PLUGINS, // the Plugins list (Triangle)
  STATE_PLUGIN   // a plugin's own menu
};
static AppState currentState = STATE_LIBRARY;
static AppState previousState = STATE_LIBRARY; // To return from settings

enum NavTab { TAB_CONTENTS = 0, TAB_BOOKMARKS = 1 };
static bool showNavMenu = false;
static int navTab = TAB_CONTENTS;
static int menuSelection = 0;
static int menuScroll = 0;
static std::vector<Bookmark> navBookmarks;

static CoverRenderer coverRenderer;
static Hyphenator hyphenator;
static std::string currentBookPath;
static int currentChapter = -1;

// Book progress weights: chapter sizes as a proxy for text length.
static std::vector<uint32_t> chapterCumWeight; // weight before chapter i
static uint32_t bookTotalWeight = 1;

static char toastText[64] = "";
static uint32_t toastUntil = 0;

int running = 0;

static void showToast(const char *msg, uint32_t ms = 1400) {
  snprintf(toastText, sizeof(toastText), "%s", msg);
  toastUntil = SDL_GetTicks() + ms;
}

static bool isNewlineWord(int i) {
  return i >= 0 && i < chapterWordCount && words[i] && words[i][0] == '\n';
}

static int faceFor(TextStyle style, uint16_t flags) {
  bool bold = (flags & WF_BOLD) || style == TextStyle::H1 ||
              style == TextStyle::H2 || style == TextStyle::H3 ||
              style == TextStyle::TITLE;
  bool italic = (flags & WF_ITALIC) != 0;
  return (bold ? FACE_BOLD : 0) | (italic ? FACE_ITALIC : 0);
}

static float spacingMultiplier() {
  switch (SettingsManager::Get().GetSettings().spacing) {
  case SpacingPreset::TIGHT:
    return 1.0f;
  case SpacingPreset::LOOSE:
    return 1.32f;
  case SpacingPreset::NORMAL:
  default:
    return 1.14f;
  }
}

static void applyMarginSetting() {
  switch (SettingsManager::Get().GetSettings().margin) {
  case MarginPreset::NARROW:
    layoutMargin = 12;
    break;
  case MarginPreset::WIDE:
    layoutMargin = 40;
    break;
  case MarginPreset::NORMAL:
  default:
    layoutMargin = 24;
    break;
  }
  geoDirty = true;
}

static void computeGeometry(TextRenderer &renderer) {
  const AppSettings &s = SettingsManager::Get().GetSettings();
  geo.pageW = isRotated ? SCREEN_HEIGHT : SCREEN_WIDTH;
  geo.pageH = isRotated ? SCREEN_WIDTH : SCREEN_HEIGHT;
  geo.marginX = isRotated ? std::max(10, layoutMargin * 2 / 3) : layoutMargin;
  geo.textTop = 28;
  geo.textBottom = geo.pageH - (s.showProgress ? 26 : 14);
  geo.textW = geo.pageW - 2 * geo.marginX;
  geo.fontHNormal = renderer.GetLineHeight(TextStyle::NORMAL);
  geo.stepNormal = (int)(geo.fontHNormal * spacingMultiplier());
  if (geo.stepNormal < 8)
    geo.stepNormal = 8;
  geo.paraIndent = (int)(geo.fontHNormal * 1.1f);
  geo.quoteIndent = (int)(geo.fontHNormal * 1.2f);
  for (int i = 0; i < kStyleCount; i++)
    geo.spaceW[i] = renderer.MeasureTextWidth(" ", (TextStyle)i);
  geoDirty = false;
}

static int lineStep(TextRenderer &renderer, TextStyle style) {
  if (style == TextStyle::NORMAL)
    return geo.stepNormal;
  return (int)(renderer.GetLineHeight(style) * 1.12f);
}

static int wordWidth(TextRenderer &renderer, int i) {
  if (wordWidths[i] < 0)
    wordWidths[i] = renderer.MeasureTextWidth(
        words[i], wordStyles[i], faceFor(wordStyles[i], wordFlags[i]));
  return wordWidths[i];
}

// Width of words[i][from, to), optionally followed by a hyphen.
static int partWidth(TextRenderer &renderer, int i, int from, int to,
                     bool hyphen) {
  char tmp[264];
  int n = std::max(0, std::min(to, wordLens[i]) - from);
  if (n > 255)
    n = 255;
  memcpy(tmp, words[i] + from, n);
  if (hyphen)
    tmp[n++] = '-';
  tmp[n] = '\0';
  return renderer.MeasureTextWidth(tmp, wordStyles[i],
                                   faceFor(wordStyles[i], wordFlags[i]));
}

void resetLayout(int chapterIndex, EpubReader &reader,
                 HtmlTextExtractor &extractor) {
  if (chapterIndex < 0)
    return;

  memset(words, 0, sizeof(words));
  memset(wordStyles, 0, sizeof(wordStyles));
  memset(wordLens, 0, sizeof(wordLens));
  memset(wordFlags, 0, sizeof(wordFlags));
  chapterWordCount = 0;

  uint8_t *raw_data = reader.LoadChapter(chapterIndex);
  if (raw_data) {
    chapterWordCount =
        extractor.ExtractWords((char *)raw_data, words, wordStyles, wordLens,
                               MAX_WORDS, wordBuffer, WORD_BUFFER_SIZE,
                               wordFlags);
    free(raw_data);
  }

  memset(wordWidths, -1, sizeof(wordWidths));

  layoutState.chapterIndex = chapterIndex;
  layoutState.wordIdx = 0;
  layoutState.charOff = 0;
  layoutState.complete = false;
  layoutState.targetWordIdx = -1;

  totalLines = 0;
  currentPageIdx = 0;
  pageUsedHeight = 0;
  pageStarts.clear();
  pageStarts.reserve(256); // Pre-allocate to prevent heap churn
  geoDirty = true;

  DebugLogger::Log("Layout Reset for Ch %d (%d words)", chapterIndex,
                   chapterWordCount);
}

// First word shown on the current page (anchor for reflow and saving).
static int pageEndLine(int p);

static int currentPageStartWord() {
  if (currentPageIdx < 0 || currentPageIdx >= (int)pageStarts.size())
    return 0;
  int s = pageStarts[currentPageIdx];
  if (s >= totalLines)
    return 0;
  int e = pageEndLine(currentPageIdx);
  for (int li = s; li < e; li++) {
    const LineInfo &L = chapterLines[li];
    if (L.isBlank)
      continue;
    // A page that opens with the tail of a hyphenated word is anchored on
    // the next whole word, so resuming doesn't land on the previous page.
    if (L.startOff > 0 && L.startWordIdx + 1 < L.endWordIdx)
      return L.startWordIdx + 1;
    return L.startWordIdx;
  }
  return chapterLines[s].startWordIdx;
}

static int pageEndLine(int p) {
  if (p + 1 < (int)pageStarts.size())
    return pageStarts[p + 1];
  return totalLines;
}

static int currentPageEndWord() {
  int end = pageEndLine(currentPageIdx);
  if (end <= 0 || end > totalLines)
    return 0;
  return chapterLines[end - 1].endWordIdx;
}

void reflowLayout() {
  if (layoutState.chapterIndex < 0)
    return;

  // Remember current position
  layoutState.targetWordIdx = currentPageStartWord();

  memset(wordWidths, -1, sizeof(wordWidths));
  geoDirty = true;

  layoutState.wordIdx = 0;
  layoutState.charOff = 0;
  layoutState.complete = false;
  totalLines = 0;
  currentPageIdx = 0;
  pageUsedHeight = 0;
  pageStarts.clear();

  DebugLogger::Log("Reflow started: targetWord=%d", layoutState.targetWordIdx);
}

// Adds line `li` to the pagination, starting a new page when it doesn't
// fit. Spacing above a line (and blank lines) vanish at the top of a page.
static void paginateLine(int li) {
  LineInfo &L = chapterLines[li];
  int avail = geo.textBottom - geo.textTop;
  if (pageStarts.empty()) {
    pageStarts.push_back(li);
    pageUsedHeight = 0;
  }
  int h = (pageUsedHeight == 0) ? (L.isBlank ? 0 : L.height)
                                : L.spaceBefore + L.height;
  if (pageUsedHeight > 0 && pageUsedHeight + h > avail) {
    pageStarts.push_back(li);
    pageUsedHeight = 0;
    h = L.isBlank ? 0 : L.height;
  }
  pageUsedHeight += h;
}

static void focusIfTarget(int li) {
  const LineInfo &L = chapterLines[li];
  if (layoutState.targetWordIdx >= 0 &&
      L.startWordIdx <= layoutState.targetWordIdx &&
      (L.endWordIdx > layoutState.targetWordIdx ||
       (L.isBlank && L.startWordIdx == layoutState.targetWordIdx))) {
    currentPageIdx = (int)pageStarts.size() - 1;
    layoutState.targetWordIdx = -1; // Position focused
  }
}

bool processLayout(EpubReader &reader, TextRenderer &renderer,
                   int maxWords = 200) {
  if (layoutState.complete || layoutState.chapterIndex < 0)
    return true;

  if (geoDirty)
    computeGeometry(renderer);

  const AppSettings &settings = SettingsManager::Get().GetSettings();
  (void)reader;
  int wordsProcessed = 0;

  while (layoutState.wordIdx < chapterWordCount && wordsProcessed < maxWords &&
         totalLines < MAX_CHAPTER_LINES) {
    if (isNewlineWord(layoutState.wordIdx)) {
      // A single '\n' word just ends the previous line; two or more in a
      // row (e.g. <br><br>) make a visible blank line.
      int runStart = layoutState.wordIdx;
      int newlines = 0;
      while (isNewlineWord(layoutState.wordIdx)) {
        layoutState.wordIdx++;
        wordsProcessed++;
        newlines++;
      }

      // "Spaced" paragraph style: a gap between body paragraphs.
      bool paraGap = false;
      if (newlines == 1 &&
          settings.paragraphStyle == ParagraphStyle::SPACED &&
          layoutState.wordIdx < chapterWordCount &&
          (wordFlags[layoutState.wordIdx] & WF_PARA) &&
          wordStyles[layoutState.wordIdx] == TextStyle::NORMAL &&
          totalLines > 0 &&
          chapterLines[totalLines - 1].style == TextStyle::NORMAL) {
        paraGap = true;
        newlines = 2;
      }

      bool prevBlank = totalLines > 0 && chapterLines[totalLines - 1].isBlank;
      NewlineRunResult run = LayoutNewlineRun(
          runStart, newlines, totalLines, MAX_CHAPTER_LINES, 1, prevBlank,
          layoutState.targetWordIdx, layoutState.wordIdx, chapterLines);
      if (run.emitted) {
        LineInfo &L = chapterLines[run.emittedSlotIndex];
        L.align = ALIGN_LEFT;
        L.xOffset = 0;
        L.avail = (int16_t)geo.textW;
        L.naturalW = 0;
        L.gaps = 0;
        L.spaceBefore = 0;
        L.startOff = 0;
        L.endOff = 0;
        L.height = (int16_t)(paraGap ? geo.stepNormal / 2 : geo.stepNormal * 3 / 4);
        totalLines = run.newTotalLines;
        paginateLine(run.emittedSlotIndex);
        if (run.focusTarget) {
          currentPageIdx = (int)pageStarts.size() - 1;
          layoutState.targetWordIdx = -1;
        }
      }
      continue;
    }

    int lineStart = layoutState.wordIdx;
    int startOff = layoutState.charOff;
    layoutState.charOff = 0;
    TextStyle style = wordStyles[lineStart];
    uint16_t lf = wordFlags[lineStart];
    bool heading = style != TextStyle::NORMAL;
    bool center = heading || (lf & WF_CENTER);
    int quote = (lf & WF_QUOTE) ? geo.quoteIndent : 0;
    int avail = geo.textW - 2 * quote;

    // First-line indent for body paragraphs, except right after a heading,
    // a scene break or a blank line (the usual book convention).
    int firstIndent = 0;
    if (!center && (lf & WF_PARA) && startOff == 0 &&
        settings.paragraphStyle == ParagraphStyle::INDENT) {
      bool afterBreak = true;
      if (totalLines > 0) {
        const LineInfo &prev = chapterLines[totalLines - 1];
        afterBreak = prev.isBlank || prev.style != TextStyle::NORMAL ||
                     prev.align == ALIGN_CENTER;
      }
      if (!afterBreak)
        firstIndent = geo.paraIndent;
    }
    int lineAvail = avail - firstIndent;

    bool canHyphenate = settings.hyphenate && hyphenator.IsLoaded() &&
                        !center && style == TextStyle::NORMAL;
    int width = 0, gaps = 0;
    int endOff = 0;
    while (layoutState.wordIdx < chapterWordCount &&
           !isNewlineWord(layoutState.wordIdx)) {
      // A group is a word plus the fragments glued to it (style splits
      // like "<i>word</i>,"): it never breaks across lines.
      int g0 = layoutState.wordIdx;
      bool tail = g0 == lineStart && startOff > 0;
      int gw = tail ? partWidth(renderer, g0, startOff, wordLens[g0], false)
                    : wordWidth(renderer, g0);
      int j = g0 + 1;
      while (j < chapterWordCount && !isNewlineWord(j) &&
             (wordFlags[j] & WF_NOBREAK)) {
        gw += wordWidth(renderer, j);
        j++;
      }
      int sp = (width == 0 || (wordFlags[g0] & WF_NOSPACE))
                   ? 0
                   : geo.spaceW[(int)wordStyles[g0]];
      if (width + sp + gw > lineAvail && (width > 0 || gw > lineAvail)) {
        // Doesn't fit: hyphenate the word if a piece of it fills the gap
        // (only plain single words; the tail of a split word stays whole).
        int room = lineAvail - width - sp;
        if (canHyphenate && !tail && j == g0 + 1 &&
            room >= geo.spaceW[(int)style] * 2) {
          int br[24];
          int n = hyphenator.Find(words[g0], wordLens[g0], br, 24);
          for (int b = n - 1; b >= 0; b--) {
            int pw = partWidth(renderer, g0, 0, br[b], true);
            if (pw <= room) {
              if (width > 0)
                gaps++;
              width += sp + pw;
              endOff = br[b];
              layoutState.charOff = br[b]; // next line starts mid-word
              break;
            }
          }
        }
        if (width > 0)
          break;
      }
      if (width > 0)
        gaps++;
      width += sp + gw;
      wordsProcessed += j - g0;
      layoutState.wordIdx = j;
    }
    int lineEnd = endOff > 0 ? layoutState.wordIdx + 1 : layoutState.wordIdx;

    LineInfo &L = chapterLines[totalLines];
    L.style = style;
    L.startWordIdx = lineStart;
    L.endWordIdx = lineEnd;
    L.isBlank = false;
    L.naturalW = (int16_t)width;
    L.gaps = (int16_t)gaps;
    L.avail = (int16_t)lineAvail;
    L.height = (int16_t)lineStep(renderer, style);
    L.startOff = (int16_t)startOff;
    L.endOff = (int16_t)endOff;

    bool endsParagraph = endOff == 0 && (lineEnd >= chapterWordCount ||
                                         isNewlineWord(lineEnd));
    if (center) {
      L.align = ALIGN_CENTER;
      L.xOffset = (int16_t)(quote + std::max(0, (avail - width) / 2));
    } else {
      L.align = (settings.justify && !endsParagraph && gaps > 0)
                    ? ALIGN_JUSTIFY
                    : ALIGN_LEFT;
      L.xOffset = (int16_t)(quote + firstIndent);
    }

    // Breathing room around headings.
    L.spaceBefore = 0;
    if (totalLines > 0) {
      const LineInfo &prev = chapterLines[totalLines - 1];
      if (heading && prev.style == TextStyle::NORMAL && !prev.isBlank)
        L.spaceBefore = (int16_t)(geo.stepNormal * 3 / 4);
      else if (!heading && prev.style != TextStyle::NORMAL)
        L.spaceBefore = (int16_t)(geo.stepNormal / 2);
    }

    totalLines++;
    paginateLine(totalLines - 1);
    focusIfTarget(totalLines - 1);
  }

  if (layoutState.wordIdx >= chapterWordCount ||
      totalLines >= MAX_CHAPTER_LINES) {
    layoutState.complete = true;
    if (pageStarts.empty())
      pageStarts.push_back(0);
    // A target past the last line (e.g. after the chapter got shorter):
    // land on the last page.
    if (layoutState.targetWordIdx >= 0) {
      currentPageIdx = (int)pageStarts.size() - 1;
      layoutState.targetWordIdx = -1;
    }
    DebugLogger::Log("Layout Complete: %d lines, %d pages", totalLines,
                     (int)pageStarts.size());
  }

  return layoutState.complete;
}

// Runs the layout until the pending target position is placed.
static void resolveTarget(EpubReader &reader, TextRenderer &renderer) {
  while (layoutState.targetWordIdx >= 0 && !layoutState.complete)
    processLayout(reader, renderer, 2000);
}

// Makes sure page p is fully laid out (or the chapter is complete).
static void ensurePageReady(EpubReader &reader, TextRenderer &renderer,
                            int p) {
  while (!layoutState.complete && (int)pageStarts.size() <= p + 1)
    processLayout(reader, renderer, 1000);
}

static void computeBookWeights(const EpubMetadata &meta) {
  chapterCumWeight.assign(meta.spine.size() + 1, 0);
  uint32_t acc = 0;
  for (size_t i = 0; i < meta.spine.size(); i++) {
    chapterCumWeight[i] = acc;
    acc += std::max<uint32_t>(meta.spine[i].uncompSize, 1);
  }
  chapterCumWeight[meta.spine.size()] = acc;
  bookTotalWeight = std::max<uint32_t>(acc, 1);
}

static float chapterStartPercent(int ch) {
  if (ch < 0 || ch >= (int)chapterCumWeight.size())
    return 0.0f;
  return 100.0f * chapterCumWeight[ch] / bookTotalWeight;
}

// Whole-book completion for the current page, 0..100.
static float bookPercent(const EpubMetadata &meta) {
  if (currentChapter < 0 || meta.spine.empty())
    return 0.0f;
  int nch = (int)meta.spine.size();
  bool lastPage = layoutState.complete &&
                  currentPageIdx >= (int)pageStarts.size() - 1;
  if (currentChapter == nch - 1 && lastPage)
    return 100.0f;
  float within = 0.0f;
  if (lastPage)
    within = 1.0f;
  else if (chapterWordCount > 0)
    within = (float)currentPageEndWord() / chapterWordCount;
  float w = chapterCumWeight[currentChapter] +
            within * (chapterCumWeight[currentChapter + 1] -
                      chapterCumWeight[currentChapter]);
  float pct = 100.0f * w / bookTotalWeight;
  return std::min(100.0f, std::max(0.0f, pct));
}

static void recordProgress(const EpubMetadata &meta) {
  if (currentBookPath.empty())
    return;
  int word = currentChapter >= 0 ? currentPageStartWord() : 0;
  SettingsManager::Get().UpdateProgress(currentBookPath, currentChapter, word,
                                        bookPercent(meta));
}

// Opens chapter ch, skipping chapters with no text (image-only pages) in
// the direction of travel. Returns false when there is nowhere to go.
static bool enterChapter(int ch, bool forward, EpubReader &reader,
                         TextRenderer &renderer, HtmlTextExtractor &extractor) {
  const EpubMetadata &meta = reader.GetMetadata();
  int n = (int)meta.spine.size();
  int origCh = currentChapter;
  int origWord = currentChapter >= 0 ? currentPageStartWord() : 0;
  for (int c = ch; c >= 0 && c < n; c += forward ? 1 : -1) {
    resetLayout(c, reader, extractor);
    while (!layoutState.complete && totalLines == 0)
      processLayout(reader, renderer, 1000);
    if (totalLines == 0)
      continue; // empty chapter: keep going
    currentChapter = c;
    if (forward) {
      currentPageIdx = 0;
      ensurePageReady(reader, renderer, 0);
    } else {
      while (!layoutState.complete)
        processLayout(reader, renderer, 4000);
      currentPageIdx = (int)pageStarts.size() - 1;
    }
    return true;
  }
  // Nothing readable that way: restore the page we were on.
  if (origCh >= 0) {
    currentChapter = origCh;
    resetLayout(origCh, reader, extractor);
    layoutState.targetWordIdx = origWord;
    resolveTarget(reader, renderer);
    ensurePageReady(reader, renderer, currentPageIdx);
  }
  return false;
}

// Jumps to a stored position (chapter + word).
static void goToPosition(int ch, int word, EpubReader &reader,
                         TextRenderer &renderer, HtmlTextExtractor &extractor) {
  const EpubMetadata &meta = reader.GetMetadata();
  if (ch < 0 || ch >= (int)meta.spine.size()) {
    currentChapter = -1;
    return;
  }
  currentChapter = ch;
  resetLayout(ch, reader, extractor);
  layoutState.targetWordIdx = std::max(0, word);
  resolveTarget(reader, renderer);
  ensurePageReady(reader, renderer, currentPageIdx);
}

// Text characters (code points that are not spaces) in word i of the
// loaded chapter: the unit epub_cfi.cpp measures a chapter in.
static long long wordChars(int i) {
  if (i < 0 || i >= chapterWordCount || !words[i] || isNewlineWord(i))
    return 0;
  long long n = 0;
  for (int k = 0; k < wordLens[i]; k++) {
    unsigned char c = (unsigned char)words[i][k];
    if ((c & 0xC0) != 0x80 && c != ' ' && c != '\t' && c != '\n')
      n++;
  }
  return n;
}

static long long chapterChars() {
  long long n = 0;
  for (int i = 0; i < chapterWordCount; i++)
    n += wordChars(i);
  return n;
}

// Jumps to `fraction` (0..1) of the way through chapter ch.
static void goToFraction(int ch, double fraction, EpubReader &reader,
                         TextRenderer &renderer,
                         HtmlTextExtractor &extractor) {
  const EpubMetadata &meta = reader.GetMetadata();
  if (ch < 0 || ch >= (int)meta.spine.size())
    return;
  currentChapter = ch;
  resetLayout(ch, reader, extractor);
  // The word holding that share of the chapter's text.
  long long target = (long long)(fraction * (double)chapterChars());
  long long acc = 0;
  int w = 0;
  while (w < chapterWordCount - 1 && acc + wordChars(w) <= target)
    acc += wordChars(w++);
  layoutState.targetWordIdx = std::max(0, w);
  resolveTarget(reader, renderer);
  ensurePageReady(reader, renderer, currentPageIdx);
}

// A plugin's reading position (an EPUB CFI) for this book: the chapter
// and how far into it. False if it does not fit the book.
static bool cfiToPlace(const std::string &text, EpubReader &reader, int &ch,
                       double &fraction) {
  EpubCfi cfi;
  if (!Cfi::Parse(text, cfi))
    return false;
  const EpubMetadata &meta = reader.GetMetadata();
  for (int i = 0; i < (int)meta.spine.size(); i++) {
    if (meta.spine[i].itemref != cfi.itemref)
      continue;
    uint8_t *xhtml = reader.LoadChapter(i);
    if (!xhtml)
      return false;
    fraction = Cfi::ToFraction((const char *)xhtml, meta.spine[i].uncompSize,
                               cfi.path, cfi.offset);
    free(xhtml);
    ch = i;
    return fraction >= 0;
  }
  return false;
}

// The current page as an EPUB CFI, for plugins. "" on the title page.
static std::string placeToCfi(EpubReader &reader) {
  const EpubMetadata &meta = reader.GetMetadata();
  if (currentChapter < 0 || currentChapter >= (int)meta.spine.size())
    return "";
  long long total = chapterChars(), before = 0;
  int start = currentPageStartWord();
  for (int i = 0; i < start && i < chapterWordCount; i++)
    before += wordChars(i);
  double fraction = total > 0 ? (double)before / (double)total : 0.0;
  uint8_t *xhtml = reader.LoadChapter(currentChapter);
  if (!xhtml)
    return "";
  EpubCfi cfi;
  cfi.spineStep = meta.spineStep;
  cfi.itemref = meta.spine[currentChapter].itemref;
  bool ok = Cfi::FromFraction((const char *)xhtml,
                              meta.spine[currentChapter].uncompSize, fraction,
                              cfi.path, cfi.offset);
  free(xhtml);
  return ok ? Cfi::Format(cfi) : "";
}

// The current page for a plugin: its CFI and how far through the book
// its first word is. Empty on the title page.
static BookPlace currentPlace(EpubReader &reader) {
  BookPlace place;
  const EpubMetadata &meta = reader.GetMetadata();
  if (currentChapter < 0 || currentChapter >= (int)meta.spine.size() ||
      currentChapter + 1 >= (int)chapterCumWeight.size())
    return place;
  place.cfi = placeToCfi(reader);
  double within = chapterWordCount > 0
                      ? (double)currentPageStartWord() / chapterWordCount
                      : 0.0;
  double w = chapterCumWeight[currentChapter] +
             within * (chapterCumWeight[currentChapter + 1] -
                       chapterCumWeight[currentChapter]);
  place.fraction = std::min(1.0, std::max(0.0, w / bookTotalWeight));
  return place;
}

// Where a plugin's place is in this book: the chapter and how far into
// it, from the CFI or else the fraction of the book. False if neither
// fits.
static bool placeToChapter(const BookPlace &place, EpubReader &reader,
                           int &ch, double &fraction) {
  if (!place.cfi.empty() && cfiToPlace(place.cfi, reader, ch, fraction))
    return true;
  int n = (int)reader.GetMetadata().spine.size();
  if (place.fraction < 0 || n == 0 ||
      (int)chapterCumWeight.size() != n + 1)
    return false;
  double w = place.fraction * bookTotalWeight;
  ch = 0;
  while (ch < n - 1 && chapterCumWeight[ch + 1] <= w)
    ch++;
  double span = chapterCumWeight[ch + 1] - chapterCumWeight[ch];
  fraction = span > 0 ? (w - chapterCumWeight[ch]) / span : 0.0;
  fraction = std::min(1.0, std::max(0.0, fraction));
  return true;
}

// ---------------------------------------------------------------------------
// Drawing helpers in "logical" page coordinates. When the screen is
// rotated (TATE), the logical page is 272x480 and is mapped onto the
// 480x272 screen with a 90-degree turn.
// ---------------------------------------------------------------------------

static SDL_Renderer *gSdl = nullptr;

static void setColor(uint32_t c, uint8_t alpha = 255) {
  SDL_SetRenderDrawColor(gSdl, c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF,
                         alpha);
}

static void fillRectL(int x, int y, int w, int h, uint32_t color,
                      uint8_t alpha = 255) {
  if (w <= 0 || h <= 0)
    return;
  SDL_SetRenderDrawBlendMode(gSdl, alpha == 255 ? SDL_BLENDMODE_NONE
                                                : SDL_BLENDMODE_BLEND);
  setColor(color, alpha);
  SDL_Rect r;
  if (isRotated)
    r = {SCREEN_WIDTH - y - h, x, h, w};
  else
    r = {x, y, w, h};
  SDL_RenderFillRect(gSdl, &r);
}

static void textL(TextRenderer &tr, const char *s, int x, int y,
                  uint32_t color, TextStyle style = TextStyle::SMALL,
                  int face = FACE_REGULAR) {
  uint64_t key = tr.GetCacheKey(s, style, face);
  if (isRotated)
    tr.RenderTextWithKey(s, key, SCREEN_WIDTH - y, x, color, style, 90.0f,
                         face);
  else
    tr.RenderTextWithKey(s, key, x, y, color, style, 0.0f, face);
}

static int pageWidth() { return isRotated ? SCREEN_HEIGHT : SCREEN_WIDTH; }
static int pageHeight() { return isRotated ? SCREEN_WIDTH : SCREEN_HEIGHT; }

static void textCenteredL(TextRenderer &tr, const char *s, int y,
                          uint32_t color, TextStyle style = TextStyle::SMALL,
                          int face = FACE_REGULAR) {
  int w = tr.MeasureTextWidth(s, style, face);
  textL(tr, s, (pageWidth() - w) / 2, y, color, style, face);
}

// Shortens UTF-8 text with an ellipsis to fit maxW pixels.
static std::string ellipsize(TextRenderer &tr, const char *s, int maxW,
                             TextStyle style = TextStyle::SMALL) {
  std::string out = s ? s : "";
  if (tr.MeasureTextWidth(out.c_str(), style) <= maxW)
    return out;
  while (!out.empty()) {
    // drop one UTF-8 character
    size_t n = out.size() - 1;
    while (n > 0 && ((unsigned char)out[n] & 0xC0) == 0x80)
      n--;
    out.resize(n);
    std::string t = out + "\xE2\x80\xA6";
    if (tr.MeasureTextWidth(t.c_str(), style) <= maxW)
      return t;
  }
  return out;
}

static void drawBookmarkRibbon(int x, int y, const ThemeColors &tc) {
  int w = 10, h = 16;
  fillRectL(x, y, w, h, tc.selection);
  // V notch at the bottom
  for (int r = 0; r < 4; r++) {
    int half = 4 - r;
    fillRectL(x + w / 2 - half, y + h - 1 - r, half * 2, 1, tc.background);
  }
}

static void drawLine(TextRenderer &tr, const LineInfo &L, int y,
                     const ThemeColors &tc) {
  int x = geo.marginX + L.xOffset;
  int extra = 0, perGap = 0, rem = 0;
  if (L.align == ALIGN_JUSTIFY && L.gaps > 0) {
    extra = L.avail - L.naturalW;
    if (extra < 0)
      extra = 0;
    perGap = extra / L.gaps;
    rem = extra % L.gaps;
  }
  uint32_t color = L.style == TextStyle::NORMAL ? tc.text : tc.heading;
  int lineH = tr.GetLineHeight(L.style);
  int ascent = tr.GetAscent(L.style);
  int ty = y + (L.height - lineH) / 2;
  int thick = std::max(1, lineH / 18);

  // Hyphenated words: the line may hold only the tail or the head.
  char part[264];
  auto wordText = [&](int i, bool &partial) -> const char * {
    partial = false;
    int from = (i == L.startWordIdx) ? L.startOff : 0;
    if (i == L.endWordIdx - 1 && L.endOff > 0) {
      int n = std::max(0, std::min<int>(L.endOff - from, 255));
      memcpy(part, words[i] + from, n);
      part[n++] = '-';
      part[n] = '\0';
      partial = true;
      return part;
    }
    if (from > 0) {
      partial = true;
      return words[i] + from;
    }
    return words[i];
  };

  // Left-to-right positions first. A run of right-to-left (Hebrew) words
  // is then mirrored inside the span it occupies, so a Hebrew phrase reads
  // right to left while the English around it keeps its order.
  int count = L.endWordIdx - L.startWordIdx;
  std::vector<int> drawX(count > 0 ? count : 0);
  std::vector<int> drawW(count > 0 ? count : 0);
  bool anyRtl = false;
  {
    int px = x, gi = 0;
    for (int i = L.startWordIdx; i < L.endWordIdx; i++) {
      uint16_t f = wordFlags[i];
      if (i > L.startWordIdx && !(f & WF_NOBREAK)) {
        if (!(f & WF_NOSPACE))
          px += geo.spaceW[(int)wordStyles[i]];
        px += perGap + (gi < rem ? 1 : 0);
        gi++;
      }
      bool partial;
      const char *txt = wordText(i, partial);
      int face = faceFor(wordStyles[i], f);
      int w = partial ? tr.MeasureTextWidth(txt, wordStyles[i], face)
                      : (wordWidths[i] >= 0 ? wordWidths[i] : 0);
      drawX[i - L.startWordIdx] = px;
      drawW[i - L.startWordIdx] = w;
      px += w;
      if (!anyRtl && ScriptRuns::IsRtlWord(words[i]))
        anyRtl = true;
    }
  }
  // A run of several right-to-left words is drawn as one string, so
  // HarfBuzz orders the whole phrase right to left and punctuation at its
  // edges (a closing lemma bracket) stays at the phrase's edge.
  std::vector<int> runEnd(count > 0 ? count : 0, -1); // a -> b for a run
  if (anyRtl) {
    for (int a = 0; a < count;) {
      if (!ScriptRuns::IsRtlWord(words[L.startWordIdx + a])) {
        a++;
        continue;
      }
      int b = a;
      while (b + 1 < count &&
             ScriptRuns::IsRtlWord(words[L.startWordIdx + b + 1]) &&
             !(wordFlags[L.startWordIdx + b + 1] & WF_NOBREAK))
        b++;
      bool partial = (a == 0 && L.startOff > 0) ||
                     (b == count - 1 && L.endOff > 0);
      if (b > a && !partial)
        runEnd[a] = b;
      a = b + 1;
    }
  }

  int gapIdx = 0;
  int ulStart = -1, stStart = -1;
  for (int i = L.startWordIdx; i < L.endWordIdx; i++) {
    uint16_t f = wordFlags[i];
    if (i > L.startWordIdx && !(f & WF_NOBREAK)) {
      if (!(f & WF_NOSPACE))
        x += geo.spaceW[(int)wordStyles[i]];
      x += perGap + (gapIdx < rem ? 1 : 0);
      gapIdx++;
    }
    int face = faceFor(wordStyles[i], f);
    bool partial;
    const char *txt = wordText(i, partial);
    int k = i - L.startWordIdx;
    int dx = drawX[k];
    std::string phrase;
    bool skip = false;
    for (int a = 0; a < k && !skip; a++)
      skip = runEnd[a] >= k; // drawn with its run's first word
    if (runEnd[k] > k) {
      for (int j = k; j <= runEnd[k]; j++) {
        if (j > k)
          phrase += ' ';
        phrase += words[L.startWordIdx + j];
      }
      txt = phrase.c_str();
      // Centre the phrase in the span its words were justified into.
      int span = drawX[runEnd[k]] + drawW[runEnd[k]] - dx;
      int pw = tr.MeasureTextWidth(txt, wordStyles[i], face);
      dx += (span - pw) / 2;
    }
    if (!skip) {
      uint64_t key = tr.GetCacheKey(txt, wordStyles[i], face);
      if (isRotated)
        tr.RenderTextWithKey(txt, key, SCREEN_WIDTH - ty, dx, color,
                             wordStyles[i], 90.0f, face);
      else
        tr.RenderTextWithKey(txt, key, dx, ty, color, wordStyles[i], 0.0f,
                             face);
    }
    int w = drawW[k];

    // Underline / strikethrough runs span the spaces between words.
    bool nextUl = i + 1 < L.endWordIdx && (wordFlags[i + 1] & WF_UNDERLINE);
    bool nextSt = i + 1 < L.endWordIdx && (wordFlags[i + 1] & WF_STRIKE);
    if (f & WF_UNDERLINE) {
      if (ulStart < 0)
        ulStart = x;
      if (!nextUl) {
        fillRectL(ulStart, ty + ascent + 2, x + w - ulStart, thick, color);
        ulStart = -1;
      }
    }
    if (f & WF_STRIKE) {
      if (stStart < 0)
        stStart = x;
      if (!nextSt) {
        fillRectL(stStart, ty + ascent * 2 / 3, x + w - stStart, thick, color);
        stStart = -1;
      }
    }
    x += w;
  }
}

// ---------------------------------------------------------------------------

// Free user memory (outside the C heap) in the log, to see what uses it.
static void logFreeMemory(const char *where) {
  DebugLogger::Log("Memory %s: %d KB free, largest block %d KB", where,
                   (int)(sceKernelTotalFreeMemSize() / 1024),
                   (int)(sceKernelMaxFreeMemSize() / 1024));
}

int main(int argc, char *argv[]) {
  printf("PSPReader: main() starting...\n");
  DebugLogger::Init();
  DebugLogger::Log("App starting...");
  SettingsManager::Get().Load();
  DebugLogger::Log("Settings Loaded");

  AppSettings &settings = SettingsManager::Get().GetSettings();
  readerFontScale = settings.fontScale;
  applyMarginSetting();
  DebugLogger::Log("Font scale: %.1f, Theme: %d", readerFontScale,
                   (int)settings.theme);

  scePowerSetClockFrequency(333, 333, 166);
  // Find the plugins switched on (plugins/<name>/). If one uses Wi-Fi,
  // this loads the network modules now, while the memory the heap leaves
  // free is still there; it does not switch the radio on.
  logFreeMemory("at start");
  Plugins::Init();
  logFreeMemory("after network modules");
  printf("Initializing SDL...\n");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) <
      0) {
    printf("SDL_Init FAILED: %s\n", SDL_GetError());
    return 1;
  }
  logFreeMemory("after SDL_Init");
  // Plugins' network work runs on their own threads.
  Plugins::Start();
  logFreeMemory("after plugins started");

  SDL_Joystick *joy = nullptr;
  if (SDL_NumJoysticks() > 0) {
    printf("Opening Joystick 0...\n");
    joy = SDL_JoystickOpen(0);
  }

  SDL_Window *window =
      SDL_CreateWindow("PSPReader", SDL_WINDOWPOS_UNDEFINED,
                       SDL_WINDOWPOS_UNDEFINED, 480, 272, 0);
  printf("Creating Renderer...\n");
  SDL_Renderer *sdlRenderer = SDL_CreateRenderer(
      window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  gSdl = sdlRenderer;

  SDL_Event event;

  printf("Initializing TextRenderer...\n");
  TextRenderer renderer;
  renderer.Initialize(sdlRenderer);

  // User fonts dropped into fonts/custom/ (scanned once at startup).
  std::vector<CustomFontFamily> customFonts = FontCatalog::Scan("fonts/custom");
  DebugLogger::Log("Custom font families: %d", (int)customFonts.size());
  auto findCustomFont = [&](const char *name) {
    for (size_t i = 0; i < customFonts.size(); i++)
      if (strcasecmp(customFonts[i].name.c_str(), name) == 0)
        return (int)i;
    return -1;
  };
  // Applies settings.fontFamily to the renderer. A custom font that is no
  // longer on the Memory Stick falls back to the default serif.
  auto applyFontFamily = [&]() {
    if (settings.fontFamily == FontFamily::CUSTOM) {
      int idx = findCustomFont(settings.customFont);
      if (idx < 0)
        settings.fontFamily = FontFamily::SERIF;
      else
        renderer.SetCustomFamily(customFonts[idx].files);
    }
    renderer.SetFontFamily(settings.fontFamily);
  };
  applyFontFamily();
  renderer.SetTheme(settings.theme);
  printf("Loading fonts...\n");
  if (!renderer.LoadFont(1.0f)) {
    printf("CRITICAL: Failed to load fonts!\n");
  }

  // App logo (bookshelf + PSPReader wordmark) for the splash and the empty
  // library. Optional: the app works without the file.
  SDL_Texture *logoTex = nullptr;
  int logoW = 0, logoH = 0;
  if (SDL_Surface *s = IMG_Load("assets/logo_small.png")) {
    logoTex = SDL_CreateTextureFromSurface(sdlRenderer, s);
    logoW = s->w;
    logoH = s->h;
    SDL_FreeSurface(s);
  }
  auto drawLogo = [&](int centerY) {
    if (!logoTex)
      return false;
    SDL_Rect dst = {(480 - logoW) / 2, centerY - logoH / 2, logoW, logoH};
    SDL_RenderCopy(sdlRenderer, logoTex, nullptr, &dst);
    return true;
  };

  LibraryManager library;
  printf("Library Object Initialized (Deferred Scan)\n");

  EpubReader reader;
  HtmlTextExtractor htmlExtractor;

  InputHandler input;
  running = 1;

  int libSelection = 0;
  uint32_t frameCount = 0;
  bool isScanning = true;
  uint32_t lastRenderTicks = 0;
  DebugLogger::Log("Entering main loop");

  int settingsSelection = 0;

  auto leaveReader = [&]() {
    // A book a plugin brought in: share the place with it.
    if (Plugin *owner = Plugins::Owner(currentBookPath)) {
      BookPlace place = currentPlace(reader);
      if (!place.Empty())
        owner->SavePlace(currentBookPath, place);
    }
    recordProgress(reader.GetMetadata());
    SettingsManager::Get().FlushProgress();
    currentState = STATE_LIBRARY;
    showNavMenu = false;
    renderer.SetFontMode(FontMode::SMART);
    renderer.LoadFont(1.0f);
    geoDirty = true;
    renderer.ClearCache();
    library.ApplyProgress();
    libSelection = 0; // most recently read book is first
    reader.Close(); // let go of the file (a plugin may remove it)
  };

  // Opens a book in the reader, where it was left off.
  auto openBook = [&](const std::string &path) -> bool {
    // Opening reads and lays out a lot: full speed for it.
    if (currentPowerMode != POWER_MODE_PERFORMANCE) {
      SetPowerMode(POWER_MODE_PERFORMANCE);
      currentPowerMode = POWER_MODE_PERFORMANCE;
    }
    if (reader.Open(path.c_str())) {
      currentState = STATE_READER;
      currentBookPath = path;
      currentChapter = -1;
      showNavMenu = false;
      layoutState.complete = true;
      layoutState.chapterIndex = -1;
      totalLines = 0;
      pageStarts.clear();
      currentPageIdx = 0;
      computeBookWeights(reader.GetMetadata());

      const char *lang = reader.GetMetadata().language;
      if (lang &&
          (strncmp(lang, "zh", 2) == 0 || strncmp(lang, "ja", 2) == 0 ||
           strncmp(lang, "ko", 2) == 0)) {
        renderer.SetFontMode(FontMode::FALLBACK_ONLY);
        DebugLogger::Log("Language: %s -> Mode: FALLBACK_ONLY", lang);
      } else {
        // The reading font draws the text; letters it lacks (Hebrew,
        // Greek, transliteration, CJK) come from the script fonts.
        renderer.SetFontMode(FontMode::SMART);
        DebugLogger::Log("Language: %s -> Mode: SMART",
                         lang ? lang : "none");
      }
      if (!hyphenator.LoadForLanguage(lang))
        DebugLogger::Log("No hyphenation patterns for '%s'",
                         lang ? lang : "");
      applyFontFamily();
      renderer.LoadFont(readerFontScale);
      renderer.SetTheme(settings.theme);
      renderer.ClearCache();
      geoDirty = true;

      if (!renderer.IsValid()) {
        DebugLogger::Log("ERROR: Fonts failed to load!");
      }

      // Resume where this book was left off (like Kindle/Apple
      // Books); brand new books open on their cover.
      const BookRecord *rec = SettingsManager::Get().FindRecord(path);
      // A book from a plugin, read further elsewhere since: go there.
      Plugin *owner = Plugins::Owner(path);
      BookPlace remote = owner ? owner->TakePlace(path) : BookPlace();
      int pch = -1;
      double pfrac = 0;
      if (!remote.Empty() && placeToChapter(remote, reader, pch, pfrac)) {
        goToFraction(pch, pfrac, reader, renderer, htmlExtractor);
        showToast(
            (std::string("Moved to your place from ") + owner->Name()).c_str());
      } else if (rec && rec->chapter >= 0) {
        goToPosition(rec->chapter, rec->word, reader, renderer,
                     htmlExtractor);
        showToast("Resumed where you left off");
      } else {
        coverRenderer.ShowCover(sdlRenderer, reader, 2000);
        input.Update(); // drop the key that skipped the cover
      }
      SettingsManager::Get().TouchBook(path);
      recordProgress(reader.GetMetadata());
    } else {
      showToast("Could not open this book");
      return false;
    }
    return true;
  };

  PluginsScreen pluginsScreen;
  Plugin *openPlugin = nullptr; // whose menu is showing (STATE_PLUGIN)
  int seenFilesSerial = -1;

  while (running) {
    frameCount++;
    input.Update();
    // What the plugins are doing: network work wants full speed, a new
    // or removed book a fresh shelf, a download its percentage.
    bool pluginsBusy = false;
    int pluginFiles = 0, downloadPct = -1;
    for (Plugin *p : Plugins::Enabled()) {
      pluginsBusy = p->Busy() || pluginsBusy;
      pluginFiles += p->FilesSerial();
      if (downloadPct < 0)
        downloadPct = p->DownloadPercent();
      // Confirm on the library screen when the place you left a book at
      // has reached the plugin (it is sent after leaving the book).
      std::string toast = p->TakeToast();
      if (!toast.empty() && currentState == STATE_LIBRARY)
        showToast(toast.c_str(), 2500); // copies the text
    }
    bool hasPlugins = !Plugins::BuiltIn().empty();

    uint32_t now = SDL_GetTicks();
    bool isIdle = (now - lastInputTicks > 2000);

    // Save the reading position once the reader has settled on a page,
    // instead of writing to the Memory Stick on every page turn.
    if (isIdle && SettingsManager::Get().ProgressDirty())
      SettingsManager::Get().FlushProgress();
    if (isIdle)
      DebugLogger::Flush(); // HOME > Quit Game skips Close()

    // --- Frame Throttling ---
    if (currentPowerMode == POWER_MODE_SAVING) {
      SDL_Delay(32); // ~30 FPS or less wakeups
    } else {
      SDL_Delay(1); // Standard yielding
    }
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_QUIT)
        running = 0;
      input.ProcessEvent(event);
      lastInputTicks = SDL_GetTicks(); // Activity detected
    }

    if (input.HasActiveInput()) {
      lastInputTicks = SDL_GetTicks(); // Continuous activity
    }

    // --- Power Management Logic ---
    // Decided after reading this frame's buttons, so the work a press
    // starts (opening a book, turning a page) never runs at the idle
    // 66 MHz.
    {
      PowerMode targetMode = POWER_MODE_BALANCED;
      bool idleNow = SDL_GetTicks() - lastInputTicks > 2000;
      // Plugins' TLS work is CPU-bound on the PSP: full speed while it
      // runs (Wi-Fi goes off and they go quiet when done).
      if (isScanning || pluginsBusy)
        targetMode = POWER_MODE_PERFORMANCE;
      else if (idleNow && layoutState.complete)
        targetMode = POWER_MODE_SAVING;
      if (targetMode != currentPowerMode) {
        SetPowerMode(targetMode);
        currentPowerMode = targetMode;
        DebugLogger::Log("PowerMode changed: %d", (int)targetMode);
      }
    }
    if (input.StartPressed()) {
      if (currentState == STATE_READER) {
        leaveReader();
      } else if (currentState == STATE_SETTINGS) {
        currentState = previousState;
        SettingsManager::Get().SaveSettings();
      }
    }

    if (input.SelectPressed()) {
      if (currentState == STATE_READER) {
        DebugLogger::Log("Input: SELECT pressed in READER -> SETTINGS");
        previousState = STATE_READER;
        currentState = STATE_SETTINGS;
        showNavMenu = false;
      } else if (currentState == STATE_SETTINGS) {
        DebugLogger::Log("Input: SELECT pressed in SETTINGS -> Return");
        currentState = previousState;
        SettingsManager::Get().SaveSettings();
      }
    }

    const ThemeColors &themeColors = renderer.GetThemeColors();

    // A plugin's download finished or a book was removed: update the
    // shelf (not while reading; the shelf catches up on the way back).
    if (!isScanning && currentState != STATE_READER) {
      if (seenFilesSerial < 0) {
        seenFilesSerial = pluginFiles;
      } else if (pluginFiles != seenFilesSerial) {
        seenFilesSerial = pluginFiles;
        library.ScanDirectory("books");
        library.ApplyProgress();
        int count = (int)library.GetBooks().size();
        if (libSelection >= count)
          libSelection = count > 0 ? count - 1 : 0;
      }
    }

    if (currentState == STATE_LIBRARY) {
      if (isScanning) {
        uint32_t splashStart = SDL_GetTicks();
        SDL_SetRenderDrawColor(sdlRenderer, 15, 15, 20, 255);
        SDL_RenderClear(sdlRenderer);
        if (drawLogo(118))
          renderer.RenderTextCentered("Loading your library...", 210,
                                      0xFF888888, TextStyle::SMALL);
        else
          renderer.RenderTextCentered("SCANNING LIBRARY...", 120, 0xFFFFFFFF,
                                      TextStyle::H2);
        SDL_RenderPresent(sdlRenderer);
        library.ScanDirectory("books");
        library.ApplyProgress();
        // Keep the splash up briefly even when the cached scan is instant.
        uint32_t shown = SDL_GetTicks() - splashStart;
        if (logoTex && shown < 900)
          SDL_Delay(900 - shown);
        isScanning = false;
        DebugLogger::Log("Library scanned. Count: %d",
                         (int)library.GetBooks().size());
        continue;
      }

      // --- LIBRARY LOGIC ---
      const auto &books = library.GetBooks();
      if (!books.empty()) {
        if (input.LeftPressed())
          libSelection = std::max(0, libSelection - 1);
        if (input.RightPressed())
          libSelection = std::min((int)books.size() - 1, libSelection + 1);
        if (input.LTriggerPressed())
          libSelection = std::max(0, libSelection - 4);
        if (input.RTriggerPressed())
          libSelection = std::min((int)books.size() - 1, libSelection + 4);
        if (libSelection >= (int)books.size())
          libSelection = (int)books.size() - 1;

        if (input.CrossPressed())
          openBook(books[libSelection].filename);
      }

      if (input.TrianglePressed() && hasPlugins) {
        currentState = STATE_PLUGINS;
        pluginsScreen.Enter();
        continue;
      }

      // --- LIBRARY RENDER ---
      for (int i = 0; i < 272; i++) {
        uint8_t r = 10 + (i * 20 / 272);
        uint8_t g = 10 + (i * 20 / 272);
        uint8_t b = 25 + (i * 30 / 272);
        SDL_SetRenderDrawColor(sdlRenderer, r, g, b, 255);
        SDL_RenderDrawLine(sdlRenderer, 0, i, 480, i);
      }

      // Bookshelf line
      SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(sdlRenderer, 255, 255, 255, 40);
      SDL_RenderDrawLine(sdlRenderer, 20, 212, 460, 212);

      // Library Status Header
      ScePspDateTime pspTime;
      sceRtcGetCurrentClockLocalTime(&pspTime);
      int battery = scePowerGetBatteryLifePercent();
      char statusBuf[64];
      snprintf(statusBuf, sizeof(statusBuf), "%02d:%02d  |  %d%%",
               pspTime.hour, pspTime.minute, battery);
      renderer.RenderText("Library", 40, 14, 0xFFFFFFFF, TextStyle::SMALL,
                          0.0f, FACE_BOLD);
      // Clock and battery on the right; book count centered above the
      // position squares (which are centered on x = 240).
      int sw = renderer.MeasureTextWidth(statusBuf, TextStyle::SMALL);
      renderer.RenderText(statusBuf, 440 - sw, 14, 0xFF888888,
                          TextStyle::SMALL);

      char countBuf[48];
      snprintf(countBuf, sizeof countBuf, "%d BOOK%s", (int)books.size(),
               books.size() == 1 ? "" : "S");
      if (downloadPct >= 0)
        snprintf(countBuf, sizeof countBuf, "DOWNLOADING %d%%", downloadPct);
      if (hasPlugins) {
        // Triangle opens the Plugins list
        int lw = renderer.MeasureTextWidth("Library", TextStyle::SMALL,
                                           FACE_BOLD);
        DrawPadButton(sdlRenderer, PAD_TRIANGLE, 40 + lw + 14, 18);
        renderer.RenderText("Plugins", 40 + lw + 30, 14, 0xFF888888,
                            TextStyle::SMALL);
      }
      int cw = renderer.MeasureTextWidth(countBuf, TextStyle::SMALL);
      renderer.RenderText(countBuf, 240 - cw / 2, 14, 0xFF888888,
                          TextStyle::SMALL);

      if (books.empty()) {
        int textY = drawLogo(112) ? 190 : 100;
        renderer.RenderTextCentered("Your shelf is empty", textY, 0xFFDDDDDD);
        renderer.RenderTextCentered(
            !Plugins::Enabled().empty()
                ? "Copy .epub files to books/, or press Triangle for plugins"
                : "Copy .epub files to the books/ folder next to EBOOT.PBP",
            textY + 30, 0xFF888888, TextStyle::SMALL);
      } else {
        int startX = 40;
        int spacing = 110;
        int scrollOffset = (libSelection > 3) ? (libSelection - 3) : 0;
        for (int i = 0; i < (int)books.size(); i++) {
          if (i >= scrollOffset && i < scrollOffset + 4) {
            library.LoadThumbnail(sdlRenderer, i);
          } else if (abs(i - libSelection) > 10) {
            library.UnloadThumbnail(i);
          }
        }

        for (int i = 0; i < 4 && (scrollOffset + i) < (int)books.size(); i++) {
          int idx = scrollOffset + i;
          const auto &book = books[idx];
          int bx = startX + i * spacing;
          int w = book.thumbW;
          int h = book.thumbH;
          if (w == 0 || h == 0) {
            w = 100;
            h = 150;
          }
          int by = 200 - h; // covers stand on the shelf

          SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
          SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 100);
          SDL_Rect shadow = {bx + 4, by + 4, w, h};
          SDL_RenderFillRect(sdlRenderer, &shadow);

          SDL_Rect dst = {bx, by, w, h};
          if (book.thumbnail) {
            SDL_RenderCopy(sdlRenderer, book.thumbnail, nullptr, &dst);
          } else {
            // Placeholder cover with the title on it
            SDL_SetRenderDrawColor(sdlRenderer, 60, 70, 80, 255);
            SDL_RenderFillRect(sdlRenderer, &dst);
            SDL_SetRenderDrawColor(sdlRenderer, 255, 255, 255, 50);
            SDL_Rect band = {bx, by + 20, w, 2};
            SDL_RenderFillRect(sdlRenderer, &band);
            std::string t =
                ellipsize(renderer, book.title.c_str(), w - 12);
            renderer.RenderText(t.c_str(), bx + 6, by + 30, 0xFFE0E0E0,
                                TextStyle::SMALL);
          }

          // Reading progress under the cover
          int barY = by + h + 4;
          if (book.hasProgress) {
            SDL_SetRenderDrawColor(sdlRenderer, 255, 255, 255, 50);
            SDL_Rect track = {bx, barY, w, 3};
            SDL_RenderFillRect(sdlRenderer, &track);
            int fw = (int)(w * std::min(100.0f, book.percent) / 100.0f);
            SDL_SetRenderDrawColor(sdlRenderer, 255, 159, 10, 255);
            SDL_Rect fill = {bx, barY, fw, 3};
            SDL_RenderFillRect(sdlRenderer, &fill);
          } else {
            int nw = renderer.MeasureTextWidth("NEW", TextStyle::SMALL,
                                               FACE_BOLD);
            SDL_SetRenderDrawColor(sdlRenderer, 0, 122, 255, 235);
            SDL_Rect tag = {bx + w - nw - 10, by + 4, nw + 8, 17};
            SDL_RenderFillRect(sdlRenderer, &tag);
            renderer.RenderText("NEW", bx + w - nw - 6, by + 4, 0xFFFFFFFF,
                                TextStyle::SMALL, 0.0f, FACE_BOLD);
          }

          // Selection Highlight
          if (idx == libSelection) {
            float pulse = (sinf(frameCount * 0.12f) + 1.0f) * 0.5f;
            SDL_SetRenderDrawColor(sdlRenderer, 255, 159, 10,
                                   150 + (int)(pulse * 105));
            for (int t = 1; t < 4; t++) {
              SDL_Rect border = {bx - t, by - t, w + 2 * t, h + 2 * t};
              SDL_RenderDrawRect(sdlRenderer, &border);
            }
          }
        }

        // Selection detail strip
        SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(sdlRenderer, 255, 255, 255, 20);
        SDL_Rect glass = {0, 218, 480, 54};
        SDL_RenderFillRect(sdlRenderer, &glass);

        const auto &sel = books[libSelection];
        char progBuf[48];
        if (sel.hasProgress) {
          if (sel.percent >= 99.95f)
            snprintf(progBuf, sizeof(progBuf), "Finished");
          else
            snprintf(progBuf, sizeof(progBuf), "%d%% read", (int)sel.percent);
        } else {
          snprintf(progBuf, sizeof(progBuf), "New");
        }
        int pw = renderer.MeasureTextWidth(progBuf, TextStyle::SMALL);
        std::string title =
            ellipsize(renderer, sel.title.c_str(), 400 - pw, TextStyle::NORMAL);
        renderer.RenderText(title.c_str(), 41, 225, 0xFF000000,
                            TextStyle::NORMAL, 0.0f, FACE_BOLD); // shadow
        renderer.RenderText(title.c_str(), 40, 224, 0xFFFFFFFF,
                            TextStyle::NORMAL, 0.0f, FACE_BOLD);
        renderer.RenderText(sel.author.c_str(), 40, 248, 0xFFAAAAAA,
                            TextStyle::SMALL);
        renderer.RenderText(progBuf, 440 - pw, 248,
                            sel.hasProgress ? 0xFF0A9FFF : 0xFFFFA000,
                            TextStyle::SMALL);

        // Position dots
        if (books.size() <= 30) {
          for (int i = 0; i < (int)books.size(); i++) {
            // Row of 5px squares 10px apart, centered on x = 240.
            int dotX = 240 - ((int)books.size() * 10 - 5) / 2 + i * 10;
            if (i == libSelection)
              SDL_SetRenderDrawColor(sdlRenderer, 255, 159, 10, 255);
            else
              SDL_SetRenderDrawColor(sdlRenderer, 150, 150, 150, 150);
            SDL_Rect dot = {dotX, 36, 5, 5};
            SDL_RenderFillRect(sdlRenderer, &dot);
          }
        }
      }

      if (toastText[0] && SDL_GetTicks() < toastUntil) {
        int tw = renderer.MeasureTextWidth(toastText, TextStyle::SMALL);
        SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 200);
        SDL_Rect bg = {(480 - tw) / 2 - 10, 112, tw + 20, 24};
        SDL_RenderFillRect(sdlRenderer, &bg);
        renderer.RenderText(toastText, (480 - tw) / 2, 115, 0xFFFFFFFF,
                            TextStyle::SMALL);
      }
    } else if (currentState == STATE_PLUGINS) {
      PluginsScreen::Action act = pluginsScreen.Update(input);
      if (act.kind == PluginsScreen::Action::BACK) {
        currentState = STATE_LIBRARY;
        continue;
      }
      if (act.kind == PluginsScreen::Action::OPEN) {
        openPlugin = act.plugin;
        logFreeMemory(openPlugin->Name());
        openPlugin->Enter();
        currentState = STATE_PLUGIN;
        continue;
      }
      pluginsScreen.Render(sdlRenderer, renderer, frameCount);
    } else if (currentState == STATE_PLUGIN && openPlugin) {
      PluginAction act = openPlugin->Update(input);
      if (act.kind == PluginAction::BACK) {
        openPlugin->Leave();
        currentState = STATE_PLUGINS;
        continue;
      }
      if (act.kind == PluginAction::OPEN && openBook(act.path)) {
        openPlugin->Leave();
        continue;
      }
      openPlugin->Render(sdlRenderer, renderer, frameCount);
      if (toastText[0] && SDL_GetTicks() < toastUntil) {
        int tw = renderer.MeasureTextWidth(toastText, TextStyle::SMALL);
        SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 200);
        SDL_Rect bg = {(480 - tw) / 2 - 10, 112, tw + 20, 24};
        SDL_RenderFillRect(sdlRenderer, &bg);
        renderer.RenderText(toastText, (480 - tw) / 2, 115, 0xFFFFFFFF,
                            TextStyle::SMALL);
      }
    } else if (currentState == STATE_READER) {
      // --- READER LOGIC ---
      const EpubMetadata &meta = reader.GetMetadata();
      // Background layout processing
      if (!layoutState.complete) {
        processLayout(reader, renderer, 500);
      }

      bool pageChanged = false;
      bool layoutChanged = false;
      bool rotatedNow = false;

      if (showNavMenu) {
        int visibleMax = isRotated ? 18 : 9;
        int count = navTab == TAB_CONTENTS ? (int)meta.spine.size()
                                           : (int)navBookmarks.size();
        if (input.LeftPressed() || input.RightPressed() ||
            input.LTriggerPressed() || input.RTriggerPressed()) {
          navTab = navTab == TAB_CONTENTS ? TAB_BOOKMARKS : TAB_CONTENTS;
          if (navTab == TAB_BOOKMARKS)
            navBookmarks = SettingsManager::Get().BookmarksFor(currentBookPath);
          menuSelection = navTab == TAB_CONTENTS ? std::max(0, currentChapter)
                                                 : 0;
          count = navTab == TAB_CONTENTS ? (int)meta.spine.size()
                                         : (int)navBookmarks.size();
          menuScroll = std::max(0, menuSelection - visibleMax / 2);
        }
        if (input.UpPressed() && menuSelection > 0)
          menuSelection--;
        if (input.DownPressed() && menuSelection < count - 1)
          menuSelection++;
        if (menuSelection < menuScroll)
          menuScroll = menuSelection;
        if (menuSelection >= menuScroll + visibleMax)
          menuScroll = menuSelection - visibleMax + 1;

        if (input.CrossPressed() && count > 0) {
          recordProgress(meta);
          if (navTab == TAB_CONTENTS) {
            if (!enterChapter(menuSelection, true, reader, renderer,
                              htmlExtractor))
              goToPosition(menuSelection, 0, reader, renderer, htmlExtractor);
          } else {
            const Bookmark &b = navBookmarks[menuSelection];
            goToPosition(b.chapter, b.word, reader, renderer, htmlExtractor);
          }
          showNavMenu = false;
          pageChanged = true;
        }
        if (input.SquarePressed() && navTab == TAB_BOOKMARKS && count > 0) {
          SettingsManager::Get().RemoveBookmark(navBookmarks[menuSelection]);
          navBookmarks = SettingsManager::Get().BookmarksFor(currentBookPath);
          menuSelection = std::min(menuSelection,
                                   std::max(0, (int)navBookmarks.size() - 1));
          showToast("Bookmark removed");
        }
        if (input.TrianglePressed() || input.CirclePressed())
          showNavMenu = false;
      } else {
        if (input.NextPage()) {
          if (currentChapter == -1) {
            enterChapter(0, true, reader, renderer, htmlExtractor);
          } else {
            ensurePageReady(reader, renderer, currentPageIdx + 1);
            if (currentPageIdx + 1 < (int)pageStarts.size()) {
              currentPageIdx++;
            } else if (currentChapter < (int)meta.spine.size() - 1) {
              if (!enterChapter(currentChapter + 1, true, reader, renderer,
                                htmlExtractor))
                showToast("End of book"); // only empty chapters remain
            } else {
              showToast("End of book");
            }
          }
          pageChanged = true;
        }
        if (input.PrevPage()) {
          if (currentChapter >= 0) {
            if (currentPageIdx > 0) {
              currentPageIdx--;
            } else if (!enterChapter(currentChapter - 1, false, reader,
                                     renderer, htmlExtractor)) {
              currentChapter = -1; // title page
            }
          }
          pageChanged = true;
        }
        if (input.CirclePressed()) {
          isRotated = !isRotated;
          layoutChanged = true;
          rotatedNow = true;
        }
        if (input.TrianglePressed()) {
          showNavMenu = true;
          navTab = TAB_CONTENTS;
          int visibleMax = isRotated ? 18 : 9;
          menuSelection = (currentChapter < 0) ? 0 : currentChapter;
          menuScroll = std::max(0, menuSelection - visibleMax / 2);
          navBookmarks = SettingsManager::Get().BookmarksFor(currentBookPath);
        }
        if (input.SquarePressed() && currentChapter >= 0 && totalLines > 0) {
          int ws = currentPageStartWord();
          int we = std::max(ws + 1, currentPageEndWord());
          int idx = SettingsManager::Get().FindBookmark(
              currentBookPath, currentChapter, ws, we);
          if (idx >= 0) {
            SettingsManager::Get().RemoveBookmarkAt(idx);
            showToast("Bookmark removed");
          } else {
            Bookmark b;
            b.path = currentBookPath;
            b.chapter = currentChapter;
            b.word = ws;
            b.percent = bookPercent(meta);
            for (int i = ws; i < we && b.snippet.size() < 48; i++) {
              if (isNewlineWord(i)) {
                if (!b.snippet.empty())
                  break;
                continue;
              }
              if (!b.snippet.empty() && !(wordFlags[i] & WF_NOSPACE))
                b.snippet += ' ';
              b.snippet += words[i];
            }
            for (char &c : b.snippet)
              if (c == '\t' || c == '\n' || c == '\r')
                c = ' ';
            SettingsManager::Get().AddBookmark(b);
            showToast("Page bookmarked");
          }
        }

        if (input.UpPressed()) {
          readerFontScale = std::min(3.0f, readerFontScale + 0.1f);
          layoutChanged = true;
        }
        if (input.DownPressed()) {
          readerFontScale = std::max(0.6f, readerFontScale - 0.1f);
          layoutChanged = true;
        }
      } // End if(!showNavMenu)

      if (layoutChanged) {
        settings.fontScale = readerFontScale;
        renderer.LoadFont(readerFontScale);
        renderer.ClearCache();
        geoDirty = true;
        reflowLayout();
        resolveTarget(reader, renderer);
        ensurePageReady(reader, renderer, currentPageIdx);
        char buf[48];
        snprintf(buf, sizeof(buf), "Text size %d%%",
                 (int)(readerFontScale * 100 + 0.5f));
        if (!rotatedNow)
          showToast(buf);
        pageChanged = true;
      }
      if (pageChanged)
        recordProgress(meta);

      // --- READER RENDER ---
      // Idle and nothing animating: repaint about once a second (clock)
      // instead of every frame, which saves a lot of battery.
      bool toastActive = toastText[0] && SDL_GetTicks() < toastUntil + 100;
      isIdle = SDL_GetTicks() - lastInputTicks > 2000;
      if (isIdle && layoutState.complete && !showNavMenu && !toastActive &&
          SDL_GetTicks() - lastRenderTicks < 1000) {
        sceDisplayWaitVblankStart();
        continue;
      }

      if (geoDirty)
        computeGeometry(renderer);
      const ThemeColors &tc = themeColors;
      int PW = pageWidth(), PH = pageHeight();
      SDL_SetRenderDrawColor(sdlRenderer, (tc.background >> 0) & 0xFF,
                             (tc.background >> 8) & 0xFF,
                             (tc.background >> 16) & 0xFF, 255);
      SDL_RenderClear(sdlRenderer);

      if (currentChapter == -1) {
        // Title page
        int titleW = renderer.MeasureTextWidth(meta.title, TextStyle::TITLE,
                                               FACE_BOLD);
        int y = PH / 2 - 50;
        if (titleW > PW - 40) {
          std::string t1 = meta.title;
          std::string t2 = "";
          size_t mid = t1.length() / 2;
          size_t split = t1.find(' ', mid);
          if (split == std::string::npos)
            split = t1.find_last_of(' ', mid);
          if (split != std::string::npos) {
            t2 = t1.substr(split + 1);
            t1 = t1.substr(0, split);
          }
          textCenteredL(renderer, t1.c_str(), y - 20, tc.heading,
                        TextStyle::TITLE, FACE_BOLD);
          if (!t2.empty())
            textCenteredL(renderer, t2.c_str(), y + 22, tc.heading,
                          TextStyle::TITLE, FACE_BOLD);
          y += 30;
        } else {
          textCenteredL(renderer, meta.title, y, tc.heading, TextStyle::TITLE,
                        FACE_BOLD);
        }
        fillRectL(PW / 2 - 30, y + 58, 60, 2, tc.dimmed);
        textCenteredL(renderer, meta.author, y + 72, tc.text, TextStyle::H3,
                      FACE_ITALIC);
        textCenteredL(renderer, "Press \xE2\x86\x92 or R to start reading",
                      PH - 30, tc.dimmed);
      } else {
        // Header: chapter title
        const char *headerTitle = meta.spine[currentChapter].title;
        std::string ht = ellipsize(renderer, headerTitle,
                                   PW - 2 * geo.marginX -
                                       (settings.showStatus ? 110 : 30));
        textCenteredL(renderer, ht.c_str(), 7, tc.dimmed);

        // Page body
        if (currentPageIdx < (int)pageStarts.size()) {
          int start = pageStarts[currentPageIdx];
          int end = pageEndLine(currentPageIdx);
          int y = geo.textTop;
          for (int li = start; li < end; li++) {
            const LineInfo &L = chapterLines[li];
            bool first = li == start;
            if (!first)
              y += L.spaceBefore;
            if (L.isBlank) {
              if (!first)
                y += L.height;
              continue;
            }
            if (y + L.height > geo.textBottom + L.height / 2)
              break; // still being laid out
            drawLine(renderer, L, y, tc);
            y += L.height;
          }

          // Bookmark ribbon
          int ws = currentPageStartWord();
          int we = std::max(ws + 1, currentPageEndWord());
          if (SettingsManager::Get().FindBookmark(
                  currentBookPath, currentChapter, ws, we) >= 0)
            drawBookmarkRibbon(PW - geo.marginX + 2, 0, tc);
        }

        // Footer: pages left in chapter + whole-book percentage
        if (settings.showProgress) {
          char left[64];
          int pages = (int)pageStarts.size();
          if (layoutState.complete) {
            int remaining = pages - 1 - currentPageIdx;
            if (remaining <= 0)
              snprintf(left, sizeof(left), "Last page in chapter");
            else
              snprintf(left, sizeof(left), "%d page%s left in chapter",
                       remaining, remaining == 1 ? "" : "s");
          } else {
            snprintf(left, sizeof(left), "Page %d", currentPageIdx + 1);
          }
          float pct = bookPercent(meta);
          char right[16];
          snprintf(right, sizeof(right), "%d%%", (int)pct);
          int fy = PH - 22;
          textL(renderer, left, geo.marginX, fy, tc.dimmed);
          int rw = renderer.MeasureTextWidth(right, TextStyle::SMALL);
          textL(renderer, right, PW - geo.marginX - rw, fy, tc.dimmed);
          // progress bar
          int barW = PW - 2 * geo.marginX;
          fillRectL(geo.marginX, PH - 4, barW, 2, tc.dimmed, 70);
          fillRectL(geo.marginX, PH - 4, (int)(barW * pct / 100.0f), 2,
                    tc.selection);
        }
      }

      if (settings.showStatus) {
        ScePspDateTime pspTime;
        sceRtcGetCurrentClockLocalTime(&pspTime);
        int battery = scePowerGetBatteryLifePercent();
        char statusBuf[64];
        snprintf(statusBuf, sizeof(statusBuf), "%02d:%02d  %d%%",
                 pspTime.hour, pspTime.minute, battery);
        int sw = renderer.MeasureTextWidth(statusBuf, TextStyle::SMALL);
        textL(renderer, statusBuf, PW - geo.marginX - sw, 7, tc.dimmed);
      }

      if (showNavMenu) {
        fillRectL(0, 0, PW, PH, tc.background);
        // Tabs
        const char *tabs[2] = {"Contents", "Bookmarks"};
        int tx = geo.marginX;
        for (int t = 0; t < 2; t++) {
          int tw = renderer.MeasureTextWidth(tabs[t], TextStyle::SMALL,
                                             FACE_BOLD);
          uint32_t col = t == navTab ? tc.heading : tc.dimmed;
          textL(renderer, tabs[t], tx, 8, col, TextStyle::SMALL, FACE_BOLD);
          if (t == navTab)
            fillRectL(tx, 27, tw, 2, tc.selection);
          tx += tw + 24;
        }
        fillRectL(geo.marginX, 30, PW - 2 * geo.marginX, 1, tc.dimmed, 80);

        int rowH = 22;
        int listY = 38;
        int visibleMax = isRotated ? 18 : 9;
        int listW = PW - 2 * geo.marginX;
        int count = navTab == TAB_CONTENTS ? (int)meta.spine.size()
                                           : (int)navBookmarks.size();
        if (count == 0) {
          textCenteredL(renderer,
                        navTab == TAB_CONTENTS
                            ? "No chapters"
                            : "No bookmarks yet \xE2\x80\x94 press \xE2\x96\xA1 "
                              "while reading",
                        listY + 40, tc.dimmed);
        }
        for (int i = 0; i < visibleMax && menuScroll + i < count; i++) {
          int idx = menuScroll + i;
          int ry = listY + i * rowH;
          bool sel = idx == menuSelection;
          if (sel)
            fillRectL(geo.marginX - 6, ry - 2, listW + 12, rowH,
                      tc.selection, 50);
          char right[24];
          std::string label;
          bool current = false;
          if (navTab == TAB_CONTENTS) {
            label = meta.spine[idx].title;
            snprintf(right, sizeof(right), "%d%%",
                     (int)chapterStartPercent(idx));
            current = idx == currentChapter;
          } else {
            const Bookmark &b = navBookmarks[idx];
            label = std::string(b.chapter < (int)meta.spine.size()
                                    ? meta.spine[b.chapter].title
                                    : "") +
                    " \xE2\x80\x94 " + b.snippet;
            snprintf(right, sizeof(right), "%d%%", (int)b.percent);
          }
          int rw = renderer.MeasureTextWidth(right, TextStyle::SMALL);
          int lx = geo.marginX + (current ? 12 : 0);
          std::string fit = ellipsize(renderer, label.c_str(),
                                      listW - rw - 16 - (current ? 12 : 0));
          if (current)
            fillRectL(geo.marginX + 1, ry + 7, 6, 6, tc.selection);
          textL(renderer, fit.c_str(), lx, ry, sel ? tc.heading : tc.text,
                TextStyle::SMALL, sel ? FACE_BOLD : FACE_REGULAR);
          textL(renderer, right, geo.marginX + listW - rw, ry, tc.dimmed);
        }
        const char *hint =
            navTab == TAB_CONTENTS
                ? "\xC3\x97 Go   \xE2\x97\x80\xE2\x96\xB6 Bookmarks   "
                  "\xE2\x96\xB3 Close"
                : "\xC3\x97 Go   \xE2\x96\xA1 Delete   "
                  "\xE2\x97\x80\xE2\x96\xB6 Contents   \xE2\x96\xB3 Close";
        textCenteredL(renderer, hint, PH - 22, tc.dimmed);
      }

      if (toastText[0] && SDL_GetTicks() < toastUntil) {
        int tw = renderer.MeasureTextWidth(toastText, TextStyle::SMALL);
        int bx = (PW - tw) / 2 - 12;
        int by = PH - 58;
        fillRectL(bx, by, tw + 24, 24, 0xFF202020, 220);
        textL(renderer, toastText, bx + 12, by + 3, 0xFFFFFFFF);
      }
    } else if (currentState == STATE_SETTINGS) {
      // --- SETTINGS LOGIC ---
      const int kItems = 11;
      if (input.UpPressed())
        settingsSelection = (settingsSelection + kItems - 1) % kItems;
      if (input.DownPressed())
        settingsSelection = (settingsSelection + 1) % kItems;

      bool left = input.LeftPressed();
      bool right = input.RightPressed();
      bool cross = input.CrossPressed();
      if (left || right || cross) {
        int dir = left ? -1 : 1;
        AppSettings &s = SettingsManager::Get().GetSettings();
        bool reflow = false;
        switch (settingsSelection) {
        case 0: // Theme
          s.theme = (Theme)(((int)s.theme + dir + kThemeCount) % kThemeCount);
          renderer.SetTheme(s.theme);
          break;
        case 1: // Font family: Serif, Sans, then each custom family
        {
          int n = 2 + (int)customFonts.size();
          int cur = (int)s.fontFamily;
          if (s.fontFamily == FontFamily::CUSTOM) {
            int idx = findCustomFont(s.customFont);
            cur = idx < 0 ? 0 : 2 + idx;
          }
          int next = (cur + dir + n) % n;
          if (next < 2) {
            s.fontFamily = (FontFamily)next;
          } else {
            s.fontFamily = FontFamily::CUSTOM;
            snprintf(s.customFont, sizeof(s.customFont), "%s",
                     customFonts[next - 2].name.c_str());
          }
          applyFontFamily();
          reflow = true;
          break;
        }
        case 2: // Font Size
        {
          float f = s.fontScale + (0.1f * dir);
          if (f > 3.0f)
            f = 3.0f;
          if (f < 0.6f)
            f = 0.6f;
          s.fontScale = f;
          readerFontScale = f;
          renderer.LoadFont(readerFontScale);
          reflow = true;
        } break;
        case 3: // Margins
          s.margin = (MarginPreset)(((int)s.margin + dir + 3) % 3);
          applyMarginSetting();
          reflow = true;
          break;
        case 4: // Spacing
          s.spacing = (SpacingPreset)(((int)s.spacing + dir + 3) % 3);
          reflow = true;
          break;
        case 5: // Justify
          s.justify = !s.justify;
          reflow = true;
          break;
        case 6: // Hyphenation
          s.hyphenate = !s.hyphenate;
          reflow = true;
          break;
        case 7: // Paragraph style
          s.paragraphStyle = s.paragraphStyle == ParagraphStyle::INDENT
                                 ? ParagraphStyle::SPACED
                                 : ParagraphStyle::INDENT;
          reflow = true;
          break;
        case 8: // Progress footer
          s.showProgress = !s.showProgress;
          reflow = true;
          break;
        case 9: // Clock & battery
          s.showStatus = !s.showStatus;
          break;
        case 10: // Back to Library
          if (cross || right) {
            SettingsManager::Get().SaveSettings();
            if (previousState == STATE_READER)
              leaveReader();
            else
              currentState = STATE_LIBRARY;
          }
          break;
        }
        if (reflow && previousState == STATE_READER) {
          renderer.ClearCache();
          geoDirty = true;
          reflowLayout();
          resolveTarget(reader, renderer);
          ensurePageReady(reader, renderer, currentPageIdx);
        }
      }

      // --- SETTINGS RENDER ---
      const ThemeColors &tc = renderer.GetThemeColors();
      SDL_SetRenderDrawColor(sdlRenderer, (tc.background >> 0) & 0xFF,
                             (tc.background >> 8) & 0xFF,
                             (tc.background >> 16) & 0xFF, 255);
      SDL_RenderClear(sdlRenderer);
      bool wasRotated = isRotated;
      isRotated = false; // settings are always drawn in landscape

      renderer.RenderText("Reading Settings", 40, 8, tc.heading,
                          TextStyle::SMALL, 0.0f, FACE_BOLD);
      fillRectL(40, 28, 400, 1, tc.dimmed, 80);

      AppSettings &s = SettingsManager::Get().GetSettings();
      static const char *themeNames[] = {"Night", "Sepia", "Light", "Gray"};
      static const char *marginNames[] = {"Narrow", "Normal", "Wide"};
      static const char *spacingNames[] = {"Tight", "Normal", "Loose"};
      const char *options[kItems] = {
          "Theme",        "Font",        "Text Size",  "Margins",
          "Line Spacing", "Justify",     "Hyphenation", "Paragraphs",
          "Progress Footer", "Clock & Battery", "Back to Library"};
      char valBuf[64];
      for (int i = 0; i < kItems; i++) {
        int ry = 33 + i * 19;
        bool sel = i == settingsSelection;
        if (sel)
          fillRectL(34, ry - 1, 412, 19, tc.selection, 50);
        renderer.RenderText(options[i], 44, ry, sel ? tc.heading : tc.text,
                            TextStyle::SMALL, 0.0f,
                            sel ? FACE_BOLD : FACE_REGULAR);
        valBuf[0] = '\0';
        switch (i) {
        case 0:
          snprintf(valBuf, 64, "%s", themeNames[(int)s.theme]);
          break;
        case 1:
          if (s.fontFamily == FontFamily::CUSTOM) {
            // Long names would run into the label: keep ~24 characters.
            std::string name = s.customFont;
            if (name.size() > 24)
              name = name.substr(0, 22) + "...";
            snprintf(valBuf, 64, "%s", name.c_str());
          } else {
            snprintf(valBuf, 64, "%s",
                     s.fontFamily == FontFamily::SERIF ? "Serif (PT Serif)"
                                                       : "Sans (Inter)");
          }
          break;
        case 2:
          snprintf(valBuf, 64, "%d%%", (int)(s.fontScale * 100 + 0.5f));
          break;
        case 3:
          snprintf(valBuf, 64, "%s", marginNames[(int)s.margin]);
          break;
        case 4:
          snprintf(valBuf, 64, "%s", spacingNames[(int)s.spacing]);
          break;
        case 5:
          snprintf(valBuf, 64, "%s", s.justify ? "On" : "Off");
          break;
        case 6:
          if (!s.hyphenate)
            snprintf(valBuf, 64, "Off");
          else if (previousState == STATE_READER && !hyphenator.IsLoaded())
            snprintf(valBuf, 64, "On (n/a for this language)");
          else
            snprintf(valBuf, 64, "On");
          break;
        case 7:
          snprintf(valBuf, 64, "%s",
                   s.paragraphStyle == ParagraphStyle::INDENT ? "Indented"
                                                              : "Spaced");
          break;
        case 8:
          snprintf(valBuf, 64, "%s", s.showProgress ? "On" : "Off");
          break;
        case 9:
          snprintf(valBuf, 64, "%s", s.showStatus ? "On" : "Off");
          break;
        }
        if (valBuf[0]) {
          char full[80];
          snprintf(full, sizeof(full), "\xE2\x97\x80  %s  \xE2\x96\xB6",
                   valBuf);
          int vw = renderer.MeasureTextWidth(full, TextStyle::SMALL);
          renderer.RenderText(full, 436 - vw, ry, sel ? tc.selection : tc.dimmed,
                              TextStyle::SMALL);
        }
      }

      renderer.RenderTextCentered(
          "\xE2\x96\xB2\xE2\x96\xBC Choose    \xE2\x97\x80\xE2\x96\xB6 Change"
          "    SELECT Back to book",
          252, tc.dimmed, TextStyle::SMALL);
      isRotated = wasRotated;
    }

    // --- COMMON PER-FRAME OUTPUT ---
    SDL_RenderPresent(sdlRenderer);
    lastRenderTicks = SDL_GetTicks();
    sceDisplayWaitVblankStart();
    SDL_Delay(1);

  } // End while(running)

  DebugLogger::Log("App exiting, shutting down systems...");
  DebugLogger::Flush();
  // Quitting from inside a book a plugin brought in: send its place
  // first, as leaving the book would (with the Wi-Fi switch on).
  bool inBook = currentState == STATE_READER ||
                (currentState == STATE_SETTINGS &&
                 previousState == STATE_READER);
  Plugin *quitOwner = inBook ? Plugins::Owner(currentBookPath) : nullptr;
  if (quitOwner) {
    BookPlace place = currentPlace(reader);
    if (!place.Empty()) {
      quitOwner->SavePlace(currentBookPath, place);
#ifndef PSPREADER_LITE
      if (quitOwner->HasPlacesToSend() && sceWlanGetSwitchState() != 0) {
        char saving[64];
        snprintf(saving, sizeof saving, "Saving your place to %s...",
                 quitOwner->Name());
        SDL_SetRenderDrawColor(sdlRenderer, 15, 15, 20, 255);
        SDL_RenderClear(sdlRenderer);
        renderer.LoadFont(1.0f);
        renderer.RenderTextCentered(saving, 128, 0xFFFFFFFF,
                                    TextStyle::SMALL);
        SDL_RenderPresent(sdlRenderer);
        SDL_Delay(100); // let the worker pick up the request
        quitOwner->FinishSending(15000);
      }
#endif
    }
  }
  if (currentState != STATE_LIBRARY)
    recordProgress(reader.GetMetadata());
  SettingsManager::Get().Save();
  renderer.Shutdown();
  reader.Close();
  if (joy)
    SDL_JoystickClose(joy);
  if (logoTex)
    SDL_DestroyTexture(logoTex);
  // Each step is logged and flushed, so a hang shows where it was.
  bool workerStopped = Plugins::Stop(5000);
  SDL_Quit();
  DebugLogger::Log("Exit: SDL closed");
  DebugLogger::Flush();
  // Taking the network down under a worker that is still in a request
  // can hang; the system's exit cleans up after it instead.
  if (workerStopped)
    Net::Shutdown();
  DebugLogger::Log("Exit: network closed");
  DebugLogger::Close();
  sceKernelExitGame();
  return 0;
}
