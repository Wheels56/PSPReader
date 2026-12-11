#include "epub_reader.h"
#include "debug_logger.h"
#include "miniz.h"
#include "pugixml.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

EpubReader::EpubReader() : zipArchive(nullptr) {
  // Clear metadata
  metadata.title[0] = '\0';
  metadata.author[0] = '\0';
  metadata.language[0] = '\0';
  metadata.coverHref[0] = '\0';
  metadata.spine.clear();
}

EpubReader::~EpubReader() { Close(); }

bool EpubReader::Open(const char *path) {
  Close(); // Ensure any previous file is closed
  zipArchive = malloc(sizeof(mz_zip_archive));
  if (!zipArchive)
    return false;

  mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
  memset(zip, 0, sizeof(mz_zip_archive));

  if (!mz_zip_reader_init_file(zip, path, 0)) {
    free(zipArchive);
    zipArchive = nullptr;
    return false;
  }

  char opfPath[256];
  if (!ReadContainerXml(opfPath)) {
    Close();
    return false;
  }

  size_t opfSize;
  void *opfData = mz_zip_reader_extract_file_to_heap(zip, opfPath, &opfSize, 0);
  if (!opfData) {
    Close();
    return false;
  }

  std::string rootDir = "";
  std::string opfPathStr = opfPath;
  size_t lastSlash = opfPathStr.find_last_of("\\/");
  if (lastSlash != std::string::npos) {
    rootDir = opfPathStr.substr(0, lastSlash + 1);
  }

  bool success = ParseContentOpf((const uint8_t *)opfData, opfSize, rootDir);
  mz_free(opfData);

  return success;
}

void EpubReader::Close() {
  if (zipArchive) {
    mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
    mz_zip_reader_end(zip);
    free(zipArchive);
    zipArchive = nullptr;
  }
  metadata.spine.clear();
}

bool EpubReader::ReadContainerXml(char *outPath) {
  mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
  size_t containerSize;
  void *containerData = mz_zip_reader_extract_file_to_heap(
      zip, "META-INF/container.xml", &containerSize, 0);
  if (!containerData)
    return false;

  pugi::xml_document doc;
  pugi::xml_parse_result result = doc.load_buffer(containerData, containerSize);
  mz_free(containerData);
  if (!result)
    return false;

  pugi::xml_node rootfile =
      doc.child("container").child("rootfiles").child("rootfile");
  const char *fullPath = rootfile.attribute("full-path").value();
  if (!fullPath || strlen(fullPath) == 0)
    return false;

  strncpy(outPath, fullPath, 255);
  outPath[255] = '\0';
  return true;
}

// Decodes %XX escapes in EPUB hrefs ("Chapter%201.xhtml").
static std::string UrlDecode(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i] == '%' && i + 2 < in.size() && isxdigit((unsigned char)in[i + 1]) &&
        isxdigit((unsigned char)in[i + 2])) {
      out += (char)strtol(in.substr(i + 1, 2).c_str(), nullptr, 16);
      i += 2;
    } else {
      out += in[i];
    }
  }
  return out;
}

// Resolves "a/b/../c.xhtml" style paths relative to the archive root.
static std::string NormalizePath(const std::string &path) {
  std::vector<std::string> parts;
  size_t start = 0;
  while (start <= path.size()) {
    size_t slash = path.find('/', start);
    std::string part = path.substr(start, slash == std::string::npos
                                              ? std::string::npos
                                              : slash - start);
    if (part == "..") {
      if (!parts.empty())
        parts.pop_back();
    } else if (!part.empty() && part != ".") {
      parts.push_back(part);
    }
    if (slash == std::string::npos)
      break;
    start = slash + 1;
  }
  std::string out;
  for (size_t i = 0; i < parts.size(); i++) {
    if (i)
      out += '/';
    out += parts[i];
  }
  return out;
}

static std::string ResolveHref(const std::string &baseDir, const char *href) {
  std::string s = href ? href : "";
  size_t hash = s.find('#');
  if (hash != std::string::npos)
    s = s.substr(0, hash);
  return NormalizePath(baseDir + UrlDecode(s));
}

// Collapses runs of whitespace in a TOC label.
static std::string CleanLabel(const std::string &in) {
  std::string out;
  bool space = false;
  for (char c : in) {
    if (c == ' ' || c == 9 || c == 10 || c == 13) {
      space = !out.empty();
    } else {
      if (space)
        out += ' ';
      out += c;
      space = false;
    }
  }
  return out;
}

// Concatenated text of a node and its descendants.
static void CollectText(pugi::xml_node node, std::string &out) {
  for (pugi::xml_node c : node.children()) {
    if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata)
      out += c.value();
    else if (c.type() == pugi::node_element)
      CollectText(c, out);
  }
}

