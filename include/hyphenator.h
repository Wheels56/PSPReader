#pragma once

#include <stdint.h>
#include <vector>

// Liang/TeX pattern hyphenation (the algorithm behind TeX, LibreOffice and
// most e-readers). Patterns are the hyph-utf8 ".pat.txt" files shipped in
// hyph/<lang>.pat. Memory use is roughly the pattern file size plus 4 bytes
// per pattern; lookups are binary searches, no allocation per word.
class Hyphenator {
public:
  Hyphenator();

  // Loads patterns for a book language such as "en", "en-US" or "de-DE"
  // from hyph/<2-letter code>.pat. English is used when lang is empty.
  // Returns false (and stays unloaded) when there are no patterns.
  bool LoadForLanguage(const char *lang, const char *dir = "hyph");

  bool Load(const char *path, int leftMin, int rightMin);
  void Unload();
  bool IsLoaded() const { return !keys.empty(); }
  const char *Language() const { return language; }

  // Finds hyphenation points in a UTF-8 word. Leading/trailing
  // punctuation (quotes, commas...) is ignored; words containing digits
  // or inner punctuation are not hyphenated. Writes byte offsets into
  // `word` where it may be split (prefix = word[0, off) + '-') in
  // ascending order and returns how many were found.
  int Find(const char *word, int len, int *breaks, int maxBreaks) const;

private:
  std::vector<char> buf;       // "letters\0digits\0" records
  std::vector<uint32_t> keys;  // offsets of the letter strings, sorted
  int maxPatternLen;           // in code points
  int leftMin, rightMin;
  char language[8];

  const char *Lookup(const char *key, int keyLen) const;
};
