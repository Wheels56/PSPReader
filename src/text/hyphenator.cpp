#include "hyphenator.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace {

// Decodes one UTF-8 code point at s (len bytes available). Returns the
// number of bytes used (>= 1); malformed input yields U+FFFD.
int DecodeUtf8(const unsigned char *s, int len, uint32_t *cp) {
  unsigned char c = s[0];
  if (c < 0x80) {
    *cp = c;
    return 1;
  }
  int n = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 0;
  if (n == 0 || n > len) {
    *cp = 0xFFFD;
    return 1;
  }
  uint32_t v = c & (0x3F >> (n - 1));
  for (int k = 1; k < n; k++) {
    if ((s[k] & 0xC0) != 0x80) {
      *cp = 0xFFFD;
      return 1;
    }
    v = (v << 6) | (s[k] & 0x3F);
  }
  *cp = v;
  return n;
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

bool IsLetter(uint32_t cp) {
  if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z'))
    return true;
  if (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7)
    return true; // Latin-1 letters, Latin Extended-A/B
  if (cp >= 0x370 && cp <= 0x3FF)
    return true; // Greek
  if (cp >= 0x400 && cp <= 0x52F)
    return true; // Cyrillic
  return false;
}

uint32_t ToLower(uint32_t cp) {
  if (cp >= 'A' && cp <= 'Z')
    return cp + 32;
  if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7)
    return cp + 32;
  if (cp >= 0x100 && cp <= 0x17F && (cp & 1) == 0)
    return cp + 1; // Latin Extended-A pairs (approximation)
  if (cp >= 0x410 && cp <= 0x42F)
    return cp + 32;
  if (cp >= 0x400 && cp <= 0x40F)
    return cp + 80;
  if (cp >= 0x391 && cp <= 0x3A9)
    return cp + 32;
  return cp;
}

struct LangInfo {
  const char *code;
  int leftMin, rightMin;
};

// Minimum fragment lengths from each language's hyph-utf8 metadata.
const LangInfo kLanguages[] = {
    {"en", 2, 3}, {"de", 2, 2}, {"fr", 2, 2}, {"es", 2, 2},
    {"ru", 2, 2}, {"it", 2, 2}, {"pt", 2, 3},
};

const int kMaxWordCp = 64;

} // namespace

Hyphenator::Hyphenator() : maxPatternLen(0), leftMin(2), rightMin(3) {
  language[0] = '\0';
}

void Hyphenator::Unload() {
  buf.clear();
  buf.shrink_to_fit();
  keys.clear();
  keys.shrink_to_fit();
  maxPatternLen = 0;
  language[0] = '\0';
}

bool Hyphenator::LoadForLanguage(const char *lang, const char *dir) {
  char code[3] = {'e', 'n', 0};
  if (lang && isalpha((unsigned char)lang[0]) &&
      isalpha((unsigned char)lang[1])) {
    code[0] = (char)tolower((unsigned char)lang[0]);
    code[1] = (char)tolower((unsigned char)lang[1]);
  }
  if (IsLoaded() && strcmp(language, code) == 0)
    return true;
  for (const LangInfo &li : kLanguages) {
    if (strcmp(li.code, code) == 0) {
      char path[128];
      snprintf(path, sizeof(path), "%s/%s.pat", dir, li.code);
      if (Load(path, li.leftMin, li.rightMin)) {
        snprintf(language, sizeof(language), "%s", li.code);
        return true;
      }
      return false;
    }
  }
  Unload();
  return false;
}