// EPUB 3 navigation document: every <a href> inside the toc <nav>.
static void CollectNavLinks(pugi::xml_node node, const std::string &navDir,
                            std::map<std::string, std::string> &hrefToTitle) {
  for (pugi::xml_node c : node.children()) {
    if (c.type() != pugi::node_element)
      continue;
    const char *name = c.name();
    const char *colon = strchr(name, ':');
    if (colon)
      name = colon + 1;
    if (strcmp(name, "a") == 0) {
      const char *href = c.attribute("href").value();
      if (href && href[0]) {
        std::string label;
        CollectText(c, label);
        label = CleanLabel(label);
        std::string full = ResolveHref(navDir, href);
        if (!label.empty() && hrefToTitle.find(full) == hrefToTitle.end())
          hrefToTitle[full] = label;
      }
    }
    CollectNavLinks(c, navDir, hrefToTitle);
  }
}

static pugi::xml_node FindTocNav(pugi::xml_node node) {
  for (pugi::xml_node c : node.children()) {
    if (c.type() != pugi::node_element)
      continue;
    const char *name = c.name();
    const char *colon = strchr(name, ':');
    if (colon)
      name = colon + 1;
    if (strcmp(name, "nav") == 0) {
      const char *type = c.attribute("epub:type").value();
      if (type && strstr(type, "toc"))
        return c;
    }
    pugi::xml_node found = FindTocNav(c);
    if (found)
      return found;
  }
  return pugi::xml_node();
}

// Recursive helper for NCX parsing
void RecursiveParseNcx(pugi::xml_node parent, const std::string &rootDir,
                       std::map<std::string, std::string> &hrefToTitle) {
  for (pugi::xml_node navPoint : parent.children("navPoint")) {
    const char *label =
        navPoint.child("navLabel").child("text").text().as_string();
    const char *src = navPoint.child("content").attribute("src").value();

    if (label && src) {
      // Resolve relative to the NCX file's directory
      std::string fullHref = ResolveHref(rootDir, src);

      // Only use the first title encountered for a href to avoid overwriting
      // main chapters with sub-sections
      if (hrefToTitle.find(fullHref) == hrefToTitle.end()) {
        hrefToTitle[fullHref] = label;
        // DebugLogger::Log("NCX Match: %s -> %s", fullHref.c_str(), label);
      }
    }

    // Recurse into sub-points
    RecursiveParseNcx(navPoint, rootDir, hrefToTitle);
  }
}

