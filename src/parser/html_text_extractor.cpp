#include "html_text_extractor.h"
#include "debug_logger.h"
#include <cctype>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <strings.h>

namespace {
  // 's' points just after "</".
  // Returns `true` if the tag name equals `name` (case-insensitive)
  // and ends at '>', '/', whitespace or end of string.
  bool ClosingTagIs(const char *s, const char *name) {
    size_t n = strlen(name);
    if (strlen(s) < n)
      return false; // never let strncasecmp read past the terminator
    if (strncasecmp(s, name, n) != 0)
      return false;
    char e = s[n];
    return e == '>' || e == '/' || e == '\0' || isspace((unsigned char)e);
  }

  bool IsHeading(const char *name) {
    return name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && name[2] == '\0';
  }

  bool IsBlockTag(const char *name) {
    static const char *kBlock[] = {
        "p",       "div",     "li",     "ul",       "ol",     "dl",
        "dt",      "dd",      "tr",     "td",       "th",     "table",
        "thead",   "tbody",   "tfoot",  "caption",  "option", "section",
        "article", "aside",   "header", "footer",   "nav",    "blockquote",
        "pre",     "hr",      "hgroup", "figure",   "figcaption",
        "address", "body"
    };

    for (const char *b : kBlock)
      if (strcmp(name, b) == 0)
        return true;

    return false;
  }

  // Scans forward for the '>' that really ends a markup construct,
  // skipping quoted attribute values (which may contain '>').
  // Returns nullptr if the string ends first. When not null,
  // *sawGtInQuote reports whether a '>' was passed inside an open
  // quote on the way. That is only pattern evidence: the parser cannot
  // distinguish an intentional '>' in a value (title="a > b") from a
  // forgotten closing quote, so the call site logs the pattern without
  // claiming which one happened.
  const char *FindEndGt(const char *q, bool *sawGtInQuote = nullptr) {
    char quote = 0; // when quote == 0 we are outside of quotes
    while (*q) {
      if (quote) {
        if (*q == quote)
          quote = 0;
        else if (*q == '>' && sawGtInQuote)
          *sawGtInQuote = true;
      } else if (*q == '"' || *q == '\'') {
        quote = *q;
      } else if (*q == '>') {
        return q;
      }
      q++;
    }
    return nullptr;
  }


  // --- Character references ------------------------------------------

  struct EntityDef {
    const char *name;
    uint32_t cp;
  };

  // The named references that actually show up in EPUB prose. Anything
  // else is left as literal text (better than silently dropping it).
  const EntityDef kEntities[] = {
      {"amp", '&'},       {"lt", '<'},          {"gt", '>'},
      {"quot", '"'},      {"apos", '\''},       {"nbsp", 0xA0},
      {"shy", 0xAD},      {"mdash", 0x2014},    {"ndash", 0x2013},
      {"hellip", 0x2026}, {"lsquo", 0x2018},    {"rsquo", 0x2019},
      {"ldquo", 0x201C},  {"rdquo", 0x201D},    {"sbquo", 0x201A},
      {"bdquo", 0x201E},  {"laquo", 0xAB},      {"raquo", 0xBB},
      {"lsaquo", 0x2039}, {"rsaquo", 0x203A},   {"copy", 0xA9},
      {"reg", 0xAE},      {"trade", 0x2122},    {"deg", 0xB0},
      {"middot", 0xB7},   {"bull", 0x2022},     {"times", 0xD7},
      {"divide", 0xF7},   {"ensp", ' '},        {"emsp", ' '},
      {"thinsp", ' '},    {"zwnj", 0x200C},     {"zwj", 0x200D},
      {"sect", 0xA7},     {"para", 0xB6},       {"dagger", 0x2020},
      {"Dagger", 0x2021}, {"prime", 0x2032},    {"Prime", 0x2033},
      {"frac12", 0xBD},   {"frac14", 0xBC},     {"frac34", 0xBE},
      {"pound", 0xA3},    {"euro", 0x20AC},     {"yen", 0xA5},
      {"cent", 0xA2},     {"iexcl", 0xA1},      {"iquest", 0xBF},
      {"szlig", 0xDF},    {"aelig", 0xE6},      {"AElig", 0xC6},
      {"oelig", 0x153},   {"OElig", 0x152},     {"oslash", 0xF8},
      {"Oslash", 0xD8},   {"aring", 0xE5},      {"Aring", 0xC5},
      {"ccedil", 0xE7},   {"Ccedil", 0xC7},     {"ntilde", 0xF1},
      {"Ntilde", 0xD1},   {"eth", 0xF0},        {"thorn", 0xFE},
      {"minus", 0x2212},  {"plusmn", 0xB1},     {"ordf", 0xAA},
      {"ordm", 0xBA},     {"sup1", 0xB9},       {"sup2", 0xB2},
      {"sup3", 0xB3},     {"micro", 0xB5},      {"not", 0xAC},
  };

