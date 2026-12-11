#include "epub_cfi.h"
#include "pugixml.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace {

// --- Parsing -------------------------------------------------------------

// "/4[id]/2" -> {4, 2}; ":12" after the last step goes to *offset.
bool ParseSteps(const std::string &s, std::vector<int> &steps, int *offset) {
  size_t i = 0;
  steps.clear();
  while (i < s.size()) {
    if (s[i] != '/')
      break;
    i++;
    if (i >= s.size() || !isdigit((unsigned char)s[i]))
      return false;
    long v = 0;
    while (i < s.size() && isdigit((unsigned char)s[i])) {
      v = v * 10 + (s[i] - '0');
      if (v > 1000000)
        return false;
      i++;
    }
    if (v <= 0)
      return false;
    steps.push_back((int)v);
    if (i < s.size() && s[i] == '[') { // id assertion
      size_t close = s.find(']', i);
      if (close == std::string::npos)
        return false;
      i = close + 1;
    }
  }
  if (i < s.size() && s[i] == ':') {
    if (!offset)
      return false;
    i++;
    long v = 0;
    if (i >= s.size() || !isdigit((unsigned char)s[i]))
      return false;
    while (i < s.size() && isdigit((unsigned char)s[i])) {
      v = v * 10 + (s[i] - '0');
      if (v > 100000000)
        return false;
      i++;
    }
    *offset = (int)v;
    // text assertions "[...]", temporal "~" or spatial "@" parts follow
    if (i < s.size() && s[i] != '[' && s[i] != '~' && s[i] != '@')
      return false;
    return !steps.empty();
  }
  return i == s.size() && !steps.empty();
}

// --- Text in the document -----------------------------------------------

bool IsSpace(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

// Characters counted: code points that are not white space.
long long CountChars(const char *s) {
  long long n = 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++)
    if ((*p & 0xC0) != 0x80 && !IsSpace(*p))
      n++;
  return n;
}

// Counted characters in the first `cps` code points of s.
long long CountCharsInPrefix(const char *s, long long cps) {
  long long n = 0, cp = 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p & 0xC0) == 0x80)
      continue;
    if (cp++ >= cps)
      break;
    if (!IsSpace(*p))
      n++;
  }
  return n;
}

long long CodePoints(const char *s) {
  long long n = 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++)
    if ((*p & 0xC0) != 0x80)
      n++;
  return n;
}

// The code point index of the `chars`-th counted character.
long long CodePointOfChar(const char *s, long long chars) {
  long long n = 0, cp = 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p & 0xC0) == 0x80)
      continue;
    if (!IsSpace(*p)) {
      if (n == chars)
        return cp;
      n++;
    }
    cp++;
  }
  return cp;
}

const char *LocalName(pugi::xml_node n) {
  const char *name = n.name();
  const char *colon = strrchr(name, ':');
  return colon ? colon + 1 : name;
}

bool IsText(pugi::xml_node n) {
  return n.type() == pugi::node_pcdata || n.type() == pugi::node_cdata;
}

bool Skipped(pugi::xml_node n) {
  const char *l = LocalName(n);
  return strcasecmp(l, "script") == 0 || strcasecmp(l, "style") == 0 ||
         strcasecmp(l, "head") == 0;
}

long long TextIn(pugi::xml_node n) {
  if (IsText(n))
    return CountChars(n.value());
  if (n.type() != pugi::node_element || Skipped(n))
    return 0;
  long long t = 0;
  for (pugi::xml_node c = n.first_child(); c; c = c.next_sibling())
    t += TextIn(c);
  return t;
}

// Counted characters before `target` in document order under `n`.
// Sets found when target is n or inside it.
long long Before(pugi::xml_node n, pugi::xml_node target, bool &found) {
  long long acc = 0;
  for (pugi::xml_node c = n.first_child(); c && !found; c = c.next_sibling()) {
    if (c == target) {
      found = true;
      break;
    }
    if (IsText(c))
      acc += CountChars(c.value());
    else if (c.type() == pugi::node_element && !Skipped(c))
      acc += Before(c, target, found);
  }
  return acc;
}

long long CharsBefore(pugi::xml_node root, pugi::xml_node target) {
  bool found = false;
  long long n = Before(root, target, found);
  return found ? n : 0;
}

pugi::xml_node ElementChild(pugi::xml_node n, int k) {
  int i = 0;
  for (pugi::xml_node c = n.first_child(); c; c = c.next_sibling())
    if (c.type() == pugi::node_element && i++ == k)
      return c;
  return pugi::xml_node();
}

pugi::xml_node RootElement(pugi::xml_document &doc) {
  for (pugi::xml_node c = doc.first_child(); c; c = c.next_sibling())
    if (c.type() == pugi::node_element)
      return c;
  return pugi::xml_node();
}

pugi::xml_node Body(pugi::xml_node root) {
  for (pugi::xml_node c = root.first_child(); c; c = c.next_sibling())
    if (c.type() == pugi::node_element && strcasecmp(LocalName(c), "body") == 0)
      return c;
  return root;
}

bool Load(pugi::xml_document &doc, const char *xhtml, size_t len) {
  if (!xhtml || len == 0)
    return false;
  pugi::xml_parse_result r = doc.load_buffer(xhtml, len, pugi::parse_default);
  return r && RootElement(doc);
}

} // namespace