bool EpubReader::ParseContentOpf(const uint8_t *data, size_t size,
                                 const std::string &rootDir) {
  pugi::xml_document doc;
  pugi::xml_parse_result result = doc.load_buffer(data, size);
  if (!result)
    return false;

  pugi::xml_node package = doc.child("package");
  pugi::xml_node metadataNode = package.child("metadata");

  strncpy(metadata.title, metadataNode.child("dc:title").text().as_string(),
          127);
  strncpy(metadata.author, metadataNode.child("dc:creator").text().as_string(),
          127);
  strncpy(metadata.language,
          metadataNode.child("dc:language").text().as_string(), 15);

  // EPUB 2 cover detection
  std::string coverId = "";
  for (pugi::xml_node meta : metadataNode.children("meta")) {
    if (strcmp(meta.attribute("name").value(), "cover") == 0) {
      coverId = meta.attribute("content").value();
      break;
    }
  }

  const char *ncxId = package.child("spine").attribute("toc").value();
  std::map<std::string, std::string> manifestHrefs;
  std::string ncxHref = "";
  std::string navHref = "";

  pugi::xml_node manifest = package.child("manifest");
  for (pugi::xml_node item : manifest.children("item")) {
    const char *itemId = item.attribute("id").value();
    const char *itemHref = item.attribute("href").value();
    const char *itemProps = item.attribute("properties").value();

    std::string fullHref = ResolveHref(rootDir, itemHref);
    manifestHrefs[itemId] = fullHref;

    if (itemProps && strstr(itemProps, "nav") && navHref.empty())
      navHref = fullHref;

    // Detect cover (EPUB 2 ID match or EPUB 3 property)
    if ((!coverId.empty() && strcmp(itemId, coverId.c_str()) == 0) ||
        (itemProps && strstr(itemProps, "cover-image"))) {
      strncpy(metadata.coverHref, fullHref.c_str(), 127);
      DebugLogger::Log("Cover Detected: %s", metadata.coverHref);
    }

    if (ncxId && strcmp(itemId, ncxId) == 0) {
      ncxHref = fullHref;
    }
  }

  // Recursive NCX parsing for all sub-chapters
  std::map<std::string, std::string> hrefToTitle;
  if (!ncxHref.empty()) {
    mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
    size_t ncxSize;
    void *ncxData =
        mz_zip_reader_extract_file_to_heap(zip, ncxHref.c_str(), &ncxSize, 0);
    if (ncxData) {
      pugi::xml_document ncxDoc;
      if (ncxDoc.load_buffer(ncxData, ncxSize)) {
        size_t slash = ncxHref.find_last_of('/');
        std::string ncxDir =
            slash == std::string::npos ? "" : ncxHref.substr(0, slash + 1);
        RecursiveParseNcx(ncxDoc.child("ncx").child("navMap"), ncxDir,
                          hrefToTitle);
      }
      mz_free(ncxData);
    }
  }

  // EPUB 3 books may only have a navigation document.
  if (hrefToTitle.empty() && !navHref.empty()) {
    mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
    size_t navSize;
    void *navData =
        mz_zip_reader_extract_file_to_heap(zip, navHref.c_str(), &navSize, 0);
    if (navData) {
      pugi::xml_document navDoc;
      if (navDoc.load_buffer(navData, navSize)) {
        size_t slash = navHref.find_last_of('/');
        std::string navDir =
            slash == std::string::npos ? "" : navHref.substr(0, slash + 1);
        pugi::xml_node toc = FindTocNav(navDoc);
        CollectNavLinks(toc ? toc : navDoc.root(), navDir, hrefToTitle);
      }
      mz_free(navData);
    }
  }

  pugi::xml_node spine = package.child("spine");
  metadata.spineStep = 6;
  int elementIdx = 0;
  for (pugi::xml_node n = package.first_child(); n; n = n.next_sibling())
    if (n.type() == pugi::node_element) {
      elementIdx++;
      if (n == spine)
        metadata.spineStep = 2 * elementIdx;
    }
  int chapterIdx = 1, itemrefIdx = -1;
  for (pugi::xml_node itemref : spine.children("itemref")) {
    itemrefIdx++;
    const char *idref = itemref.attribute("idref").value();
    if (manifestHrefs.count(idref)) {
      ChapterInfo chapter;
      chapter.itemref = itemrefIdx;
      strncpy(chapter.id, idref, 63);
      strncpy(chapter.href, manifestHrefs[idref].c_str(), 127);

      if (hrefToTitle.count(chapter.href)) {
        strncpy(chapter.title, hrefToTitle[chapter.href].c_str(), 127);
      } else {
        snprintf(chapter.title, 127, "Chapter %d", chapterIdx);
      }
      chapterIdx++;

      mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
      int fileIndex = mz_zip_reader_locate_file(zip, chapter.href, nullptr, 0);
      if (fileIndex >= 0) {
        mz_zip_archive_file_stat fileStat;
        if (mz_zip_reader_file_stat(zip, fileIndex, &fileStat)) {
          chapter.compSize = fileStat.m_comp_size;
          chapter.uncompSize = fileStat.m_uncomp_size;
        }
      }
      metadata.spine.push_back(chapter);
    }
  }

  return metadata.spine.size() > 0;
}

uint8_t *EpubReader::LoadChapter(int chapterIndex) {
  if (chapterIndex < 0 || chapterIndex >= (int)metadata.spine.size())
    return nullptr;
  mz_zip_archive *zip = (mz_zip_archive *)zipArchive;
  ChapterInfo &chapter = metadata.spine[chapterIndex];

  uint8_t *buffer = (uint8_t *)malloc(chapter.uncompSize + 1);
  if (!buffer)
    return nullptr;

  if (!mz_zip_reader_extract_file_to_mem(zip, chapter.href, buffer,
                                         chapter.uncompSize, 0)) {
    free(buffer);
    return nullptr;
  }

  buffer[chapter.uncompSize] = '\0';
  return buffer;
}

uint8_t *EpubReader::LoadCover(size_t *outSize) {
  if (!zipArchive || metadata.coverHref[0] == '\0')
    return nullptr;
  mz_zip_archive *zip = (mz_zip_archive *)zipArchive;

  int fileIndex =
      mz_zip_reader_locate_file(zip, metadata.coverHref, nullptr, 0);
  if (fileIndex < 0)
    return nullptr;

  mz_zip_archive_file_stat fileStat;
  if (!mz_zip_reader_file_stat(zip, fileIndex, &fileStat))
    return nullptr;

  // Cover Guard: Refuse to load if uncompressed size > 2MB to prevent OOM
  if (fileStat.m_uncomp_size > 2 * 1024 * 1024) {
    DebugLogger::Log("Cover too large: %u bytes. Skipping.",
                     (uint32_t)fileStat.m_uncomp_size);
    return nullptr;
  }

  DebugLogger::Log("LoadCover: Extracting %s (%u bytes)", metadata.coverHref,
                   (uint32_t)fileStat.m_uncomp_size);

  return (uint8_t *)mz_zip_reader_extract_file_to_heap(zip, metadata.coverHref,
                                                       outSize, 0);
}