  // Accented vowels: &[aeiouyAEIOUY](acute|grave|circ|uml|tilde);
  uint32_t DecodeAccent(const char *name, size_t n) {
    if (n < 4)
      return 0;
    char base = name[0];
    const char *suffix = name + 1;
    size_t sl = n - 1;
    static const char *kBases = "aeiouyAEIOUY";
    const char *bp = strchr(kBases, base);
    if (!bp || base == '\0')
      return 0;
    // Latin-1 code points per base for acute, grave, circ, uml, tilde.
    // 0 = not in Latin-1.
    static const uint32_t kTable[12][5] = {
        {0xE1, 0xE0, 0xE2, 0xE4, 0xE3}, // a
        {0xE9, 0xE8, 0xEA, 0xEB, 0},    // e
        {0xED, 0xEC, 0xEE, 0xEF, 0x129}, // i
        {0xF3, 0xF2, 0xF4, 0xF6, 0xF5}, // o
        {0xFA, 0xF9, 0xFB, 0xFC, 0x169}, // u
        {0xFD, 0, 0x177, 0xFF, 0},      // y
        {0xC1, 0xC0, 0xC2, 0xC4, 0xC3}, // A
        {0xC9, 0xC8, 0xCA, 0xCB, 0},    // E
        {0xCD, 0xCC, 0xCE, 0xCF, 0x128}, // I
        {0xD3, 0xD2, 0xD4, 0xD6, 0xD5}, // O
        {0xDA, 0xD9, 0xDB, 0xDC, 0x168}, // U
        {0xDD, 0, 0x176, 0x178, 0},     // Y
    };
    static const char *kSuffix[5] = {"acute", "grave", "circ", "uml",
                                     "tilde"};
    for (int k = 0; k < 5; k++) {
      if (strlen(kSuffix[k]) == sl && strncmp(suffix, kSuffix[k], sl) == 0)
        return kTable[bp - kBases][k];
    }
    return 0;
  }