bool Hyphenator::Load(const char *path, int lmin, int rmin) {
  Unload();
  FILE *f = fopen(path, "rb");
  if (!f)
    return false;
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size <= 0 || size > 4 * 1024 * 1024) {
    fclose(f);
    return false;
  }
  std::vector<char> text((size_t)size + 1);
  size_t got = fread(text.data(), 1, (size_t)size, f);
  fclose(f);
  text[got] = '\0';

  // Each pattern like "a1b2c" becomes "abc\0" + "01200\0" (one digit
  // before each letter plus one after the last).
  buf.reserve(got * 2);
  const char *p = text.data();
  while (*p) {
    while (*p && isspace((unsigned char)*p))
      p++;
    if (!*p)
      break;
    if (*p == '%') { // comment line
      while (*p && *p != '\n')
        p++;
      continue;
    }
    char letters[96];
    char digits[48];
    int nl = 0, nd = 0, ncp = 0;
    digits[0] = '0';
    while (*p && !isspace((unsigned char)*p)) {
      if (*p >= '0' && *p <= '9') {
        if (ncp < 47)
          digits[ncp] = *p;
        p++;
        continue;
      }
      uint32_t cp;
      int n = DecodeUtf8((const unsigned char *)p, (int)strlen(p), &cp);
      if (nl + n < 95 && ncp < 46) {
        memcpy(letters + nl, p, n);
        nl += n;
        ncp++;
        digits[ncp] = '0';
      }
      p += n;
    }
    nd = ncp + 1;
    if (ncp == 0)
      continue;
    letters[nl] = '\0';
    digits[nd] = '\0';
    keys.push_back((uint32_t)buf.size());
    buf.insert(buf.end(), letters, letters + nl + 1);
    buf.insert(buf.end(), digits, digits + nd + 1);
    maxPatternLen = std::max(maxPatternLen, ncp);
  }
  const char *base = buf.data();
  std::sort(keys.begin(), keys.end(), [base](uint32_t a, uint32_t b) {
    return strcmp(base + a, base + b) < 0;
  });
  leftMin = lmin;
  rightMin = rmin;
  return !keys.empty();
}

const char *Hyphenator::Lookup(const char *key, int keyLen) const {
  const char *base = buf.data();
  int lo = 0, hi = (int)keys.size() - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    const char *s = base + keys[mid];
    int c = strncmp(s, key, keyLen);
    if (c == 0)
      c = s[keyLen] == '\0' ? 0 : 1; // s is longer than key
    if (c == 0)
      return s + keyLen + 1; // digits follow the letters' terminator
    if (c < 0)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return nullptr;
}

int Hyphenator::Find(const char *word, int len, int *breaks,
                     int maxBreaks) const {
  if (!IsLoaded() || !word || len <= 0 || maxBreaks <= 0)
    return 0;

  const unsigned char *u = (const unsigned char *)word;
  // Find the letter core: skip leading and trailing punctuation.
  int start = 0;
  while (start < len) {
    uint32_t cp;
    int n = DecodeUtf8(u + start, len - start, &cp);
    if (IsLetter(cp))
      break;
    start += n;
  }
  int end = len;
  while (end > start) {
    int back = end - 1;
    while (back > start && (u[back] & 0xC0) == 0x80)
      back--;
    uint32_t cp;
    DecodeUtf8(u + back, end - back, &cp);
    if (IsLetter(cp))
      break;
    end = back;
  }
  if (end <= start)
    return 0;

  uint32_t cps[kMaxWordCp + 2];
  int offs[kMaxWordCp + 2];
  int ncp = 0;
  cps[ncp++] = '.';
  for (int i = start; i < end;) {
    uint32_t cp;
    int n = DecodeUtf8(u + i, end - i, &cp);
    if (!IsLetter(cp) || ncp > kMaxWordCp)
      return 0; // digits, apostrophes, hyphens, overlong: leave alone
    offs[ncp] = i;
    cps[ncp++] = ToLower(cp);
    i += n;
  }
  int letters = ncp - 1;
  cps[ncp++] = '.';
  if (letters < leftMin + rightMin)
    return 0;

  uint8_t points[kMaxWordCp + 4];
  memset(points, 0, sizeof(points));
  char key[kMaxWordCp * 4 + 4];
  for (int i = 0; i < ncp; i++) {
    int klen = 0;
    for (int l = 1; l <= maxPatternLen && i + l <= ncp; l++) {
      klen += EncodeUtf8(cps[i + l - 1], key + klen);
      const char *d = Lookup(key, klen);
      if (!d)
        continue;
      for (int k = 0; d[k] && k <= l; k++) {
        uint8_t v = (uint8_t)(d[k] - '0');
        if (v > points[i + k])
          points[i + k] = v;
      }
    }
  }

  // points[c + 1] is the value between letter c-1 and letter c (the
  // dotted array has '.' at index 0).
  int count = 0;
  for (int c = leftMin; c <= letters - rightMin && count < maxBreaks; c++) {
    if (points[c + 1] & 1)
      breaks[count++] = offs[c + 1];
  }
  return count;
}
