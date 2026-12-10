#include "script_runs.h"

namespace ScriptRuns {

uint32_t Decode(const char *s, int *len) {
  const unsigned char *u = (const unsigned char *)s;
  unsigned char c = u[0];
  if (c < 0x80) {
    *len = 1;
    return c;
  }
  int n;
  uint32_t cp;
  if ((c & 0xE0) == 0xC0) {
    n = 2;
    cp = c & 0x1F;
  } else if ((c & 0xF0) == 0xE0) {
    n = 3;
    cp = c & 0x0F;
  } else if ((c & 0xF8) == 0xF0) {
    n = 4;
    cp = c & 0x07;
  } else {
    *len = 1;
    return 0xFFFD;
  }
  for (int i = 1; i < n; i++) {
    if ((u[i] & 0xC0) != 0x80) { // also stops at NUL
      *len = 1;
      return 0xFFFD;
    }
    cp = (cp << 6) | (u[i] & 0x3F);
  }
  *len = n;
  return cp;
}

bool IsHebrew(uint32_t cp) {
  return (cp >= 0x0590 && cp <= 0x05FF) || (cp >= 0xFB1D && cp <= 0xFB4F);
}

bool IsFraktur(uint32_t cp) { return cp >= 0x1D504 && cp <= 0x1D59F; }

bool IsCjk(uint32_t cp) {
  return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) ||
         (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFFEF) ||
         (cp >= 0x20000 && cp <= 0x2FFFF);
}

bool IsNeutral(uint32_t cp) {
  if (cp < 0x80) {
    bool alnum = (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
                 (cp >= 'a' && cp <= 'z');
    return !alnum;
  }
  // General punctuation, Latin-1 punctuation and symbols, Hebrew
  // punctuation that sits between letters (maqaf, geresh, gershayim).
  return (cp >= 0x2000 && cp <= 0x206F) || (cp >= 0xA0 && cp <= 0xBF) ||
         cp == 0xD7 || cp == 0xF7 || cp == 0x05BE || cp == 0x05F3 ||
         cp == 0x05F4;
}

static int ScriptFor(uint32_t cp) {
  if (IsHebrew(cp))
    return SCRIPT_HEBREW;
  if (IsFraktur(cp))
    return SCRIPT_FRAKTUR;
  if (IsCjk(cp))
    return SCRIPT_CJK;
  return SCRIPT_EXTRA;
}

bool Split(const char *text, bool (*primaryHas)(uint32_t, void *), void *ctx,
           std::vector<ScriptRun> &runs) {
  runs.clear();
  if (!text)
    return false;
  // Fast path: plain ASCII is always in the primary font.
  bool ascii = true;
  for (const char *p = text; *p; p++)
    if ((unsigned char)*p >= 0x80) {
      ascii = false;
      break;
    }
  if (ascii)
    return false;

  struct Cp {
    int off, len, font;
    bool neutral;
    bool hebrewHas; // the Hebrew font has this neutral's glyph
  };
  std::vector<Cp> cps;
  bool any = false;
  for (int off = 0; text[off];) {
    int len;
    uint32_t cp = Decode(text + off, &len);
    // Noto Serif Hebrew has no ASCII punctuation but space and hyphen.
    bool hebrewHas = cp == ' ' || cp == '-' || cp == 0xA0 ||
                     (cp >= 0x200C && cp <= 0x2010) || IsHebrew(cp);
    Cp c = {off, len, SCRIPT_PRIMARY, IsNeutral(cp), hebrewHas};
    // Hebrew is always drawn with the Hebrew font, even when the primary
    // font happens to have the letters: only it is shaped right-to-left.
    if (IsHebrew(cp) && !c.neutral)
      c.font = SCRIPT_HEBREW;
    else if (!primaryHas(cp, ctx))
      c.font = ScriptFor(cp);
    // Combining marks follow their base letter's font.
    if (((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x0591 && cp <= 0x05C7)) &&
        !cps.empty() && !cps.back().neutral)
      c.font = cps.back().font;
    if (c.font != SCRIPT_PRIMARY && !c.neutral)
      any = true;
    cps.push_back(c);
    off += len;
  }
  if (!any)
    return false;

  // Neutral characters between two letters of the same script font join
  // that font's run.
  int n = (int)cps.size();
  for (int i = 0; i < n; i++) {
    if (!cps[i].neutral)
      continue;
    int a = i - 1, b = i + 1;
    while (a >= 0 && cps[a].neutral)
      a--;
    while (b < n && cps[b].neutral)
      b++;
    if (a >= 0 && b < n && cps[a].font == cps[b].font &&
        cps[a].font != SCRIPT_PRIMARY &&
        (cps[a].font != SCRIPT_HEBREW || cps[i].hebrewHas))
      cps[i].font = cps[a].font;
    else if (cps[i].font != SCRIPT_PRIMARY && cps[i].font != SCRIPT_EXTRA &&
             primaryHas(0x20, ctx))
      cps[i].font = SCRIPT_PRIMARY; // edge punctuation stays left-to-right
  }

  for (int i = 0; i < n; i++) {
    if (!runs.empty() && runs.back().font == cps[i].font) {
      runs.back().len += cps[i].len;
    } else {
      ScriptRun r = {cps[i].off, cps[i].len, cps[i].font};
      runs.push_back(r);
    }
  }
  return true;
}

bool IsRtlWord(const char *text) {
  if (!text)
    return false;
  bool heb = false;
  for (int off = 0; text[off];) {
    int len;
    uint32_t cp = Decode(text + off, &len);
    off += len;
    if (IsHebrew(cp) && cp >= 0x05D0)
      heb = true;
    else if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
             (cp >= 'a' && cp <= 'z') || (cp >= 0xC0 && cp <= 0x24F) ||
             (cp >= 0x370 && cp <= 0x3FF))
      return false;
  }
  return heb;
}

void VisualOrder(const char *text, const std::vector<ScriptRun> &runs,
                 std::vector<int> &order, std::vector<bool> &mirror) {
  int n = (int)runs.size();
  order.resize(n);
  mirror.assign(n, false);
  for (int i = 0; i < n; i++)
    order[i] = i;
  if (n < 3 || !IsRtlWord(text))
    return;
  int first = -1, last = -1;
  for (int i = 0; i < n; i++) {
    if (runs[i].font == SCRIPT_HEBREW) {
      if (first < 0)
        first = i;
      last = i;
    }
  }
  if (first < 0 || last - first < 2)
    return;
  for (int i = first; i <= last; i++) {
    order[i] = last - (i - first);
    mirror[order[i]] = runs[order[i]].font != SCRIPT_HEBREW;
  }
}

void MirrorBrackets(char *s) {
  for (; s && *s; s++) {
    switch (*s) {
    case '(': *s = ')'; break;
    case ')': *s = '('; break;
    case '[': *s = ']'; break;
    case ']': *s = '['; break;
    case '{': *s = '}'; break;
    case '}': *s = '{'; break;
    case '<': *s = '>'; break;
    case '>': *s = '<'; break;
    default: break;
    }
  }
}

} // namespace ScriptRuns