bool Cfi::Parse(const std::string &text, EpubCfi &out) {
  out = EpubCfi();
  std::string s;
  for (char c : text)
    if (!isspace((unsigned char)c) && c != '"')
      s += c;
  if (s.compare(0, 8, "epubcfi(") == 0 && s.size() > 9 && s.back() == ')')
    s = s.substr(8, s.size() - 9);
  // A range "parent,start,end" starts at parent + start.
  size_t comma = s.find(',');
  if (comma != std::string::npos) {
    size_t comma2 = s.find(',', comma + 1);
    if (comma2 == std::string::npos)
      return false;
    s = s.substr(0, comma) + s.substr(comma + 1, comma2 - comma - 1);
  }
  size_t bang = s.find('!');
  if (bang == std::string::npos)
    return false;
  std::vector<int> outer;
  if (!ParseSteps(s.substr(0, bang), outer, nullptr) || outer.size() != 2 ||
      outer[1] % 2 != 0)
    return false;
  EpubCfi c;
  c.spineStep = outer[0];
  c.itemref = outer[1] / 2 - 1;
  std::string inner = s.substr(bang + 1);
  if (!inner.empty() && !ParseSteps(inner, c.path, &c.offset))
    return false;
  out = c;
  return true;
}

std::string Cfi::Format(const EpubCfi &c) {
  std::string s = "/" + std::to_string(c.spineStep) + "/" +
                  std::to_string(2 * (c.itemref + 1)) + "!";
  for (int step : c.path)
    s += "/" + std::to_string(step);
  if (!c.path.empty() && c.path.back() % 2 == 1)
    s += ":" + std::to_string(c.offset);
  return s;
}

double Cfi::ToFraction(const char *xhtml, size_t len,
                       const std::vector<int> &path, int offset) {
  pugi::xml_document doc;
  if (!Load(doc, xhtml, len))
    return -1;
  pugi::xml_node root = RootElement(doc);
  pugi::xml_node body = Body(root);
  long long total = TextIn(body);
  if (total == 0)
    return 0;

  pugi::xml_node cur = root;
  long long pos = -1;
  for (size_t i = 0; i < path.size() && pos < 0; i++) {
    int s = path[i];
    if (s % 2 == 0) {
      pugi::xml_node child = ElementChild(cur, s / 2 - 1);
      if (!child)
        break; // the document differs: stop at the deepest match
      cur = child;
      continue;
    }
    // Odd: the text after (s - 1) / 2 elements, `offset` into it.
    int k = (s - 1) / 2, seen = 0;
    long long left = offset;
    pugi::xml_node c = cur.first_child();
    for (; c; c = c.next_sibling()) {
      if (c.type() == pugi::node_element) {
        if (seen++ == k)
          break; // past the text run
        continue;
      }
      if (seen != k || !IsText(c))
        continue;
      long long cps = CodePoints(c.value());
      if (left <= cps || !c.next_sibling() ||
          c.next_sibling().type() == pugi::node_element) {
        pos = CharsBefore(body, c) +
              CountCharsInPrefix(c.value(), left < cps ? left : cps);
        break;
      }
      left -= cps;
    }
    if (pos < 0) // no text there (white space only): where it would be
      pos = c ? CharsBefore(body, c) : CharsBefore(body, cur) + TextIn(cur);
  }
  if (pos < 0)
    pos = CharsBefore(body, cur);
  double f = (double)pos / (double)total;
  return f < 0 ? 0 : f > 1 ? 1 : f;
}

bool Cfi::FromFraction(const char *xhtml, size_t len, double fraction,
                       std::vector<int> &path, int &offset) {
  path.clear();
  offset = 0;
  pugi::xml_document doc;
  if (!Load(doc, xhtml, len))
    return false;
  pugi::xml_node root = RootElement(doc);
  pugi::xml_node body = Body(root);
  long long total = TextIn(body);

  // Find the text node holding the target character.
  pugi::xml_node hit;
  long long local = 0;
  if (total > 0) {
    if (fraction < 0)
      fraction = 0;
    long long target = (long long)(fraction * (double)total);
    if (target >= total)
      target = total - 1;
    long long acc = 0;
    // Iterative walk in document order.
    pugi::xml_node n = body.first_child();
    while (n) {
      if (IsText(n)) {
        long long t = CountChars(n.value());
        if (target < acc + t) {
          hit = n;
          local = CodePointOfChar(n.value(), target - acc);
          break;
        }
        acc += t;
      } else if (n.type() == pugi::node_element && !Skipped(n) &&
                 n.first_child()) {
        n = n.first_child();
        continue;
      }
      while (n && !n.next_sibling() && n != body)
        n = n.parent();
      if (!n || n == body)
        break;
      n = n.next_sibling();
    }
  }

  pugi::xml_node anchor = hit ? hit.parent() : body;
  for (pugi::xml_node e = anchor; e && e != root; e = e.parent()) {
    int idx = 0;
    for (pugi::xml_node c = e.parent().first_child(); c != e;
         c = c.next_sibling())
      if (c.type() == pugi::node_element)
        idx++;
    path.insert(path.begin(), 2 * (idx + 1));
  }
  if (hit) {
    int k = 0;
    long long before = 0; // earlier text nodes in the same run
    for (pugi::xml_node c = anchor.first_child(); c != hit;
         c = c.next_sibling()) {
      if (c.type() == pugi::node_element) {
        k++;
        before = 0;
      } else if (IsText(c)) {
        before += CodePoints(c.value());
      }
    }
    path.push_back(2 * k + 1);
    offset = (int)(before + local);
  }
  return true;
}
