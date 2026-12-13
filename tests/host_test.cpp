// Host-side regression tests for HtmlTextExtractor and the shared
// blank-line layout logic.
//
// The extractor is a pure function over caller-owned buffers and the
// layout decision lives in src/core/blank_line_layout.h, so both run on
// any host with no PSP toolchain: TextStyle and DebugLogger are stubbed
// in tests/stubs/. Run with `make host-test`, which builds with
// ASan+UBSan and runs the assertions plus a seeded fuzz pass.
//
// Case groups:
//   1. the original self-closing-tag patch
//   2. lenient recovery for malformed markup (CrossPoint-style)
//   3. the extractor/layout newline-run contract (blank lines)
//   4. <title>/<script>/<style> skipping and word boundaries
//   5. heading style lifecycle
//   6. the layout-side blank-line rules (shared blank_line_layout.h)
//   7. diagnostics logs for malformed markup
//   8. memory-safety edges (also covered by the --fuzz pass)
//   9-11. inline formatting flags, entities, lists/scene breaks
//   12. hyphenation (Liang patterns from hyph/)
//   13. custom font catalog
//   14. script runs (Hebrew, Greek, Fraktur fallback fonts)
//   15. JSON reader (also fuzzed)
//   17. Zotero shelf: titles, filters, the cache file (also fuzzed)
//   18. EPUB CFIs and Zotero reading positions (also fuzzed)
//   16. Zotero API: config, URLs, response parsing
//   19. Calibre content server: settings, URLs, replies, CFIs

#include "html_text_extractor.h"
#include "calibre_api.h"
#include "net_login.h"
#include "debug_logger.h"
#include "blank_line_layout.h"
#include "hyphenator.h"
#include "font_catalog.h"
#include "script_runs.h"
#include "json_lite.h"
#include "zotero_api.h"
#include "zotero_shelf.h"
#include "zotero_sync.h"
#include "epub_cfi.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// --- DebugLogger stub implementation (see tests/stubs/debug_logger.h) ---
int DebugLogger::logsEmitted = 0;
char DebugLogger::lastLog[256];
bool DebugLogger::quiet = false;
bool DebugLogger::capturing = false;
char DebugLogger::logBuffer[8192];

void DebugLogger::Init() {}
void DebugLogger::Close() {}

void DebugLogger::Log(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(lastLog, sizeof(lastLog), format, args);
  va_end(args);
  logsEmitted++;
  if (capturing) {
    size_t used = strlen(logBuffer);
    if (used + 1 < sizeof(logBuffer)) {
      strncat(logBuffer, lastLog, sizeof(logBuffer) - used - 1);
      strncat(logBuffer, "\n", sizeof(logBuffer) - strlen(logBuffer) - 1);
    }
  }
  if (!quiet)
    printf("[log] %s\n", lastLog);
}

static int passes = 0;
static int failures = 0;

static void check(const char *name, bool cond) {
  if (cond) {
    passes++;
    printf("PASS %s\n", name);
  } else {
    failures++;
    printf("FAIL %s\n", name);
  }
}

static std::vector<std::string> extract(const char *html) {
  HtmlTextExtractor ex;
  static char *words[2048];
  static TextStyle styles[2048];
  static int lens[2048];
  static char buf[262144];
  int n = ex.ExtractWords(html, words, styles, lens, 2048, buf,
                          (int)sizeof(buf));
  std::vector<std::string> out;
  for (int i = 0; i < n; i++)
    out.push_back(std::string(words[i], lens[i]));
  return out;
}

static std::string join(const std::vector<std::string> &v) {
  std::string s;
  for (size_t i = 0; i < v.size(); i++) {
    if (i)
      s += "|";
    s += v[i] == "\n" ? "\\n" : v[i];
  }
  return s;
}

static void expect(const char *name, const char *html, const char *want) {
  std::string s = join(extract(html));
  if (s == want) {
    passes++;
    printf("PASS %s\n", name);
  } else {
    failures++;
    printf("FAIL %s\n  got:  %s\n  want: %s\n", name, s.c_str(), want);
  }
}

// Asserts that extracting `html` emits a log line containing `needle`
// somewhere during the call (the trailing "Extracted N words" line is
// part of the capture too, so mid-run messages are found).
static void expectLogFires(const char *name, const char *html,
                           const char *needle) {
  DebugLogger::logBuffer[0] = '\0';
  DebugLogger::capturing = true;
  extract(html);
  DebugLogger::capturing = false;
  check(name, strstr(DebugLogger::logBuffer, needle) != nullptr);
}

static std::vector<TextStyle> extractStyles(const char *html) {
  HtmlTextExtractor ex;
  static char *words[2048];
  static TextStyle styles[2048];
  static int lens[2048];
  static char buf[262144];
  int n = ex.ExtractWords(html, words, styles, lens, 2048, buf,
                          (int)sizeof(buf));
  std::vector<TextStyle> out;
  for (int i = 0; i < n; i++)
    out.push_back(styles[i]);
  (void)words;
  return out;
}

static void expectWordStyle(const char *name, const char *html,
                            const char *word, TextStyle want) {
  auto got = extract(html);
  auto st = extractStyles(html);
  bool found = false;
  TextStyle gotStyle = TextStyle::NORMAL;
  for (size_t i = 0; i < got.size(); i++) {
    if (got[i] == word) {
      found = true;
      gotStyle = st[i];
      break;
    }
  }
  if (found && gotStyle == want) {
    passes++;
    printf("PASS %s (style %d)\n", name, (int)want);
  } else {
    failures++;
    printf("FAIL %s: word %s %s, style %d (want %d)\n", name, word,
           found ? "found" : "MISSING", found ? (int)gotStyle : -1,
           (int)want);
  }
}

// Flags of the first word equal to `word` (0xFFFF when missing).
static unsigned flagsOf(const char *html, const char *word) {
  HtmlTextExtractor ex;
  static char *words[2048];
  static TextStyle styles[2048];
  static int lens[2048];
  static uint16_t fl[2048];
  static char buf[262144];
  int n = ex.ExtractWords(html, words, styles, lens, 2048, buf,
                          (int)sizeof(buf), fl);
  for (int i = 0; i < n; i++)
    if (std::string(words[i], lens[i]) == word)
      return fl[i];
  return 0xFFFF;
}

static void expectFlags(const char *name, const char *html, const char *word,
                        unsigned mustHave, unsigned mustNotHave) {
  unsigned f = flagsOf(html, word);
  bool ok = f != 0xFFFF && (f & mustHave) == mustHave && (f & mustNotHave) == 0;
  if (ok) {
    passes++;
    printf("PASS %s\n", name);
  } else {
    failures++;
    printf("FAIL %s: word '%s' flags 0x%X (need 0x%X, forbid 0x%X)\n", name,
           word, f, mustHave, mustNotHave);
  }
}