  // s points at '&'. On success returns the code point and stores the
  // length of the whole reference (including '&' and ';') in *len.
  // Returns 0 when s is not a recognised reference.
  uint32_t DecodeEntity(const char *s, int *len) {
    const char *semi = nullptr;
    for (int k = 1; k < 12 && s[k]; k++) {
      if (s[k] == ';') {
        semi = s + k;
        break;
      }
      if (!isalnum((unsigned char)s[k]) && s[k] != '#')
        return 0;
    }
    if (!semi || semi == s + 1)
      return 0;
    const char *name = s + 1;
    size_t n = (size_t)(semi - name);
    uint32_t cp = 0;
    if (name[0] == '#') {
      bool hex = n > 1 && (name[1] == 'x' || name[1] == 'X');
      const char *d = name + (hex ? 2 : 1);
      if (d >= semi)
        return 0;
      for (; d < semi; d++) {
        int v;
        if (*d >= '0' && *d <= '9')
          v = *d - '0';
        else if (hex && *d >= 'a' && *d <= 'f')
          v = *d - 'a' + 10;
        else if (hex && *d >= 'A' && *d <= 'F')
          v = *d - 'A' + 10;
        else
          return 0;
        cp = cp * (hex ? 16 : 10) + v;
        if (cp > 0x10FFFF)
          return 0;
      }
    } else {
      for (const EntityDef &e : kEntities) {
        if (strlen(e.name) == n && strncmp(name, e.name, n) == 0) {
          cp = e.cp;
          break;
        }
      }
      if (!cp)
        cp = DecodeAccent(name, n);
    }
    if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF))
      return 0;
    *len = (int)(semi - s) + 1;
    return cp;
  }

  int EncodeUtf8(uint32_t cp, char *out) {
    if (cp < 0x80) {
      out[0] = (char)cp;
      return 1;
    }
    if (cp < 0x800) {
      out[0] = (char)(0xC0 | (cp >> 6));
      out[1] = (char)(0x80 | (cp & 0x3F));
      return 2;
    }
    if (cp < 0x10000) {
      out[0] = (char)(0xE0 | (cp >> 12));
      out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
      out[2] = (char)(0x80 | (cp & 0x3F));
      return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
  }

  // Scripts written without spaces: each character is its own
  // breakable "word" (CJK radicals onward, U+2E80+, excluding the BOM).
  bool IsCJK(uint32_t cp) { return cp >= 0x2E80 && cp != 0xFEFF; }

  // --- Attributes ----------------------------------------------------

  // Looks up attribute `name` in the tag text [p, end). Copies its value
  // lower-cased into out. Returns false when absent.
  bool GetAttr(const char *p, const char *end, const char *name, char *out,
               int outSize) {
    size_t nlen = strlen(name);
    while (p < end) {
      while (p < end && (isspace((unsigned char)*p) || *p == '/'))
        p++;
      const char *an = p;
      while (p < end && *p != '=' && !isspace((unsigned char)*p) && *p != '/')
        p++;
      size_t alen = (size_t)(p - an);
      while (p < end && isspace((unsigned char)*p))
        p++;
      const char *val = p, *valEnd = p;
      if (p < end && *p == '=') {
        p++;
        while (p < end && isspace((unsigned char)*p))
          p++;
        if (p < end && (*p == '"' || *p == '\'')) {
          char qc = *p++;
          val = p;
          while (p < end && *p != qc)
            p++;
          valEnd = p;
          if (p < end)
            p++;
        } else {
          val = p;
          while (p < end && !isspace((unsigned char)*p))
            p++;
          valEnd = p;
        }
      } else if (alen == 0) {
        p++; // stray character: make progress
        continue;
      }
      if (alen == nlen && strncasecmp(an, name, nlen) == 0) {
        int k = 0;
        for (const char *v = val; v < valEnd && k < outSize - 1; v++)
          out[k++] = (char)tolower((unsigned char)*v);
        out[k] = '\0';
        return true;
      }
    }
    return false;
  }

  // Formatting hints from style="", class="" and align="" attributes.
  uint16_t FlagsFromAttrs(const char *p, const char *end) {
    uint16_t f = 0;
    char val[160];
    if (GetAttr(p, end, "style", val, sizeof(val))) {
      // Squeeze out whitespace so "font-style : italic" matches.
      char sq[160];
      int k = 0;
      for (char *c = val; *c; c++)
        if (!isspace((unsigned char)*c))
          sq[k++] = *c;
      sq[k] = '\0';
      if (strstr(sq, "font-style:italic") || strstr(sq, "font-style:oblique"))
        f |= WF_ITALIC;
      if (strstr(sq, "font-weight:bold") || strstr(sq, "font-weight:600") ||
          strstr(sq, "font-weight:700") || strstr(sq, "font-weight:800") ||
          strstr(sq, "font-weight:900"))
        f |= WF_BOLD;
      if (strstr(sq, "underline"))
        f |= WF_UNDERLINE;
      if (strstr(sq, "line-through"))
        f |= WF_STRIKE;
      if (strstr(sq, "text-align:center"))
        f |= WF_CENTER;
    }
    if (GetAttr(p, end, "class", val, sizeof(val))) {
      if (strstr(val, "italic") || strstr(val, "emphasis"))
        f |= WF_ITALIC;
      if (strstr(val, "bold") || strstr(val, "strong"))
        f |= WF_BOLD;
      if (strstr(val, "underline"))
        f |= WF_UNDERLINE;
      if (strstr(val, "center") || strstr(val, "centre"))
        f |= WF_CENTER;
    }
    if (GetAttr(p, end, "align", val, sizeof(val)) &&
        strcmp(val, "center") == 0)
      f |= WF_CENTER;
    return f;
  }

  // Inline elements that may carry formatting. Returns false for tags
  // that are not inline formatting containers.
  bool InlineTagFlags(const char *name, uint16_t *f) {
    static const struct {
      const char *name;
      uint16_t flags;
    } kInline[] = {
        {"i", WF_ITALIC},   {"em", WF_ITALIC},     {"cite", WF_ITALIC},
        {"var", WF_ITALIC}, {"dfn", WF_ITALIC},    {"b", WF_BOLD},
        {"strong", WF_BOLD}, {"u", WF_UNDERLINE},  {"ins", WF_UNDERLINE},
        {"s", WF_STRIKE},   {"strike", WF_STRIKE}, {"del", WF_STRIKE},
        {"span", 0},        {"a", 0},              {"small", 0},
        {"big", 0},         {"sup", 0},            {"sub", 0},
        {"font", 0},        {"abbr", 0},           {"code", 0},
        {"tt", 0},          {"kbd", 0},            {"samp", 0},
        {"q", 0},           {"mark", 0},           {"label", 0},
    };
    for (const auto &e : kInline) {
      if (strcmp(name, e.name) == 0) {
        *f = e.flags;
        return true;
      }
    }
    return false;
  }

  struct StackEntry {
    char name[16];
    uint16_t flags;
  };

  const int kStackMax = 32;

} // namespace