// Fixed-seed tag-soup fuzz: shakes out memory-safety bugs in the
// hand-rolled scanner (meaningful under the ASan+UBSan build).
static void fuzz(int iters) {
  const char *alpha = "<>/=\"'!-? abcdpdivscriptstyletitletbodyh1c\n\t";
  const int n = (int)strlen(alpha);
  unsigned seed = 12345; // fixed seed: reproducible failures
  HtmlTextExtractor ex;
  static char *words[2048];
  static TextStyle styles[2048];
  static int lens[2048];
  static char buf[262144];

  DebugLogger::quiet = true; // keep the pass output readable
  for (int it = 0; it < iters; it++) {
    seed = seed * 1103515245 + 12345;
    int len = (seed >> 16) % 512;
    char html[513];
    for (int j = 0; j < len; j++) {
      seed = seed * 1103515245 + 12345;
      html[j] = alpha[(seed >> 16) % n];
    }
    html[len] = '\0';

    // Periodically exercise the tiny-buffer / small-budget paths too.
    int bufSize = (it % 4 == 0) ? 64 : (int)sizeof(buf);
    int maxWords = (it % 7 == 0) ? 3 : 2048;

    ex.ExtractWords(html, words, styles, lens, maxWords, buf, bufSize);
  }
  // JSON reader: random mutations of a Zotero-like document.
  const char *doc = "[{\"key\":\"AB12\",\"data\":{\"title\":\"N\\u00e9\\ud835"
                    "\\udd0a\",\"n\":-1.5e3,\"a\":[true,false,null,{}]}}]";
  const char *jalpha = "{}[]\":,\\u0123456789abcdefeEtrunl-+. ";
  const int jn = (int)strlen(jalpha);
  const int dlen = (int)strlen(doc);
  for (int it = 0; it < iters; it++) {
    std::string t(doc);
    for (int k = 0; k < 4; k++) {
      seed = seed * 1103515245 + 12345;
      int pos = (seed >> 16) % (dlen + 1);
      seed = seed * 1103515245 + 12345;
      char ch = jalpha[(seed >> 16) % jn];
      if (pos < (int)t.size() && (seed & 0x100))
        t[pos] = ch;
      else
        t.insert(t.begin() + std::min(pos, (int)t.size()), ch);
    }
    if (it % 50 == 0)
      t = std::string((seed >> 16) % 200, '['); // deep nesting
    seed = seed * 1103515245 + 12345;
    t.resize((seed >> 16) % (t.size() + 1)); // truncation
    JsonValue v;
    Json::Parse(t.data(), t.size(), v);
    std::vector<ZoteroAttachment> atts;
    ZoteroApi::ParseAttachments(t, atts);
  }
  // The shelf cache: mutate a valid file byte by byte.
  ZoteroShelf base;
  base.version = 7;
  ZoteroCollection col;
  col.key = "COLL0001";
  col.name = "Set";
  base.collections.push_back(col);
  for (int i = 0; i < 3; i++) {
    ZoteroBook b;
    b.key = "BOOK000" + std::to_string(i);
    b.title = "Title " + std::to_string(i);
    b.collections.push_back("COLL0001");
    base.books.push_back(b);
  }
  std::string good = Shelf::Serialize(base);
  for (int it = 0; it < iters; it++) {
    std::string t = good;
    for (int k = 0; k < 1 + it % 4; k++) {
      seed = seed * 1103515245 + 12345;
      int pos = (seed >> 16) % (t.size() + 1);
      char ch = "\t\n,-0A\xC3 B9"[(seed >> 8) % 10];
      if (pos < (int)t.size())
        t[pos] = ch;
    }
    seed = seed * 1103515245 + 12345;
    t.resize((seed >> 16) % (t.size() + 1));
    ZoteroShelf s;
    EpubCfi cfi;
    Cfi::Parse(t.substr(0, 80), cfi);
    if (Shelf::Parse(t, s))
      for (int c = -1; c < (int)s.collections.size(); c++)
        Shelf::Filter(s, c);
  }
  // CFIs and XHTML for the reading-position code.
  const std::string page =
      "<html><head><style>p{}</style></head><body><h1>A b</h1>"
      "<p>cc <i>dd</i> ee</p><div><p>ff</p></div></body></html>";
  const std::string cfiText = "/6/16!/4/4/3:2";
  for (int it = 0; it < iters; it++) {
    std::string x = page, c = cfiText;
    seed = seed * 1103515245 + 12345;
    x[(seed >> 16) % x.size()] = "<>/ab \"&;"[(seed >> 8) % 9];
    seed = seed * 1103515245 + 12345;
    c[(seed >> 16) % c.size()] = "/!:,0123[]"[(seed >> 8) % 10];
    EpubCfi cfi;
    if (Cfi::Parse(c, cfi))
      Cfi::ToFraction(x.data(), x.size(), cfi.path, cfi.offset);
    std::vector<int> path;
    int off = 0;
    Cfi::FromFraction(x.data(), x.size(), (it % 101) / 100.0, path, off);
    SyncState st;
    PositionSync::Parse(c + "\n" + x, st);
  }
  DebugLogger::quiet = false;
  printf("fuzz done: %d iterations\n", iters);
}

// Host-side mirror of main.cpp's LineInfo shape, for driving the shared
// blank-line logic in src/core/blank_line_layout.h.
struct TestLine {
  TextStyle style;
  int startWordIdx;
  int endWordIdx;
  bool isBlank;
};

static void layoutTests() {
  printf("--- layout newline-run rules (shared blank_line_layout.h) ---\n");

  // A fresh run of 2 emits exactly one blank slot with the contract fields.
  {
    TestLine slots[4] = {};
    auto r = LayoutNewlineRun(7, 2, 0, 4, 10, false, -1, 9, slots);
    check("run of 2 emits one blank", r.emitted && r.newTotalLines == 1);
    check("blank slot is empty and isBlank set",
          slots[0].endWordIdx == slots[0].startWordIdx && slots[0].isBlank);
    check("blank slot style/start contract",
          slots[0].style == TextStyle::NORMAL && slots[0].startWordIdx == 7);
    check("no anchor before a full page",
          !r.pushAnchor && r.emittedSlotIndex == 0 && !r.focusTarget);
  }

  // A single newline is only a line terminator.
  {
    TestLine slots[4] = {};
    auto r = LayoutNewlineRun(0, 1, 0, 4, 10, false, -1, 1, slots);
    check("single newline emits nothing",
          !r.emitted && r.newTotalLines == 0 && !slots[0].isBlank);
  }

  // THE chunk-split regression pin: a run of 4 split 2+2 across
  // per-frame budgets must yield exactly one blank slot, not two.
  {
    TestLine slots[4] = {};
    int blanks = 0, totalLines = 0;
    for (int chunk = 0; chunk < 2; chunk++) {
      bool prevBlank = totalLines > 0 && slots[totalLines - 1].isBlank;
      auto r = LayoutNewlineRun(chunk * 2, 2, totalLines, 4, 10, prevBlank,
                                -1, chunk * 2 + 2, slots);
      totalLines = r.newTotalLines;
      if (r.emitted)
        blanks++;
    }
    check("chunk-split run (2+2) emits exactly one blank", blanks == 1 &&
          totalLines == 1 && slots[0].isBlank && !slots[1].isBlank);
  }

  // An intact run of 4 also collapses to one blank.
  {
    TestLine slots[4] = {};
    auto r = LayoutNewlineRun(0, 4, 0, 4, 10, false, -1, 4, slots);
    check("intact run of 4 emits exactly one blank",
          r.emitted && r.newTotalLines == 1);
  }

  // Capacity: no slot beyond maxLines.
  {
    TestLine slots[4] = {};
    auto r = LayoutNewlineRun(0, 2, 4, 4, 10, false, -1, 2, slots);
    check("run at capacity emits nothing", !r.emitted);
  }

  // Position recovery fires only for targets inside the run.
  {
    TestLine slots[4] = {};
    check("target inside run focuses",
          LayoutNewlineRun(0, 2, 0, 4, 10, false, 1, 2, slots).focusTarget);
    check("target before run does not focus",
          !LayoutNewlineRun(2, 2, 0, 4, 10, false, 1, 4, slots).focusTarget);
    check("target at run end does not focus",
          !LayoutNewlineRun(0, 2, 0, 4, 10, false, 2, 2, slots).focusTarget);
    check("negative target never focuses",
          !LayoutNewlineRun(0, 2, 0, 4, 10, false, -1, 2, slots).focusTarget);
  }

  // prevBlank forces the early return with all result fields defaulted.
  {
    TestLine slots[4] = {};
    auto r = LayoutNewlineRun(0, 2, 0, 4, 10, true, 5, 2, slots);
    check("prevBlank short-circuits with defaults",
          !r.emitted && !r.focusTarget && !r.pushAnchor &&
              r.newTotalLines == 0 && r.emittedSlotIndex == -1);
  }

  // A standalone caller cannot hit a division by zero: linesPerPage is
  // clamped internally (clamping to 1 makes every line a page boundary).
  {
    TestLine slots[4] = {};
    auto r = LayoutNewlineRun(0, 2, 0, 4, 0, false, -1, 2, slots);
    check("linesPerPage clamped to 1, no division by zero",
          r.emitted && r.pushAnchor);
  }

  // Pagination: anchor lands exactly on page boundaries.
  {
    TestLine slots[20] = {};
    check("anchor pushed when the blank fills a page",
          LayoutNewlineRun(0, 2, 9, 20, 10, false, -1, 2, slots).pushAnchor);
    check("no anchor mid-page",
          !LayoutNewlineRun(0, 2, 0, 20, 10, false, -1, 2, slots).pushAnchor);
  }
}

int main(int argc, char **argv) {
  DebugLogger::Init();

  // --- 1. Self-closing tags (the original patch) ---
  expect("self-closing script doesn't swallow chapter",
         "<script src=\"x.js\"/><p>visible</p>", "visible|\\n");
  expect("quote-aware '>' inside attribute",
         "<a title=\"a > b\" href=\"x\">link</a>", "link");
  expect("li breaks lines (with bullets)", "<ul><li>one</li><li>two</li></ul>",
         "\xE2\x80\xA2|one|\\n|\xE2\x80\xA2|two|\\n");

  // --- 2. Lenient recovery for malformed markup ---
  expect("unterminated quote recovers tail",
         "<p>good</p><a title=\"unclosed>text more words here</a>",
         "good|\\n|text|more|words|here");
  expect("unterminated tag, no '>' at all", "<p>a</p><img src=\"x", "a|\\n");
  expect("unterminated comment stops cleanly", "A<!-- never closed", "A");
  expect("unterminated script stops cleanly", "<p>x</p><script>var x=1;",
         "x|\\n");
  expect("unterminated </script at EOF stops cleanly",
         "<p>x</p><script>a</", "x|\\n");
  expect("closing tag with unterminated quote recovers (skipElem)",
         "<p>x</p><script>a</script \">after", "x|\\n|after");
  expect("unterminated CDATA stops cleanly", "A<![CDATA[ never closed", "A");
  expect("unterminated declaration stops cleanly",
         "A<!DOCTYPE html lang=\"en", "A");
  expect("recovered script with '/' in quote still skips",
         "<p>a</p><script src=\"foo/>var x=1;</script>after",
         "a|\\n|after");
  // Settled policy: a quote that spans a '>' makes the span part of the
  // attribute value, exactly like the HTML5 tokenizer; the loss is
  // bounded to one tag span and the pattern is logged.
  expect("quote spanning '>' swallows prose (HTML5-accurate, logged)",
         "<a href=\"x>foo <i>y</i> \">text</a>", "text");

  // --- 3. Newline-run contract with the layout (blank lines) ---
  expect("<br><br> emits two newline words", "para one<br/><br/>para two",
         "para|one|\\n|\\n|para|two");
  expect("</br> treated as <br>", "one</br>two", "one|\\n|two");
  expect("single block boundary is one newline", "<p>a</p><p>b</p>",
         "a|\\n|b|\\n");

  // --- 4. Skipping elements; word boundaries around skips ---
  expect("title skipped",
         "<head><title>Chapter 3: The Beginning</title></head><p>Body "
         "text</p>",
         "Body|text|\\n");
  expect("self-closing title harmless", "<title/><p>Body</p>", "Body|\\n");
  expect("title mixed case skipped", "<TITLE>Leak</TITLE><p>ok</p>",
         "ok|\\n");
  // A missing </title> must resume at the next tag instead of eating
  // the chapter body (titles never contain other tags).
  expect("unclosed title resumes at next tag",
         "<html><head><title>Broken</head><body><p>text</p></body></html>",
         "text|\\n");
  expect("no glue around script", "before<script>var x=1;</script>after",
         "before|after");
  expect("no glue around style", "a<style>p{}</style>b", "a|b");
  expect("comment breaks words", "<p>foo<!-- c -->bar</p>", "foo|bar|\\n");
  expect("incorrectly-closed comment (--!>) breaks words",
         "a<!-- x --!>b<p>c</p>", "a|b|\\n|c|\\n");
  expect("CDATA breaks words", "foo<![CDATA[x]]>bar", "foo|bar");
  expect("declaration breaks words", "foo<?xml v?>bar", "foo|bar");
  expect("quoted '>' in DOCTYPE skipped",
         "<!DOCTYPE html PUBLIC \"a>b\"><p>Body</p>", "Body|\\n");
  expect("closing tag with quoted '>' skipped cleanly",
         "<p>x</p><script>a</script b=\"c>d\">after", "x|\\n|after");
  expect("abrupt comment close '<!-->'", "<p>a</p><!--><p>b</p>",
         "a|\\n|b|\\n");
  expect("abrupt comment close '<!--->", "<p>a</p><!---><p>b</p>",
         "a|\\n|b|\\n");
  expect("abrupt comment close mid-word", "foo<!-->bar", "foo|bar");
  expect("td cells are separate words",
         "<table><tr><td>cell1</td><td>cell2</td></tr></table>",
         "cell1|\\n|cell2|\\n");

  // --- 5. Heading style lifecycle ---
  expectWordStyle("h1 styled", "<h1>Big</h1>", "Big", TextStyle::H1);
  expectWordStyle("h2 text styled", "<h2>Title Here</h2>after", "Title",
                  TextStyle::H2);
  expectWordStyle("text after </h2> back to normal", "<h2>T</h2>after",
                  "after", TextStyle::NORMAL);
  expectWordStyle("self-closing h3 keeps style", "<h3/>after", "after",
                  TextStyle::NORMAL);
  // Simplified model: any block boundary (open or stray close)
  // auto-closes an unclosed heading.
  expectWordStyle("heading auto-closed at block open", "<h1>Title<p>para",
                  "Title", TextStyle::H1);
  expectWordStyle("block after unclosed heading is normal", "<h1>Title<p>para",
                  "para", TextStyle::NORMAL);
  expectWordStyle("heading auto-closed at stray </p>", "<h1>T</p>rest",
                  "T", TextStyle::H1);
  expectWordStyle("block after stray </p> is normal", "<h1>T</p>rest",
                  "rest", TextStyle::NORMAL);

  // --- 6. Layout-side blank-line rules (the shared logic) ---
  layoutTests();

  // --- 7. Diagnostics logs for malformed markup ---
  expectLogFires("quote spanning '>' logs the pattern",
                 "<a href=\"x>foo <i>y</i> \">text</a>",
                 "Attribute value spans a '>'");
  expectLogFires("valid '>' in attribute logs the same pattern",
                 "<a title=\"a > b\" href=\"x\">link</a>",
                 "Attribute value spans a '>'");
  expectLogFires("truly unterminated tag logs the skip",
                 "<p>a</p><img src=\"x", "Unterminated tag");
  expectLogFires("unterminated comment logs the skip",
                 "A<!-- never closed", "Unterminated comment");
  expectLogFires("skipElem closing-quote recovery logs",
                 "<p>x</p><script>a</script \">after",
                 "recovering at the first '>'");

  // --- 8. Integration sanity ---
  expect("realistic chapter",
         "<?xml version=\"1.0\"?><!DOCTYPE html>"
         "<html><head><title>Ch 1</title><style>p{}</style></head>"
         "<body><h1>One</h1><p>First para.</p><!-- note --><p>Second</p>"
         "<script>if(1)</script><p>End.</p></body></html>",
         "One|\\n|First|para.|\\n|Second|\\n|End.|\\n");
  expect("CJK char is standalone word", "ab\xE4\xB8\xAD" "cd",
         "ab|\xE4\xB8\xAD|cd");

  // --- 9. Inline formatting flags ---
  expectFlags("italic word", "<p>a <i>b</i> c</p>", "b", WF_ITALIC, WF_BOLD);
  expectFlags("plain word stays plain", "<p>a <i>b</i> c</p>", "c", 0,
              WF_ITALIC | WF_NOSPACE);
  expectFlags("first word of paragraph", "<p>a <i>b</i> c</p>", "a", WF_PARA,
              WF_ITALIC);
  expectFlags("em/strong", "<em>x</em> <strong>y</strong>", "y", WF_BOLD,
              WF_ITALIC);
  expectFlags("bold italic nesting", "<b><i>x</i></b>", "x",
              WF_BOLD | WF_ITALIC, 0);
  expectFlags("underline", "<u>x</u>", "x", WF_UNDERLINE, 0);
  expectFlags("strike", "<del>x</del>", "x", WF_STRIKE, 0);
  expectFlags("span style italic",
              "<span style=\"font-style: italic\">x</span>", "x", WF_ITALIC,
              0);
  expectFlags("span style bold 700",
              "<span style=\"font-weight:700\">x</span>", "x", WF_BOLD, 0);
  expectFlags("class hint bold", "<span class=\"bold\">x</span>", "x", WF_BOLD,
              0);
  expectFlags("centered paragraph", "<p class=\"center\">x</p>", "x",
              WF_CENTER, 0);
  expectFlags("center ends with block", "<p class=\"center\">x</p><p>y</p>",
              "y", 0, WF_CENTER);
  expectFlags("blockquote indent", "<blockquote><p>x</p></blockquote>", "x",
              WF_QUOTE, 0);
  expect("style split keeps fragments", "<i>word</i>, next", "word|,|next");
  expectFlags("punctuation glued after italic", "<i>word</i>, next", ",",
              WF_NOSPACE | WF_NOBREAK, WF_ITALIC);
  expectFlags("next word after glued punctuation is spaced",
              "<i>word</i>, next", "next", 0, WF_NOSPACE);
  expectFlags("nested unwinding", "<i>a<b>b</b>c</i>d", "c",
              WF_ITALIC | WF_NOSPACE, WF_BOLD);
  expectFlags("nested unwinding inner", "<i>a<b>b</b>c</i>d", "b",
              WF_ITALIC | WF_BOLD | WF_NOSPACE, 0);
  expectFlags("unstyled span does not split", "<span>ab</span>cd x", "abcd",
              0, WF_NOSPACE);
  expectFlags("CJK next char: no space, breakable",
              "\xE4\xB8\xAD\xE6\x96\x87", "\xE6\x96\x87", WF_NOSPACE,
              WF_NOBREAK);

  // --- 10. Entities and special characters ---
  expect("amp entity", "a&amp;b", "a&b");
  expect("numeric entity", "don&#8217;t", "don\xE2\x80\x99t");
  expect("hex entity", "&#x2014;", "\xE2\x80\x94");
  expect("named accent", "caf&eacute;", "caf\xC3\xA9");
  expect("mdash", "a&mdash;b", "a\xE2\x80\x94" "b");
  expect("unknown entity left alone", "&bogus; AT&T", "&bogus;|AT&T");
  expect("soft hyphen dropped", "ex&shy;ample ex\xC2\xAD" "ample",
         "example|example");
  expect("curly quote stays in word", "don\xE2\x80\x99t stop",
         "don\xE2\x80\x99t|stop");
  expect("BOM dropped", "\xEF\xBB\xBFHello", "Hello");
  expect("nbsp keeps words together", "Mr.&nbsp;Smith", "Mr.\xC2\xA0Smith");
  expect("ensp is a space", "a&ensp;b", "a|b");

  // --- 11. Lists and scene breaks ---
  expect("ordered list numbers", "<ol><li>a</li><li>b</li></ol>",
         "1.|a|\\n|2.|b|\\n");
  expect("ordered list start attr", "<ol start=\"5\"><li>a</li></ol>",
         "5.|a|\\n");
  expect("hr scene break", "<p>a</p><hr/><p>b</p>",
         "a|\\n|\xE2\x80\xA2|\xE2\x80\xA2|\xE2\x80\xA2|\\n|b|\\n");
  expectFlags("hr centered", "<p>a</p><hr/><p>b</p>", "\xE2\x80\xA2",
              WF_CENTER, 0);

  // --- 12. Hyphenation ---
  {
    Hyphenator hy;
    check("en patterns load", hy.LoadForLanguage("en-US", "hyph"));
    check("language code normalised", strcmp(hy.Language(), "en") == 0);
    auto split = [&](const char *w) {
      int br[16];
      int n = hy.Find(w, (int)strlen(w), br, 16);
      std::string out;
      int prev = 0;
      for (int i = 0; i < n; i++) {
        out += std::string(w + prev, br[i] - prev) + "-";
        prev = br[i];
      }
      out += w + prev;
      return out;
    };
    auto expectSplit = [&](const char *w, const char *want) {
      std::string got = split(w);
      bool ok = got == want;
      if (ok) {
        passes++;
        printf("PASS hyphenate %s -> %s\n", w, got.c_str());
      } else {
        failures++;
        printf("FAIL hyphenate %s -> %s (want %s)\n", w, got.c_str(), want);
      }
    };
    expectSplit("hyphenation", "hy-phen-ation");
    expectSplit("Wonderful", "Won-der-ful");
    expectSplit("\xE2\x80\x9C" "concatenation,\xE2\x80\x9D",
                "\xE2\x80\x9C" "con-cate-na-tion,\xE2\x80\x9D");
    expectSplit("don\xE2\x80\x99t", "don\xE2\x80\x99t");
    expectSplit("the", "the");
    expectSplit("R2D2s", "R2D2s");
    check("missing language has no patterns",
          !Hyphenator().LoadForLanguage("xx", "hyph"));
    check("unloaded finds nothing", Hyphenator().Find("hyphenation", 11,
                                                        nullptr, 0) == 0);
    Hyphenator ru;
    check("ru patterns load", ru.LoadForLanguage("ru", "hyph"));
    int br[16];
    // "программирование" (programming)
    const char *w = "\xD0\xBF\xD1\x80\xD0\xBE\xD0\xB3\xD1\x80\xD0\xB0\xD0\xBC"
                    "\xD0\xBC\xD0\xB8\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB0\xD0\xBD"
                    "\xD0\xB8\xD0\xB5";
    int n = ru.Find(w, (int)strlen(w), br, 16);
    bool aligned = n > 0;
    for (int i = 0; i < n; i++)
      aligned = aligned && ((unsigned char)w[br[i]] & 0xC0) != 0x80;
    check("cyrillic breaks found on character boundaries", aligned);
  }

  // 13. Custom fonts: file names -> families and faces.
  {
    auto parsed = [&](const char *file, const char *wantFam, int wantFace) {
      std::string fam;
      int face = -1;
      bool ok = FontCatalog::ParseName(file, &fam, &face);
      char label[160];
      snprintf(label, sizeof(label), "font name %s -> '%s' face %d", file,
               wantFam ? wantFam : "(rejected)", wantFace);
      check(label, wantFam ? (ok && fam == wantFam && face == wantFace) : !ok);
    };
    using namespace FontCatalog;
    parsed("Literata-Regular.ttf", "Literata", REGULAR);
    parsed("Literata-Bold.ttf", "Literata", BOLD);
    parsed("Literata-Italic.otf", "Literata", ITALIC);
    parsed("Literata-BoldItalic.TTF", "Literata", BOLD_ITALIC);
    parsed("Open_Sans_Bold_Italic.ttf", "Open Sans", BOLD_ITALIC);
    parsed("My Font Bold Oblique.ttf", "My Font", BOLD_ITALIC);
    parsed("GeorgiaBold.ttf", "Georgia", BOLD);
    parsed("Sorbold.ttf", "Sorbold", REGULAR); // "bold" inside the name
    parsed("Atkinson.ttf", "Atkinson", REGULAR);
    parsed("Inter[opsz,wght].ttf", "Inter", REGULAR);
    parsed("Bold.ttf", "Bold", REGULAR);
    parsed("readme.txt", nullptr, 0);
    parsed("._Literata-Bold.ttf", nullptr, 0);
    parsed(".ttf", nullptr, 0);

    std::vector<std::string> files = {
        "Literata-Italic.ttf", "Literata-Regular.ttf", "notes.txt",
        "literata-bold.ttf",   "Zed-Bold.ttf",         "Alpha.otf"};
    auto fams = Group(files, "fonts/custom");
    check("grouped into 3 families", fams.size() == 3);
    if (fams.size() == 3) {
      check("families sorted by name",
            fams[0].name == "Alpha" && fams[1].name == "Literata" &&
                fams[2].name == "Zed");
      check("faces merged case-insensitively",
            fams[1].files[REGULAR] == "fonts/custom/Literata-Regular.ttf" &&
                fams[1].files[BOLD] == "fonts/custom/literata-bold.ttf" &&
                fams[1].files[ITALIC] == "fonts/custom/Literata-Italic.ttf" &&
                fams[1].files[BOLD_ITALIC].empty());
      check("bold-only family gets a regular face",
            fams[2].files[REGULAR] == "fonts/custom/Zed-Bold.ttf");
    }
    check("missing folder scans to nothing",
          Scan("no/such/folder").empty());
  }

  // 14. Script runs: which font draws which part of a word.
  {
    using namespace ScriptRuns;
    // Stand-in for PT Serif: ASCII, Latin-1 and general punctuation only.
    struct Primary {
      static bool Has(uint32_t cp, void *) {
        return cp < 0x180 || (cp >= 0x2000 && cp <= 0x206F);
      }
    };
    std::vector<ScriptRun> runs;
    auto desc = [&](const char *w) {
      std::string s;
      for (const ScriptRun &r : runs) {
        char b[48];
        snprintf(b, sizeof b, "%d:%.*s|", r.font, r.len, w + r.start);
        s += b;
      }
      return s;
    };
    check("ascii word stays primary",
          !Split("Numbers", Primary::Has, nullptr, runs) && runs.empty());
    check("latin-1 word stays primary",
          !Split("caf\xC3\xA9", Primary::Has, nullptr, runs));
    // (על) - parentheses stay left-to-right in the primary font.
    const char *heb = "(\xD7\xA2\xD7\x9C)";
    check("hebrew in parentheses splits into 3 runs",
          Split(heb, Primary::Has, nullptr, runs) &&
              desc(heb) == "0:(|2:\xD7\xA2\xD7\x9C|0:)|");
    // Real gershayim (U+05F4) and a hyphen join the Hebrew run: י״י-י
    const char *yy = "\xD7\x99\xD7\xB4\xD7\x99-\xD7\x99,";
    check("gershayim and hyphen between hebrew letters join the run",
          Split(yy, Primary::Has, nullptr, runs) &&
              desc(yy) == "2:\xD7\x99\xD7\xB4\xD7\x99-\xD7\x99|0:,|");
    // ASCII punctuation the Hebrew font lacks stays primary: עמ(י)ה
    const char *par = "\xD7\xA2\xD7\x9E(\xD7\x99)\xD7\x94";
    check("brackets inside hebrew stay in the primary font",
          Split(par, Primary::Has, nullptr, runs) &&
              desc(par) == "2:\xD7\xA2\xD7\x9E|0:(|2:\xD7\x99|0:)|2:\xD7\x94|");
    std::vector<int> order;
    std::vector<bool> mirror;
    VisualOrder(par, runs, order, mirror);
    check("inner runs of an rtl word are drawn right to left, mirrored",
          order == std::vector<int>({4, 3, 2, 1, 0}) && mirror[1] &&
              mirror[3] && !mirror[0]);
    // Edge punctuation of (על)] keeps its place: it is already in order.
    const char *edge = "(\xD7\xA2\xD7\x9C)]";
    Split(edge, Primary::Has, nullptr, runs);
    VisualOrder(edge, runs, order, mirror);
    check("edge punctuation of an rtl word stays in place",
          order == std::vector<int>({0, 1, 2}) && !mirror[0] && !mirror[2]);
    char br[] = "(a]";
    MirrorBrackets(br);
    check("mirror brackets", std::string(br) == ")a[");
    // Pointed Hebrew: the vowel point follows its letter's font.
    const char *pointed = "\xD7\x91\xD6\xBC\xD6\xB0";
    check("hebrew points stay with their letter",
          Split(pointed, Primary::Has, nullptr, runs) && runs.size() == 1 &&
              runs[0].font == SCRIPT_HEBREW && runs[0].len == 6);
    // Greek αὐτοῦ and a trailing comma.
    const char *grk = "\xCE\xB1\xE1\xBD\x90\xCF\x84\xCE\xBF\xE1\xBF\xA6,";
    check("greek goes to the extra font, comma to primary",
          Split(grk, Primary::Has, nullptr, runs) && runs.size() == 2 &&
              runs[0].font == SCRIPT_EXTRA && runs[1].font == SCRIPT_PRIMARY);
    // Transliteration with a dot-under letter: Ṣelopheḥad
    const char *tr = "\xE1\xB9\xA2elophe\xE1\xB8\xA5" "ad";
    check("dot-under letters use the extra font, rest stays primary",
          Split(tr, Primary::Has, nullptr, runs) && runs.size() == 4 &&
              runs[0].font == SCRIPT_EXTRA && runs[1].font == SCRIPT_PRIMARY &&
              runs[2].font == SCRIPT_EXTRA);
    // Fraktur G (U+1D50A) siglum followed by a period.
    const char *frk = "\xF0\x9D\x94\x8A.";
    check("fraktur siglum uses the fraktur font",
          Split(frk, Primary::Has, nullptr, runs) &&
              runs[0].font == SCRIPT_FRAKTUR && runs.size() == 2);
    const char *cjk = "\xE4\xB8\xAD\xE6\x96\x87";
    check("cjk uses droid fallback",
          Split(cjk, Primary::Has, nullptr, runs) && runs.size() == 1 &&
              runs[0].font == SCRIPT_CJK);
    check("truncated utf-8 never overreads",
          Split("a\xE2\x82", Primary::Has, nullptr, runs) || true);
    int len = 0;
    check("decode stops at a truncated sequence",
          Decode("\xE2\x82", &len) == 0xFFFD && len == 1);
    check("rtl word: hebrew only", IsRtlWord("\xD7\xA2\xD7\x9C]"));
    check("rtl word: hebrew with latin is not rtl",
          !IsRtlWord("v.\xD7\xA2\xD7\x9C"));
    check("rtl word: english is not rtl", !IsRtlWord("Moses"));
    check("rtl word: null is not rtl", !IsRtlWord(nullptr));
  }


  // --- 15. JSON reader ---
  {
    JsonValue v;
    std::string err;
    const char *j = "{\"a\": [1, -2.5e1, \"x\\ty\", true, null],"
                    " \"b\": {\"c\": \"caf\\u00e9\"}, \"d\": false}";
    check("json: parses an object", Json::Parse(j, strlen(j), v) &&
                                        v.type == JsonValue::OBJECT);
    const JsonValue *a = v.Get("a");
    check("json: array members", a && a->type == JsonValue::ARRAY &&
                                     a->items.size() == 5 &&
                                     a->items[1].number == -25.0 &&
                                     a->items[2].str == "x\ty" &&
                                     a->items[3].boolean &&
                                     a->items[4].type == JsonValue::NUL);
    const JsonValue *c = v.Path("b.c");
    check("json: \\u escape to utf-8 and dotted path",
          c && c->str == "caf\xC3\xA9");
    check("json: typed lookups with defaults",
          v.String("missing", "dflt") == "dflt" && v.Number("d", 7) == 7);
    const char *pair = "\"\\ud835\\udd0a\"";
    check("json: surrogate pair (fraktur G)",
          Json::Parse(pair, strlen(pair), v) && v.str == "\xF0\x9D\x94\x8A");
    const char *bad[] = {"{\"a\":}", "[1,]", "{\"a\" 1}", "\"abc", "tru",
                         "[\"\\ud835\"]", "01x", "{} {}", "", "[\"a\n\"]"};
    bool allFail = true;
    for (const char *b : bad)
      if (Json::Parse(b, strlen(b), v, &err))
        allFail = false;
    check("json: malformed inputs fail", allFail);
    check("json: error mentions the offset",
          !Json::Parse("[1,]", 4, v, &err) && err.find("byte") != std::string::npos);
    std::string deep(Json::kMaxDepth + 5, '[');
    deep += std::string(Json::kMaxDepth + 5, ']');
    check("json: too deep fails cleanly",
          !Json::Parse(deep.data(), deep.size(), v));
    check("json: null input", !Json::Parse(nullptr, 0, v));
  }

  // --- 16. Zotero API ---
  {
    ZoteroConfig c;
    std::string cfg = "# my key\nkey = AbC123xyz\r\nuser= 1234567 \n"
                      "wifi=2\nselftest = 2\n";
    check("zotero: config parses", ZoteroApi::ParseConfig(cfg, c) &&
                                       c.apiKey == "AbC123xyz" &&
                                       c.userId == "1234567" &&
                                       c.wifiProfile == 2 && c.selfTest == 2);
    check("zotero: bad key characters are rejected",
          !ZoteroApi::ParseConfig("key=abc def!\nuser=1", c) &&
              c.apiKey.empty());
    check("zotero: missing user is invalid",
          !ZoteroApi::ParseConfig("key=abc", c));
    ZoteroApi::ParseConfig("key=K1\nuser=42", c);
    check("zotero: attachments url",
          ZoteroApi::AttachmentsUrl(c, 100, 100) ==
              "https://api.zotero.org/users/42/items?itemType=attachment"
              "&format=json&start=100&limit=100");
    check("zotero: file url", ZoteroApi::FileUrl(c, "ABCD1234") ==
                                  "https://api.zotero.org/users/42/items/"
                                  "ABCD1234/file");
    std::vector<std::string> h = ZoteroApi::Headers(c);
    check("zotero: headers carry version and key",
          h.size() == 2 && h[0] == "Zotero-API-Version: 3" &&
              h[1] == "Zotero-API-Key: K1");

    // Shaped like the Web API's attachment listing.
    const char *atts =
        "[{\"key\":\"EP1\",\"version\":119,\"links\":{\"enclosure\":"
        "{\"type\":\"application/epub+zip\",\"length\":61808297}},"
        "\"data\":{\"key\":\"EP1\",\"version\":119,\"itemType\":\"attachment\","
        "\"title\":\"EPUB\",\"parentItem\":\"BK1\",\"linkMode\":\"imported_url\","
        "\"contentType\":\"application/epub+zip\",\"filename\":\"Gray - Numbers.epub\","
        "\"md5\":\"930564dfe077c9cf72f2694b7d0d7a86\"}},"
        "{\"key\":\"PD1\",\"data\":{\"key\":\"PD1\",\"itemType\":\"attachment\","
        "\"contentType\":\"application/pdf\",\"filename\":\"x.pdf\"}},"
        "{\"key\":\"EP2\",\"data\":{\"key\":\"EP2\",\"itemType\":\"attachment\","
        "\"contentType\":\"application/octet-stream\",\"filename\":\"Y.EPUB\"}},"
        "{\"key\":\"NT1\",\"data\":{\"key\":\"NT1\",\"itemType\":\"note\"}}]";
    std::vector<ZoteroAttachment> a;
    check("zotero: attachments parse (notes skipped)",
          ZoteroApi::ParseAttachments(atts, a) && a.size() == 3);
    check("zotero: attachment fields",
          a.size() == 3 && a[0].key == "EP1" && a[0].parentKey == "BK1" &&
              a[0].size == 61808297LL && a[0].version == 119 &&
              a[0].md5 == "930564dfe077c9cf72f2694b7d0d7a86" &&
              a[0].IsEpub() && !a[1].IsEpub() && a[1].size == -1);
    check("zotero: .EPUB file name counts as epub", a.size() == 3 && a[2].IsEpub());
    check("zotero: non-array body fails",
          !ZoteroApi::ParseAttachments("{\"message\":\"Forbidden\"}", a));

    const char *items =
        "[{\"key\":\"BK1\",\"data\":{\"key\":\"BK1\",\"version\":5,\"itemType\":\"book\","
        "\"title\":\"Numbers\",\"date\":\"1903\",\"collections\":[\"C1\"],"
        "\"creators\":[{\"creatorType\":\"author\",\"firstName\":\"George\","
        "\"lastName\":\"Gray\"}]}},"
        "{\"key\":\"BK2\",\"data\":{\"key\":\"BK2\",\"title\":\"Two\",\"creators\":["
        "{\"creatorType\":\"editor\",\"lastName\":\"Ed\"},"
        "{\"creatorType\":\"author\",\"lastName\":\"Levine\"},"
        "{\"creatorType\":\"author\",\"lastName\":\"Milgrom\"}]}},"
        "{\"key\":\"BK3\",\"data\":{\"key\":\"BK3\",\"creators\":["
        "{\"creatorType\":\"author\",\"name\":\"EBSCO\"},{\"lastName\":\"B\"},"
        "{\"lastName\":\"C\"}]}}]";
    std::vector<ZoteroItem> it;
    check("zotero: items parse", ZoteroApi::ParseItems(items, it) && it.size() == 3);
    check("zotero: item fields",
          it.size() == 3 && it[0].title == "Numbers" && it[0].date == "1903" &&
              it[0].creators == "Gray" && it[0].collections.size() == 1 &&
              it[0].collections[0] == "C1");
    check("zotero: creator summaries",
          it.size() == 3 && it[1].creators == "Levine and Milgrom" &&
              it[2].creators == "EBSCO et al.");

    const char *cols =
        "[{\"key\":\"C1\",\"meta\":{\"numItems\":7},\"data\":{\"key\":\"C1\","
        "\"name\":\"Hermeneutics\",\"parentCollection\":false}},"
        "{\"key\":\"C2\",\"data\":{\"key\":\"C2\",\"name\":\"Sub\","
        "\"parentCollection\":\"C1\"}}]";
    std::vector<ZoteroCollection> co;
    check("zotero: collections parse",
          ZoteroApi::ParseCollections(cols, co) && co.size() == 2 &&
              co[0].numItems == 7 && co[0].parentKey.empty() &&
              co[1].parentKey == "C1");

    // Attachments of a trashed parent are dropped (the parent is missing
    // from the top-level items); standalone ones stay.
    std::vector<ZoteroAttachment> lib(3);
    lib[0].key = "A1"; lib[0].parentKey = "BK1";  // parent present
    lib[1].key = "A2"; lib[1].parentKey = "GONE"; // parent in the trash
    lib[2].key = "A3";                            // standalone
    ZoteroApi::KeepInLibrary(it, lib);
    check("zotero: attachments of trashed parents are dropped",
          lib.size() == 2 && lib[0].key == "A1" && lib[1].key == "A3");

    std::string hdr = "HTTP/1.1 200 OK\r\nTotal-Results: 237\r\n"
                      "last-modified-version: 206\r\nX: y\r\n";
    check("zotero: headers are read case-insensitively",
          ZoteroApi::HeaderInt(hdr, "Total-Results", -1) == 237 &&
              ZoteroApi::HeaderInt(hdr, "Last-Modified-Version", 0) == 206 &&
              ZoteroApi::HeaderInt(hdr, "Missing", -1) == -1 &&
              ZoteroApi::Header(hdr, "X") == "y");
  }

  // 17. Zotero shelf
  {
    std::string t, c, y;
    Shelf::FromFilename("Austen - 2002 - Pride and Prejudice.epub", t, c, y);
    check("shelf: title from a Zotero file name",
          t == "Pride and Prejudice" && c == "Austen" && y == "2002");
    Shelf::FromFilename("books/Smith - A Tale - Part 2.EPUB", t, c, y);
    check("shelf: file name without a year",
          t == "A Tale - Part 2" && c == "Smith" && y.empty());
    Shelf::FromFilename("plain.epub", t, c, y);
    check("shelf: plain file name", t == "plain" && c.empty() && y.empty());
    check("shelf: years", Shelf::Year("2013-05-01") == "2013" &&
                              Shelf::Year("May 1992") == "1992" &&
                              Shelf::Year("12345") == "" &&
                              Shelf::Year("") == "");
    check("shelf: local paths",
          Shelf::LocalPath("ABCD2345") == "books/zotero-ABCD2345.epub" &&
              Shelf::KeyFromPath("books/zotero-ABCD2345.epub") == "ABCD2345" &&
              Shelf::KeyFromPath("books/zotero-.epub") == "" &&
              Shelf::KeyFromPath("books/zotero-a b.epub") == "" &&
              Shelf::KeyFromPath("books/other.epub") == "");
    check("shelf: sizes", Shelf::FormatSize(-1) == "" &&
                              Shelf::FormatSize(1) == "1 KB" &&
                              Shelf::FormatSize(222505) == "218 KB" &&
                              Shelf::FormatSize(61808297) == "58.9 MB");

    std::vector<ZoteroCollection> cols(2);
    cols[0].key = "COLLZZZ1"; cols[0].name = "Zeta";
    cols[1].key = "COLLAAA1"; cols[1].name = "Alpha";
    std::vector<ZoteroItem> items(2);
    items[0].key = "ITEM0001"; items[0].title = "The Zebra Book";
    items[0].creators = "Ng"; items[0].date = "2001-02-03";
    items[0].collections.push_back("COLLAAA1");
    items[1].key = "ITEM0002"; items[1].title = "Middle";
    std::vector<ZoteroAttachment> epubs(3);
    epubs[0].key = "ATT00001"; epubs[0].parentKey = "ITEM0001";
    epubs[0].md5 = "x"; epubs[0].size = 10;
    epubs[1].key = "ATT00002"; epubs[1].parentKey = "ITEM0002";
    epubs[2].key = "ATT00003";
    epubs[2].filename = "Lee - 1999 - An Apple.epub";
    ZoteroShelf sh = Shelf::Build(cols, items, epubs, 42);
    check("shelf: books sorted by title, ignoring articles",
          sh.books.size() == 3 && sh.books[0].title == "An Apple" &&
              sh.books[1].title == "Middle" &&
              sh.books[2].title == "The Zebra Book");
    check("shelf: details come from the parent item",
          sh.books[2].creators == "Ng" && sh.books[2].year == "2001" &&
              sh.books[2].Uploaded() && !sh.books[1].Uploaded() &&
              sh.books[0].creators == "Lee");
    check("shelf: collections sorted by name",
          sh.collections[0].name == "Alpha" && sh.version == 42);
    std::vector<int> f = Shelf::Filter(sh, 0);
    check("shelf: collection filter",
          f.size() == 1 && sh.books[f[0]].key == "ATT00001" &&
              Shelf::Filter(sh, -1).size() == 3 &&
              Shelf::Filter(sh, 99).size() == 3);

    sh.books[0].title = "Tab\there\nnewline";
    ZoteroShelf back;
    bool ok = Shelf::Parse(Shelf::Serialize(sh), back);
    check("shelf: the cache round-trips",
          ok && back.version == 42 && back.books.size() == 3 &&
              back.collections.size() == 2 &&
              back.books[0].title == "Tab here newline" &&
              back.books[2].collections.size() == 1 &&
              back.books[2].size == 10 && back.books[2].md5 == "x" &&
              back.books[1].size == -1);
    // Page-image EPUBs: under one character of text per KB of file.
    const long long big = 61808297; // a 59 MB scan
    check("shelf: a scan with a title page only is page images",
          Shelf::ClassifyFulltext("{\"content\":\"Numbers\",\"indexedChars\":580,"
                                  "\"totalChars\":580}", big) == FORMAT_IMAGES);
    check("shelf: a book with text is text",
          Shelf::ClassifyFulltext("{\"content\":\"x\",\"totalChars\":568606}",
                                  1716194) == FORMAT_TEXT);
    check("shelf: content counts when totalChars is missing",
          Shelf::ClassifyFulltext("{\"content\":\"" + std::string(2000, 'a') + "\"}",
                                  1716194) == FORMAT_TEXT &&
              Shelf::ClassifyFulltext("{\"content\":\"abc\"}", 1716194) ==
                  FORMAT_IMAGES);
    check("shelf: unreadable replies are unknown",
          Shelf::ClassifyFulltext("", big) == FORMAT_UNKNOWN &&
              Shelf::ClassifyFulltext("[1]", big) == FORMAT_UNKNOWN &&
              Shelf::ClassifyFulltext("{\"x\":1}", big) == FORMAT_UNKNOWN);
    check("shelf: the reply limit covers the threshold",
          Shelf::FulltextLimit(big) > (size_t)Shelf::MinTextChars(big) &&
              Shelf::MinTextChars(0) == 64 && Shelf::MinTextChars(-1) == 64);

    ZoteroShelf older = sh, newer = sh;
    older.books[2].format = FORMAT_IMAGES;
    older.books[2].formatVersion = older.books[2].version;
    older.books[1].format = FORMAT_TEXT;
    older.books[1].formatVersion = older.books[1].version;
    newer.books[1].version += 1; // the file changed: check it again
    Shelf::CarryFormats(older, newer);
    check("shelf: formats carry over only for unchanged files",
          newer.books[2].ImagesOnly() && newer.books[1].format == FORMAT_UNKNOWN &&
              newer.books[0].format == FORMAT_UNKNOWN);
    ZoteroShelf back2;
    check("shelf: the cache keeps formats",
          Shelf::Parse(Shelf::Serialize(older), back2) &&
              back2.books[2].ImagesOnly() &&
              back2.books[2].formatVersion == older.books[2].version &&
              back2.books[0].formatVersion == -1);

    std::string cut = Shelf::Serialize(sh);
    cut.resize(cut.size() - 4); // no END line
    check("shelf: a cut-off cache is rejected",
          !Shelf::Parse(cut, back) && back.books.empty());
    check("shelf: other files are rejected",
          !Shelf::Parse("", back) && !Shelf::Parse("hello\nEND\n", back));
  }

  // 18. EPUB CFIs and reading positions
  {
    EpubCfi c;
    check("cfi: Zotero's point form",
          Cfi::Parse("/6/16!/4/2/2/4/6/28/2/1:0", c) && c.spineStep == 6 &&
              c.itemref == 7 && c.path.size() == 8 && c.path[5] == 28 &&
              c.path.back() == 1 && c.offset == 0);
    check("cfi: Zotero's range form starts at its start",
          Cfi::Parse("\"/6/4!/4,/122:0,/122:1\"", c) && c.itemref == 1 &&
              c.path.size() == 2 && c.path[1] == 122 && c.offset == 0);
    check("cfi: wrapper and id assertions",
          Cfi::Parse("epubcfi(/6/14[ch6]!/4[body]/2/1:5)", c) &&
              c.itemref == 6 && c.path.size() == 3 && c.offset == 5);
    check("cfi: chapter only", Cfi::Parse("/6/4!", c) && c.path.empty());
    check("cfi: bad ones are refused",
          !Cfi::Parse("", c) && !Cfi::Parse("/6/16", c) &&
              !Cfi::Parse("/6/15!/4", c) && !Cfi::Parse("/6/16!/0", c) &&
              !Cfi::Parse("abc", c) && !Cfi::Parse("/6/16!/4:x", c) &&
              !Cfi::Parse("/6/4!/4,/1:0", c) && !Cfi::Parse("2", c));
    EpubCfi f;
    f.itemref = 7;
    f.path = {4, 6, 4, 3};
    f.offset = 1;
    check("cfi: format", Cfi::Format(f) == "/6/16!/4/6/4/3:1");
    f.path = {4, 2};
    check("cfi: no offset on an element", Cfi::Format(f) == "/6/16!/4/2");

    const char *x =
        "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
        "<head><title>T</title><style>p{}</style></head><body>"
        "<h1>Head</h1><p>aaaa bbbb</p><div><p>cccc</p>"
        "<p>dddd <b>eeee</b> ffff</p></div></body></html>";
    size_t xl = strlen(x); // 28 letters in the body
    auto near = [](double a, double b) { return a > b - 1e-9 && a < b + 1e-9; };
    check("cfi: to fraction, start of the chapter",
          near(Cfi::ToFraction(x, xl, {4, 2, 1}, 0), 0.0));
    check("cfi: to fraction, an offset inside text",
          near(Cfi::ToFraction(x, xl, {4, 4, 1}, 5), 8.0 / 28));
    check("cfi: to fraction, text after an inline element",
          near(Cfi::ToFraction(x, xl, {4, 6, 4, 3}, 1), 24.0 / 28));
    check("cfi: to fraction, an element",
          near(Cfi::ToFraction(x, xl, {4, 6}, 0), 12.0 / 28));
    check("cfi: a path the page lacks stops where it can",
          near(Cfi::ToFraction(x, xl, {4, 20, 1}, 0), 0.0));
    check("cfi: unreadable XHTML", Cfi::ToFraction("<p>", 3, {4}, 0) < 0);
    std::vector<int> path;
    int off = -1;
    check("cfi: from fraction finds the text",
          Cfi::FromFraction(x, xl, 24.0 / 28, path, off) &&
              path == std::vector<int>({4, 6, 4, 3}) && off == 1);
    check("cfi: from fraction at the start",
          Cfi::FromFraction(x, xl, 0, path, off) &&
              path == std::vector<int>({4, 2, 1}) && off == 0);
    check("cfi: from fraction past the end stays inside",
          Cfi::FromFraction(x, xl, 1.5, path, off) &&
              path == std::vector<int>({4, 6, 4, 3}) && off == 4);
    bool round = true;
    for (int i = 0; i < 28; i++) {
      Cfi::FromFraction(x, xl, i / 28.0, path, off);
      round = round && near(Cfi::ToFraction(x, xl, path, off), i / 28.0);
    }
    check("cfi: every letter survives the round trip", round);
    const char *empty = "<html><body><img src=\"a.jpg\"/></body></html>";
    check("cfi: a picture-only chapter",
          Cfi::FromFraction(empty, strlen(empty), 0.5, path, off) &&
              path == std::vector<int>({2}) &&
              near(Cfi::ToFraction(empty, strlen(empty), path, off), 0.0));

    std::map<std::string, std::pair<std::string, int>> remote;
    check("sync: EPUB positions from settings, not PDFs or others",
          PositionSync::ParseSettings(
              "{\"lastPageIndex_u_ABCD2345\":{\"value\":\"/6/16!/4/2/1:0\","
              "\"version\":41},\"lastPageIndex_u_PDF00001\":{\"value\":12,"
              "\"version\":3},\"tagColors\":{\"value\":[],\"version\":2},"
              "\"lastPageIndex_u_BAD\\\"KEY\":{\"value\":\"/6/2!\",\"version\":1}}",
              remote) &&
              remote.size() == 1 && remote["ABCD2345"].first == "/6/16!/4/2/1:0" &&
              remote["ABCD2345"].second == 41);
    std::map<std::string, std::pair<std::string, int>> junk;
    check("sync: bad settings JSON", !PositionSync::ParseSettings("[", junk));
    bool w = true;
    check("sync: key access",
          PositionSync::ParseKeyAccess(
              "{\"access\":{\"user\":{\"library\":true,\"write\":true}}}", w) &&
              w && PositionSync::ParseKeyAccess("{\"access\":{\"user\":{"
                                                "\"library\":true}}}", w) &&
              !w);
    check("sync: setting body",
          PositionSync::SettingBody("/6/4!/4/1:0", 7) ==
              "{\"value\":\"/6/4!/4/1:0\",\"version\":7}");

    SyncState st;
    PositionSync::Merge(st, remote);
    check("sync: a position Zotero has and PSPReader has not seen is used",
          PositionSync::TakeNewer(st, "ABCD2345") == "/6/16!/4/2/1:0" &&
              PositionSync::TakeNewer(st, "ABCD2345") == "" &&
              PositionSync::TakeNewer(st, "NONE0000") == "");
    check("sync: PSPReader's place is queued, Zotero's own is not",
          PositionSync::SetPending(st, "ABCD2345", "/6/18!/4/1:0") &&
              !PositionSync::SetPending(st, "ABCD2345", "/6/16!/4/2/1:0") &&
              st.books["ABCD2345"].pending.empty() &&
              PositionSync::SetPending(st, "ABCD2345", "/6/18!/4/1:0") &&
              !PositionSync::SetPending(st, "A B", "/6/4!") &&
              !PositionSync::SetPending(st, "ABCD2345", "bad\tcfi"));
    PositionSync::Sent(st, "ABCD2345", "/6/18!/4/1:0", 45);
    check("sync: our own write is not news",
          st.books["ABCD2345"].pending.empty() &&
              PositionSync::TakeNewer(st, "ABCD2345") == "");
    remote["ABCD2345"] = std::make_pair(std::string("/6/20!/4/1:0"), 50);
    PositionSync::Merge(st, remote);
    PositionSync::SetPending(st, "ABCD2345", "/6/18!/4/3:0");
    check("sync: a newer Zotero position wins over an unsent one",
          PositionSync::TakeNewer(st, "ABCD2345") == "/6/20!/4/1:0" &&
              st.books["ABCD2345"].pending.empty());
    PositionSync::Sent(st, "ABCD2345", "/6/22!/4/1:0", 999); // bad belief
    remote["ABCD2345"] = std::make_pair(std::string("/6/24!/4/1:0"), 60);
    PositionSync::Merge(st, remote);
    check("sync: Zotero's listing is the truth, even below a stale version",
          st.books["ABCD2345"].remoteVersion == 60 &&
              PositionSync::TakeNewer(st, "ABCD2345") == "/6/24!/4/1:0");

    st.canWrite = st.accessKnown = true;
    PositionSync::SetPending(st, "WXYZ6789", "/6/8!/4/1:3");
    SyncState back;
    check("sync: the state file round-trips",
          PositionSync::Parse(PositionSync::Serialize(st), back) &&
              back.canWrite && back.accessKnown && back.books.size() == 2 &&
              back.books["ABCD2345"].remoteVersion == 60 &&
              back.books["ABCD2345"].seenVersion == 60 &&
              back.books["WXYZ6789"].pending == "/6/8!/4/1:3");
    std::string cutState = PositionSync::Serialize(st);
    cutState.resize(cutState.size() - 4);
    check("sync: a cut-off state file is refused",
          !PositionSync::Parse(cutState, back) && back.books.empty() &&
              !PositionSync::Parse("x\nEND\n", back));
  }

  // 19. Calibre content server
  {
    CalibreConfig c;
    check("calibre: host and port",
          CalibreApi::ParseConfig("# my server\nserver = 192.168.1.20\n"
                                  "port = 8081\nusername = reader\n"
                                  "password = p:w d\nwifi = 2\n",
                                  c) &&
              c.baseUrl == "http://192.168.1.20:8081" &&
              c.username == "reader" && c.password == "p:w d" &&
              c.wifiProfile == 2 && c.library.empty());
    check("calibre: calibre's port by default",
          CalibreApi::ParseConfig("server = books.local", c) &&
              c.baseUrl == "http://books.local:8080");
    check("calibre: a URL with a path is kept",
          CalibreApi::ParseConfig("server = https://example.org/calibre/\n"
                                  "library = Calibre Library",
                                  c) &&
              c.baseUrl == "https://example.org/calibre" &&
              c.library == "Calibre Library");
    check("calibre: host:port",
          CalibreApi::ParseConfig("server=10.0.0.5:9000", c) &&
              c.baseUrl == "http://10.0.0.5:9000");
    check("calibre: no server or a bad one is refused",
          !CalibreApi::ParseConfig("username = x", c) &&
              !CalibreApi::ParseConfig("server = ftp://x", c) &&
              !CalibreApi::ParseConfig("server = a b", c) && !c.Valid());

    CalibreApi::ParseConfig("server = 10.0.0.5:8080\nusername = u\n"
                            "password = p",
                            c);
    check("calibre: URLs",
          CalibreApi::SearchUrl(c, "Calibre_Library", 200, 100) ==
                  "http://10.0.0.5:8080/ajax/search/Calibre_Library?query="
                  "formats%3AEPUB&sort=sort&sort_order=asc&num=100&"
                  "offset=200" &&
              CalibreApi::BooksUrl(c, "lib", {1, 22}) ==
                  "http://10.0.0.5:8080/ajax/books/lib?ids=1,22" &&
              CalibreApi::DownloadUrl(c, "my lib", 7) ==
                  "http://10.0.0.5:8080/get/EPUB/7/my%20lib" &&
              CalibreApi::GetPositionUrl(c, "lib", 7) ==
                  "http://10.0.0.5:8080/book-get-last-read-position/lib/"
                  "7-EPUB" &&
              CalibreApi::SetPositionUrl(c, "lib", 7) ==
                  "http://10.0.0.5:8080/book-set-last-read-position/lib/7/"
                  "EPUB");
    std::vector<std::string> h = CalibreApi::Headers(c);
    check("calibre: the login goes in as a login entry",
          h.size() == 1 && h[0] == std::string(kLoginHeader) + "u:p");
    CalibreConfig anon;
    CalibreApi::ParseConfig("server = x", anon);
    check("calibre: no login without a username",
          CalibreApi::Headers(anon).empty());

    const char *info = "{\"library_map\":{\"Calibre_Library\":\"Calibre "
                       "Library\",\"Papers\":\"Papers\"},"
                       "\"default_library\":\"Calibre_Library\"}";
    std::string lib, err;
    check("calibre: the default library",
          CalibreApi::PickLibrary(info, "", lib, err) &&
              lib == "Calibre_Library");
    check("calibre: a library by name or id, any case",
          CalibreApi::PickLibrary(info, "calibre library", lib, err) &&
              lib == "Calibre_Library" &&
              CalibreApi::PickLibrary(info, "PAPERS", lib, err) &&
              lib == "Papers");
    check("calibre: a missing library is reported",
          !CalibreApi::PickLibrary(info, "Novels", lib, err) &&
              err.find("Novels") != std::string::npos &&
              !CalibreApi::PickLibrary("[1]", "", lib, err));

    std::vector<int> ids;
    int total = 0;
    check("calibre: search page",
          CalibreApi::ParseSearch("{\"total_num\":3,\"sort_order\":\"asc\","
                                  "\"book_ids\":[5,2,9],\"offset\":0}",
                                  ids, total) &&
              total == 3 && ids.size() == 3 && ids[0] == 5 && ids[2] == 9);
    check("calibre: a bad search reply is refused",
          !CalibreApi::ParseSearch("{\"total_num\":1}", ids, total));

    const char *books =
        "{\"5\":{\"title\":\"A Synthetic Tale\",\"authors\":[\"Ann Writer\"],"
        "\"formats\":[\"EPUB\",\"PDF\"],\"pubdate\":\"1938-04-01T00:00:00+00:00\","
        "\"last_modified\":\"2026-01-02T03:04:05+00:00\",\"tags\":[\"Fiction\","
        "\"Space\"],\"format_metadata\":{\"epub\":{\"size\":200751}}},"
        "\"2\":{\"title\":\"\",\"authors\":[\"A\",\"B\"],\"formats\":[\"epub\"],"
        "\"pubdate\":\"0101-01-01T00:00:00+00:00\",\"tags\":[\"fiction\","
        "\"Fiction\"]},"
        "\"9\":{\"title\":\"Only a PDF\",\"formats\":[\"PDF\"]}}";
    std::vector<ZoteroBook> list;
    std::vector<ZoteroCollection> tags;
    bool ok = CalibreApi::ParseBooks(books, {5, 2, 9, 11}, list, tags);
    check("calibre: books with an EPUB, in search order",
          ok && list.size() == 2 && list[0].key == "5" && list[1].key == "2");
    check("calibre: book details",
          ok && list.size() == 2 && list[0].title == "A Synthetic Tale" &&
              list[0].creators == "Ann Writer" && list[0].year == "1938" &&
              list[0].size == 200751 && list[0].Uploaded() &&
              list[1].title == "Untitled" && list[1].creators == "A and B" &&
              list[1].year.empty() && list[1].size == -1);
    ZoteroShelf shelf = CalibreApi::MakeShelf(list, tags);
    check("calibre: tags become the L/R collections",
          shelf.collections.size() == 3 &&
              shelf.collections[0].name == "Fiction" &&
              shelf.collections[2].name == "Space" &&
              Shelf::Filter(shelf, 0).size() == 2 &&
              Shelf::Filter(shelf, 2).size() == 1);

    check("calibre: local paths",
          CalibreApi::LocalPath(42) == "books/calibre-42.epub" &&
              CalibreApi::IdFromPath("books/calibre-42.epub") == 42 &&
              CalibreApi::IdFromPath("calibre-7.epub") == 7 &&
              CalibreApi::IdFromPath("books/zotero-ABCD2345.epub") == -1 &&
              CalibreApi::IdFromPath("books/calibre-.epub") == -1 &&
              CalibreApi::IdFromPath("books/calibre-4x.epub") == -1);

    std::vector<CalibrePosition> pos;
    ok = CalibreApi::ParsePositions(
        "{\"5:EPUB\":[{\"device\":\"PSPReader\",\"cfi\":\"epubcfi(/4/2/4/1:0)\","
        "\"epoch\":300.5,\"pos_frac\":0.1,\"format\":\"EPUB\",\"user\":null},"
        "{\"device\":\"browser-abc\",\"cfi\":\"epubcfi(/8/2/4/2/1:7)\","
        "\"epoch\":200,\"pos_frac\":0.25},"
        "{\"device\":\"phone\",\"cfi\":\"epubcfi(/10/2/4)\",\"epoch\":250,"
        "\"pos_frac\":0.3}]}",
        pos);
    const CalibrePosition *n =
        ok ? CalibreApi::Newest(pos, CalibreApi::kDevice) : nullptr;
    check("calibre: the newest position from another device",
          ok && pos.size() == 3 && n && n->device == "phone" &&
              n->epoch == 250 && n->fraction == 0.3 &&
              CalibreApi::NewestEpoch(pos) == 300.5);
    check("calibre: no positions",
          CalibreApi::ParsePositions("{}", pos) && pos.empty() &&
              !CalibreApi::Newest(pos, "x"));

    check("calibre: its CFIs become PSPReader's",
          CalibreApi::ToPspCfi("epubcfi(/8/2/4/2/1:7)") == "/6/8!/4/2/1:7" &&
              CalibreApi::ToPspCfi("epubcfi(/10/2[html]/4[body]/6)") ==
                  "/6/10!/4/6" &&
              CalibreApi::ToPspCfi("epubcfi(/6)") == "/6/6!" &&
              CalibreApi::ToPspCfi("epubcfi(/8/2/4/1:3@50:50)") ==
                  "/6/8!/4/1:3");
    check("calibre: CFIs it cannot use are refused",
          CalibreApi::ToPspCfi("").empty() &&
              CalibreApi::ToPspCfi("/6/8!/4").empty() &&
              CalibreApi::ToPspCfi("epubcfi(/7/2/4)").empty() &&
              CalibreApi::ToPspCfi("epubcfi(/8/4/4)").empty());
    check("calibre: PSPReader's CFIs become calibre's",
          CalibreApi::FromPspCfi("/6/16!/4/2/2/1:12") ==
                  "epubcfi(/16/2/4/2/2/1:12)" &&
              CalibreApi::FromPspCfi("/6/4!/4/6") == "epubcfi(/4/2/4/6)" &&
              CalibreApi::FromPspCfi("/6/4!") == "epubcfi(/4)" &&
              CalibreApi::FromPspCfi("junk").empty());
    check("calibre: CFIs survive the round trip",
          CalibreApi::ToPspCfi(CalibreApi::FromPspCfi("/6/12!/4/8/3:40")) ==
              "/6/12!/4/8/3:40");
    check("calibre: the position to send",
          CalibreApi::PositionJson("epubcfi(/8/2/4/1:0)", 0.25) ==
                  "{\"device\":\"PSPReader\",\"cfi\":\"epubcfi(/8/2/4/1:0)\","
                  "\"pos_frac\":0.2500}" &&
              CalibreApi::PositionJson("a\"b", -1).find("a\\\"b") !=
                  std::string::npos);
  }

  printf("\n%d passed, %d failed\n", passes, failures);

  bool doFuzz = argc > 1 && strcmp(argv[1], "--fuzz") == 0;
  if (doFuzz)
    fuzz(argc > 2 ? atoi(argv[2]) : 20000);

  return failures == 0 ? 0 : 1;
}