HtmlTextExtractor::HtmlTextExtractor() {}

HtmlTextExtractor::~HtmlTextExtractor() {}

bool HtmlTextExtractor::IsWhitespace(char c) {
  return (c == ' ' || c == '\t' || c == '\n' || c == '\r');
}

int HtmlTextExtractor::ExtractWords(const char *html, char **words,
                                    TextStyle *styles, int *wordLens,
                                    int maxWords, char *wordBuffer,
                                    int bufferSize, uint16_t *flags) {
  if (!html || !words || !styles || !wordLens || maxWords == 0 || !wordBuffer ||
      bufferSize == 0)
    return 0;

  int wordCount = 0;
  int bufferPos = 0;
  TextStyle currentStyle = TextStyle::NORMAL;

  // When non-null we are inside <script>/<style>/<title>: everything is
  // ignored until the matching closing tag.
  const char *skipElem = nullptr;

  char currentWord[256];
  int currentWordLen = 0;

  // Formatting state. Inline and block elements each keep a small stack
  // so nested/overlapping markup unwinds to the right flags.
  StackEntry inl[kStackMax];
  int inlN = 0;
  StackEntry blk[kStackMax];
  int blkN = 0;
  uint16_t curFlags = 0;

  struct ListCtx {
    bool ordered;
    int counter;
  } lists[8];
  int listN = 0;

  bool sepSeen = true;     // whitespace/separator since the last word
  bool prevWasCJK = false; // last committed word was a CJK character
  bool paraPending = false;

  auto recomputeFlags = [&]() {
    uint16_t f = 0;
    for (int k = 0; k < inlN; k++)
      f |= inl[k].flags;
    for (int k = 0; k < blkN; k++)
      f |= blk[k].flags;
    curFlags = f;
  };

  auto commitWord = [&](bool cjk) {
    if (currentWordLen > 0 && wordCount < maxWords) {
      currentWord[currentWordLen] = '\0';
      if (bufferPos + currentWordLen + 1 < bufferSize) {
        uint16_t f = curFlags;
        bool prevIsText = wordCount > 0 && words[wordCount - 1] &&
                          words[wordCount - 1][0] != '\n';
        if (!sepSeen && prevIsText) {
          // Touching the previous word. Between two Latin fragments this
          // is a style split inside one visual word ("<i>word</i>,"):
          // glue it. Next to CJK it is just "no space", breaks allowed.
          f |= WF_NOSPACE;
          if (!cjk && !prevWasCJK)
            f |= WF_NOBREAK;
        }
        if (paraPending) {
          f |= WF_PARA;
          paraPending = false;
        }
        strcpy(wordBuffer + bufferPos, currentWord);
        words[wordCount] = wordBuffer + bufferPos;
        styles[wordCount] = currentStyle;
        wordLens[wordCount] = currentWordLen;
        if (flags)
          flags[wordCount] = f;
        wordCount++;
        bufferPos += currentWordLen + 1;
        prevWasCJK = cjk;
        sepSeen = false;
      }
      currentWordLen = 0;
    }
  };

  // Ends the current word and marks a separator: the next word gets a
  // normal space before it.
  auto breakWord = [&]() {
    commitWord(false);
    sepSeen = true;
  };

  // force == false: skipped at the very start and if the previous word is
  // already a newline (so nested blocks / </p><p> give one break, not many).
  // force == true (<br>): always pushed; the layout renders a run of two
  // or more '\n' words as a visible blank line (so <br><br> makes one).
  auto pushNewline = [&](bool force) {
    sepSeen = true;
    if (!force &&
        (wordCount == 0 || (words[wordCount - 1] && words[wordCount - 1][0] == '\n')))
      return;
    if (wordCount < maxWords && bufferPos + 2 < bufferSize) {
      strcpy(wordBuffer + bufferPos, "\n");
      words[wordCount] = wordBuffer + bufferPos;
      styles[wordCount] = TextStyle::NORMAL; // Newlines are style-neutral
      wordLens[wordCount] = 1;
      if (flags)
        flags[wordCount] = 0;
      wordCount++;
      bufferPos += 2;
    }
  };

  // Emits a standalone marker word (list bullet, scene break) with only
  // the block flags plus `extra`, followed by a normal space.
  auto emitMarker = [&](const char *text, uint16_t extra) {
    commitWord(false);
    int n = (int)strlen(text);
    if (n <= 0 || n > 32)
      return;
    uint16_t saved = curFlags;
    curFlags = (uint16_t)((curFlags & (WF_CENTER | WF_QUOTE)) | extra);
    memcpy(currentWord, text, n);
    currentWordLen = n;
    sepSeen = true;
    commitWord(false);
    curFlags = saved;
    sepSeen = true;
  };

  // Appends one code point of running text.
  auto appendCodepoint = [&](uint32_t cp) {
    if (cp == 0xAD || cp == 0xFEFF)
      return; // soft hyphen / BOM: invisible
    if (cp == 0x200B) {
      breakWord(); // zero-width space: a break opportunity
      return;
    }
    char enc[4];
    int n = EncodeUtf8(cp, enc);
    if (IsCJK(cp)) {
      commitWord(false);
      memcpy(currentWord, enc, n);
      currentWordLen = n;
      commitWord(true);
      return;
    }
    if (currentWordLen + n < 255) {
      memcpy(currentWord + currentWordLen, enc, n);
      currentWordLen += n;
    }
  };

  auto pushEntry = [&](StackEntry *stack, int &n, const char *name,
                       uint16_t f) {
    if (n >= kStackMax)
      return;
    strncpy(stack[n].name, name, 15);
    stack[n].name[15] = '\0';
    stack[n].flags = f;
    n++;
  };

  // Pops back to (and including) the innermost entry named `name`.
  // Unmatched closing tags are ignored.
  auto popEntry = [&](StackEntry *stack, int &n, const char *name) {
    for (int k = n - 1; k >= 0; k--) {
      if (strcmp(stack[k].name, name) == 0) {
        n = k;
        return true;
      }
    }
    return false;
  };

  // Applies a formatting change; when it changes how text is drawn in
  // the middle of a word, the fragment so far is committed (the next
  // fragment is glued to it by commitWord).
  auto applyFlagsChange = [&](uint16_t before) {
    uint16_t after = curFlags;
    if ((before & WF_STYLE_MASK) != (after & WF_STYLE_MASK) &&
        currentWordLen > 0) {
      curFlags = before;
      commitWord(false);
      curFlags = after;
    }
  };

  // Main loop through characters
  for (int i = 0; html[i] && wordCount < maxWords; i++) {
    char c = html[i];

    // Part 1: inside <script>/<style>/<title>: looking for a closing tag
    // with the same name. When found - skipping everything in between.
    if (skipElem) {
      // <title> content never contains other tags: hitting a different
      // '<' means </title> is missing. Resume normal parsing there so a
      // broken head cannot swallow the whole chapter body (unlike
      // <script>/<style>, whose content may legitimately embed markup).
      if (c == '<' && strcmp(skipElem, "title") == 0 &&
          !(html[i + 1] == '/' && ClosingTagIs(&html[i + 2], skipElem))) {
        DebugLogger::Log("Unterminated <title>: resuming at the next tag");
        skipElem = nullptr;
        // fall through: let Part 2 below process this tag normally
      } else {
        if (c == '<' && html[i + 1] == '/' &&
            ClosingTagIs(&html[i + 2], skipElem)) {
          const char *gt = FindEndGt(&html[i]);
          if (!gt) {
            // Unterminated quote in the closing tag: lenient fallback
            // (mirrors the tag scan) - recover at the first '>' instead
            // of dropping the rest of the chapter.
            DebugLogger::Log("Malformed tag: recovering at the first '>'");
            gt = strchr(&html[i], '>');
          }
          if (!gt) {
            // The element never closes: the rest of the input is its
            // content, so there is nothing more to render.
            DebugLogger::Log("Unterminated <%s>: rest of chapter skipped",
                             skipElem);
            break;
          }
          i = (int)(gt - html);
          skipElem = nullptr;
        }
        continue;
      }
    }

    // Part 2: markup and tags
    if (c == '<') {

      // Markup: skipping everything inside the markup constructions

      // Comment: skip to "-->"
      if (strncmp(&html[i], "<!--", 4) == 0) {
        breakWord(); // comments are invisible: don't glue the words around
        // HTML5 abrupt-closing-of-empty-comment: <!--> and <!---> are
        // complete comments, not unterminated ones.
        if (html[i + 4] == '>' ||
            (html[i + 4] == '-' && html[i + 5] == '>')) {
          i += (html[i + 4] == '>') ? 4 : 5;
          continue;
        }
        // HTML5: a comment ends at "-->", or - as an incorrectly-closed
        // comment - at "--!>". Take whichever comes first.
        const char *e1 = strstr(&html[i + 4], "-->");
        const char *e2 = strstr(&html[i + 4], "--!>");
        const char *e = nullptr;
        int eOff = 2; // distance from 'e' to the closing '>'
        if (e1 && (!e2 || e1 <= e2)) {
          e = e1;
        } else if (e2) {
          e = e2;
          eOff = 3; // "--!>" is one char longer than "-->"
        }
        if (!e) {
          // Unterminated comment: it runs to the end of input (HTML5 and
          // CrossPoint's lexer agree) - nothing renderable follows it.
          DebugLogger::Log("Unterminated comment: rest of chapter skipped");
          break;
        }
        i = (int)(e - html) + eOff;
        continue;
      }
      // CDATA: skip to "]]>"
      if (strncmp(&html[i], "<![CDATA[", 9) == 0) {
        breakWord(); // CDATA is invisible in HTML: don't glue around it
        const char *e = strstr(&html[i + 9], "]]>");
        if (!e) {
          // Unterminated CDATA: runs to the end of input, like a comment.
          DebugLogger::Log("Unterminated CDATA: rest of chapter skipped");
          break;
        }
        i = (int)(e - html) + 2;
        continue;
      }
      // <?xml ...?>, <!DOCTYPE ...>: skip to the closing '>', ignoring
      // '>' inside quoted values (same rule as normal tags).
      if (html[i + 1] == '!' || html[i + 1] == '?') {
        breakWord(); // declarations are invisible: don't glue around them
        const char *gt = FindEndGt(&html[i]);
        if (!gt) {
          // Unterminated declaration: runs to the end of input.
          DebugLogger::Log("Unterminated declaration: rest of chapter skipped");
          break;
        }
        i = (int)(gt - html);
        continue;
      }

      // HTML tags:
      //  1. Checking if it's a closing tag
      //  2. Reading the name and finding the closing '>' of the tag
      //  3. Checking if it's a self closing tag and decide what to do
      //     with a tag according to its name and status (opening/closing/self-closing).
      const char *t = &html[i + 1];
      bool closingTag = (*t == '/');
      if (closingTag)
        t++;

      // Reading the tag name (lower-cased, max 15 chars).
      char tag_name[16];
      int nl = 0;
      bool tooLong = false;
      const char *p = t;

      while (*p && *p != '>' && *p != '/' && !isspace((unsigned char)*p)) {
        if (nl < 15)
          tag_name[nl++] = (char)tolower((unsigned char)*p);
        else
          tooLong = true;
        p++;
      }

      tag_name[nl] = '\0';
      if (tooLong)
        tag_name[0] = '\0';

      // Namespaced XHTML (<html:p>): use the local name.
      if (const char *colon = strchr(tag_name, ':'))
        memmove(tag_name, colon + 1, strlen(colon + 1) + 1);

      // Looking for the `>` that really ends the tag.
      // Finding just the first `>` isn't enough, because attribute values
      // of a tag can contain one:
      //
      //    <a title="a > b" href="x">link</a>
      //
      // Policy note (settled): if an attribute quote stays open past a
      // '>' (e.g. <a href="x>foo <i>y</i> ">text), the prose up to the
      // tag's real end is swallowed into the attribute value. That is
      // HTML5-tokenizer-accurate (browsers do exactly the same), the
      // loss is bounded to a single tag span, and it is logged below -
      // unlike the EOF case, which recovers leniently at the first '>'.
      // The log wording ("Attribute value spans a '>'") is deliberately
      // pattern-neutral: see FindEndGt for why no verdict is possible.
      bool sawGtInQuote = false;
      const char *q = FindEndGt(p, &sawGtInQuote);

      // q is the real tag end, or null when the tag never closes.
      bool recovered = false;
      if (!q) {
        // Unterminated tag (e.g. an unclosed attribute quote). Lenient
        // fallback, after the CrossPoint firmware pattern: one malformed
        // tag must not cost the reader the rest of the chapter, so resume
        // at the first '>' and keep rendering the text that follows.
        q = strchr(p, '>');
        if (!q) {
          DebugLogger::Log("Unterminated tag: rest of chapter skipped");
          break; // no '>' at all: the tag runs to the end of input
        }
        recovered = true;
        DebugLogger::Log("Malformed tag: recovering at the first '>'");
      } else if (sawGtInQuote) {
        // A '>' was passed inside an attribute value. The parser cannot
        // distinguish an intentional '>' in a value (title="a > b") from
        // a forgotten closing quote that swallowed prose up to this
        // tag's end (href="x>foo <i>y</i> ") - both parse as the same
        // tag, exactly as the HTML5 tokenizer does. Log the pattern
        // without claiming which one happened.
        DebugLogger::Log("Attribute value spans a '>' (HTML5 parses it "
                         "as part of the value)");
      }

      // A recovered tag is malformed by definition: a '/' just before the
      // recovered '>' may be a quote fragment, not a self-closing marker.
      // Treat it as a normal tag so <script src="foo/> (missing closing
      // quote) still enters the skipElem path instead of leaking its body.
      bool selfClosingTag = !recovered && q > p && q[-1] == '/';

      uint16_t inlineFlags = 0;
      if (!closingTag) {
        if (strcmp(tag_name, "script") == 0) {
          if (!selfClosingTag) {
            breakWord(); // don't glue the words around the skipped element
            skipElem = "script";
          }
        } else if (strcmp(tag_name, "style") == 0) {
          if (!selfClosingTag) {
            breakWord();
            skipElem = "style";
          }
        } else if (strcmp(tag_name, "title") == 0) {
          // <title> is the only text-bearing <head> element in practice;
          // skip to </title> so the chapter title doesn't leak as line 1.
          if (!selfClosingTag) {
            breakWord();
            skipElem = "title";
          }
        } else if (strcmp(tag_name, "br") == 0) {
          commitWord(false);
          pushNewline(true);
        } else if (strcmp(tag_name, "hr") == 0) {
          // Scene break: a centered "• • •" on its own line.
          commitWord(false);
          currentStyle = TextStyle::NORMAL;
          pushNewline(false);
          emitMarker("\xE2\x80\xA2", WF_CENTER);
          emitMarker("\xE2\x80\xA2", WF_CENTER);
          emitMarker("\xE2\x80\xA2", WF_CENTER);
          pushNewline(false);
        } else if (IsHeading(tag_name)) {
          commitWord(false);
          if (!selfClosingTag) { // it's a rare but valid case for XHTML
            if (tag_name[1] == '1')
              currentStyle = TextStyle::H1;
            else if (tag_name[1] == '2')
              currentStyle = TextStyle::H2;
            else if (tag_name[1] == '3')
              currentStyle = TextStyle::H3;
            else
              currentStyle = TextStyle::NORMAL;
          }
          pushNewline(false);
        } else if (IsBlockTag(tag_name)) {
          commitWord(false); // commit pending text with its own style first
          // Simplified model: any block boundary (opening tag or stray
          // closing tag) auto-closes an open heading; block content is
          // always normal-styled here. Not strict HTML5: browsers keep
          // the heading open through <p>/<div> - the symmetry is the
          // point, not browser fidelity.
          currentStyle = TextStyle::NORMAL;
          pushNewline(false);

          if (!selfClosingTag) {
            // HTML auto-closes an open <p>/<li> at the next one.
            bool isP = strcmp(tag_name, "p") == 0;
            bool isLi = strcmp(tag_name, "li") == 0;
            if (blkN > 0 && ((isP && strcmp(blk[blkN - 1].name, "p") == 0) ||
                             (isLi && strcmp(blk[blkN - 1].name, "li") == 0)))
              blkN--;

            uint16_t bf = FlagsFromAttrs(p, q) &
                          (WF_STYLE_MASK | WF_CENTER);
            if (strcmp(tag_name, "blockquote") == 0)
              bf |= WF_QUOTE;
            pushEntry(blk, blkN, tag_name, bf);
            recomputeFlags();

            if (strcmp(tag_name, "ul") == 0 || strcmp(tag_name, "ol") == 0) {
              if (listN < 8) {
                lists[listN].ordered = tag_name[0] == 'o';
                lists[listN].counter = 1;
                char sv[16];
                if (GetAttr(p, q, "start", sv, sizeof(sv)))
                  lists[listN].counter = atoi(sv);
                listN++;
              }
            } else if (isLi) {
              char marker[16];
              if (listN > 0 && lists[listN - 1].ordered)
                snprintf(marker, sizeof(marker), "%d.",
                         lists[listN - 1].counter++);
              else
                snprintf(marker, sizeof(marker), "\xE2\x80\xA2"); // bullet
              emitMarker(marker, 0);
            } else if (isP || strcmp(tag_name, "div") == 0) {
              paraPending = true;
            }
          }
        } else if (InlineTagFlags(tag_name, &inlineFlags)) {
          if (!selfClosingTag) {
            uint16_t before = curFlags;
            inlineFlags |= FlagsFromAttrs(p, q) & WF_STYLE_MASK;
            pushEntry(inl, inlN, tag_name, inlineFlags);
            recomputeFlags();
            applyFlagsChange(before);
          }
        }
        // anything else (img, ...) is ignored, and does not break the
        // current word.
      } else {
        if (strcmp(tag_name, "br") == 0) {
          // Browsers treat a stray </br> as <br>.
          commitWord(false);
          pushNewline(true);
        } else if (IsHeading(tag_name)) {
          commitWord(false); // commit with the heading's style first
          currentStyle = TextStyle::NORMAL;
          pushNewline(false);
        } else if (IsBlockTag(tag_name)) {
          commitWord(false); // commit pending text with its own style first
          // Same simplified model as the opening branch: any block
          // boundary resets the heading style. (Not strict HTML5: a
          // stray </p> inserts an empty p and an unmatched </div> is
          // ignored, so browsers would keep the heading open - the
          // symmetry is the point.)
          currentStyle = TextStyle::NORMAL;
          pushNewline(false);
          if (popEntry(blk, blkN, tag_name))
            recomputeFlags();
          if ((strcmp(tag_name, "ul") == 0 || strcmp(tag_name, "ol") == 0) &&
              listN > 0)
            listN--;
          paraPending = false;
        } else if (InlineTagFlags(tag_name, &inlineFlags)) {
          uint16_t before = curFlags;
          if (popEntry(inl, inlN, tag_name)) {
            recomputeFlags();
            applyFlagsChange(before);
          }
        }
      }

      i = (int)(q - html); // now on '>', loop increment moves past it
      continue;
    }

    unsigned char uc = (unsigned char)c;

    // Character references (&amp; &#8217; &eacute; ...)
    if (c == '&') {
      int len = 0;
      uint32_t cp = DecodeEntity(&html[i], &len);
      if (cp) {
        if (cp == ' ')
          breakWord(); // &ensp; &emsp; &thinsp;: plain spaces
        else
          appendCodepoint(cp);
        i += len - 1;
        continue;
      }
    }

    if (uc >= 0xE0 && uc <= 0xEF) {
      unsigned char b1 = (unsigned char)html[i + 1];
      if (b1 && html[i + 2]) {
        unsigned char b2 = (unsigned char)html[i + 2];
        uint32_t cp = ((uint32_t)(uc & 0x0F) << 12) |
                      ((uint32_t)(b1 & 0x3F) << 6) | (uint32_t)(b2 & 0x3F);
        if (IsCJK(cp) || cp == 0xFEFF || cp == 0x200B) {
          // CJK characters each become a standalone "word"; BOM and
          // zero-width space are handled by appendCodepoint.
          appendCodepoint(cp);
          i += 2; // Skip next 2 bytes (loop adds 1 more)
          continue;
        }
      }
    } else if (uc == 0xC2 && (unsigned char)html[i + 1] == 0xAD) {
      i += 1; // raw soft hyphen: invisible
      continue;
    }

    if (IsWhitespace(c)) {
      breakWord();
    } else if (currentWordLen < 255) {
      currentWord[currentWordLen++] = c;
    }
  }

  commitWord(false);
  if (wordCount < maxWords) {
    words[wordCount] = nullptr;
  }
  DebugLogger::Log("Extracted %d words", wordCount);
  return wordCount;
}
