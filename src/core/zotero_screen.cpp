#include "zotero_screen.h"

#include <algorithm>
#include <cstdio>

namespace {

const int kTop = 40;     // first row
const int kRowH = 38;
const int kRows = 5;
const int kFooterY = 234;

const uint32_t kWhite = 0xFFFFFFFF;
const uint32_t kGray = 0xFF999999;
const uint32_t kDim = 0xFF6E6E6E;
// Text colours are 0xAABBGGRR.
const uint32_t kBlue = 0xFFFF9F0A;
const uint32_t kOrange = 0xFF0A9FFF;
const uint32_t kRed = 0xFF6B6BFF;

std::string Ellipsize(TextRenderer &tr, const std::string &s, int maxW,
                      TextStyle style, int face = FACE_REGULAR) {
  std::string out = s;
  if (tr.MeasureTextWidth(out.c_str(), style, face) <= maxW)
    return out;
  while (!out.empty()) {
    size_t n = out.size() - 1;
    while (n > 0 && ((unsigned char)out[n] & 0xC0) == 0x80)
      n--;
    out.resize(n);
    std::string t = out + "\xE2\x80\xA6";
    if (tr.MeasureTextWidth(t.c_str(), style, face) <= maxW)
      return t;
  }
  return out;
}

void Fill(SDL_Renderer *r, int x, int y, int w, int h, Uint8 R, Uint8 G,
          Uint8 B, Uint8 A) {
  SDL_SetRenderDrawColor(r, R, G, B, A);
  SDL_Rect rc = {x, y, w, h};
  SDL_RenderFillRect(r, &rc);
}

// A button symbol and its label; returns the x after it.
int Hint(SDL_Renderer *r, TextRenderer &tr, PadButton b, const char *label,
         int x, int y) {
  DrawPadButton(r, b, x, y + 4);
  tr.RenderText(label, x + 16, y, 0xFFCCCCCC, TextStyle::SMALL);
  return x + 16 + tr.MeasureTextWidth(label, TextStyle::SMALL) + 18;
}

} // namespace

void DrawPadButton(SDL_Renderer *r, PadButton b, int x, int y) {
  switch (b) {
  case PAD_CROSS:
    SDL_SetRenderDrawColor(r, 140, 170, 255, 255);
    for (int d = 0; d < 2; d++) {
      SDL_RenderDrawLine(r, x + d, y, x + 10, y + 10 - d);
      SDL_RenderDrawLine(r, x + 10 - d, y, x, y + 10 - d);
    }
    break;
  case PAD_CIRCLE: {
    SDL_SetRenderDrawColor(r, 255, 110, 110, 255);
    for (int a = 0; a < 48; a++) {
      float t = a * 6.2831853f / 48;
      for (float rad = 4.4f; rad <= 5.4f; rad += 0.5f)
        SDL_RenderDrawPoint(r, x + 5 + (int)(rad * SDL_cosf(t) + 0.5f),
                            y + 5 + (int)(rad * SDL_sinf(t) + 0.5f));
    }
    break;
  }
  case PAD_TRIANGLE:
    SDL_SetRenderDrawColor(r, 90, 220, 170, 255);
    for (int d = 0; d < 2; d++) {
      SDL_RenderDrawLine(r, x + 5, y + d, x + d, y + 10 - d);
      SDL_RenderDrawLine(r, x + 5, y + d, x + 10 - d, y + 10 - d);
      SDL_RenderDrawLine(r, x, y + 10 - d, x + 10, y + 10 - d);
    }
    break;
  case PAD_SQUARE: {
    SDL_SetRenderDrawColor(r, 235, 140, 210, 255);
    for (int d = 0; d < 2; d++) {
      SDL_Rect rc = {x + d, y + d, 11 - 2 * d, 11 - 2 * d};
      SDL_RenderDrawRect(r, &rc);
    }
    break;
  }
  }
}

void ZoteroScreen::Enter() {
  ZoteroService::SetScreenOpen(true);
  st = ZoteroService::GetStatus();
  messageSerial = st.messageSerial; // only new events become notes
  note.clear();
  confirmKey.clear();
  Sync();
}

void ZoteroScreen::Leave() { ZoteroService::SetScreenOpen(false); }

void ZoteroScreen::Note(const std::string &text, bool error) {
  note = text;
  noteError = error;
  noteUntil = SDL_GetTicks() + 4000;
}

const ZoteroBook *ZoteroScreen::Selected() const {
  if (sel < 0 || sel >= (int)visible.size())
    return nullptr;
  return &shelf.books[visible[sel]];
}

void ZoteroScreen::Sync() {
  st = ZoteroService::GetStatus();
  if (st.messageSerial != messageSerial) {
    messageSerial = st.messageSerial;
    if (!st.message.empty())
      Note(st.message, st.messageIsError);
  }
  bool rebuild = false;
  std::string keep;
  if (const ZoteroBook *b = Selected())
    keep = b->key;
  if (st.shelfSerial != shelfSerial) {
    shelfSerial = st.shelfSerial;
    shelf = ZoteroService::GetShelf();
    if (filter >= (int)shelf.collections.size())
      filter = -1;
    rebuild = true;
  }
  if (rebuild || st.filesSerial != filesSerial) {
    filesSerial = st.filesSerial;
    onPsp.clear();
    for (const ZoteroBook &b : shelf.books)
      if (ZoteroService::IsDownloaded(b.key))
        onPsp.insert(b.key);
  }
  if (rebuild) {
    visible = Shelf::Filter(shelf, filter);
    sel = 0;
    for (int i = 0; i < (int)visible.size(); i++)
      if (shelf.books[visible[i]].key == keep)
        sel = i;
  }
}

ZoteroScreen::Action ZoteroScreen::Update(InputHandler &in) {
  Action act;
  Sync();
  if (in.CirclePressed() || in.StartPressed()) {
    act.kind = Action::BACK;
    return act;
  }
  if (!st.configured)
    return act;

  int n = (int)visible.size();
  int oldFilter = filter;
  int filters = (int)shelf.collections.size();
  if (filters > 0 && in.RTriggerPressed())
    filter = filter + 1 >= filters ? -1 : filter + 1;
  if (filters > 0 && in.LTriggerPressed())
    filter = filter <= -1 ? filters - 1 : filter - 1;
  if (filter != oldFilter) {
    visible = Shelf::Filter(shelf, filter);
    n = (int)visible.size();
    sel = scroll = 0;
  }
  if (in.DownPressed())
    sel = std::min(n - 1, sel + 1);
  if (in.UpPressed())
    sel = std::max(0, sel - 1);
  if (in.RightPressed())
    sel = std::min(n - 1, sel + kRows);
  if (in.LeftPressed())
    sel = std::max(0, sel - kRows);
  if (sel < 0)
    sel = 0;

  if (in.TrianglePressed()) {
    ZoteroService::Refresh();
    Note("Checking Zotero for changes");
  }

  const ZoteroBook *b = Selected();
  if (!b)
    return act;
  bool here = onPsp.count(b->key) > 0;
  bool pending = st.Pending(b->key);

  if (in.CrossPressed()) {
    if (b->ImagesOnly() && !pending) {
      // Scanned page images: PSPReader only reads text EPUBs.
      incompatibleKey = b->key;
      incompatibleUntil = SDL_GetTicks() + 3000;
    } else if (here && !pending) {
      act.kind = Action::OPEN;
      act.path = Shelf::LocalPath(b->key);
    } else if (pending) {
      Note("Already downloading");
    } else if (!b->Uploaded()) {
      Note("This file is not in Zotero storage yet: sync it from Zotero "
           "on your computer",
           true);
    } else {
      ZoteroService::Download(b->key);
    }
  }
  if (in.SquarePressed()) {
    if (pending) {
      ZoteroService::Cancel(b->key);
      Note("Download cancelled");
    } else if (here) {
      uint32_t now = SDL_GetTicks();
      if (confirmKey == b->key && now < confirmUntil) {
        confirmKey.clear();
        if (ZoteroService::Remove(b->key))
          Note("Removed from the PSP. It is still in Zotero.");
        else
          Note("Could not remove the file", true);
        Sync();
      } else {
        confirmKey = b->key;
        confirmUntil = now + 3000;
      }
    }
  }
  return act;
}

void ZoteroScreen::Render(SDL_Renderer *r, TextRenderer &tr,
                          uint32_t frame) {
  // Same backdrop as the library shelf.
  for (int i = 0; i < 272; i++) {
    SDL_SetRenderDrawColor(r, 10 + i * 20 / 272, 10 + i * 20 / 272,
                           25 + i * 30 / 272, 255);
    SDL_RenderDrawLine(r, 0, i, 480, i);
  }
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  uint32_t now = SDL_GetTicks();

  // Header: title, collection filter, connection state.
  tr.RenderText("Zotero", 40, 14, kWhite, TextStyle::SMALL, 0.0f, FACE_BOLD);
  const char *state = "Offline";
  switch (st.phase) {
  case ZoteroService::CONNECTING:
    state = "Joining Wi-Fi\xE2\x80\xA6";
    break;
  case ZoteroService::LISTING:
    state = "Updating\xE2\x80\xA6";
    break;
  case ZoteroService::DOWNLOADING:
    state = "Downloading";
    break;
  default:
    if (st.online)
      state = "Online";
  }
  int sw = tr.MeasureTextWidth(state, TextStyle::SMALL);
  tr.RenderText(state, 440 - sw, 14,
                st.phase != ZoteroService::IDLE ? kOrange : kGray,
                TextStyle::SMALL);
  if (!shelf.collections.empty()) {
    std::string name = filter < 0 ? "All books" : shelf.collections[filter].name;
    name = Ellipsize(tr, name, 190, TextStyle::SMALL);
    int nw = tr.MeasureTextWidth(name.c_str(), TextStyle::SMALL);
    tr.RenderText(name.c_str(), 240 - nw / 2, 14, 0xFFDDDDDD, TextStyle::SMALL);
    // L and R shoulder chips either side of the name
    int lx = 240 - nw / 2 - 26, rx = 240 + nw / 2 + 10;
    Fill(r, lx, 15, 16, 14, 255, 255, 255, 40);
    Fill(r, rx, 15, 16, 14, 255, 255, 255, 40);
    tr.RenderText("L", lx + 4, 14, kGray, TextStyle::SMALL, 0.0f, FACE_BOLD);
    tr.RenderText("R", rx + 4, 14, kGray, TextStyle::SMALL, 0.0f, FACE_BOLD);
  }
  SDL_SetRenderDrawColor(r, 255, 255, 255, 40);
  SDL_RenderDrawLine(r, 20, 36, 460, 36);

  // Empty states.
  const char *empty = nullptr, *emptySub = nullptr;
  if (!st.configured) {
    empty = "Connect PSPReader to your Zotero library";
    emptySub = "Put zotero.txt with your API key next to EBOOT.PBP (see README)";
  } else if (shelf.books.empty() && st.Busy()) {
    empty = st.phase == ZoteroService::CONNECTING ? "Joining Wi-Fi\xE2\x80\xA6"
                                                  : "Loading your library\xE2\x80\xA6";
  } else if (shelf.books.empty() && st.listed) {
    empty = "No EPUBs in your Zotero library";
    emptySub = "Attach EPUB files to items in Zotero, then press Triangle";
  } else if (shelf.books.empty()) {
    empty = "Your Zotero library is not loaded yet";
    emptySub = "Press Triangle to try again";
  } else if (visible.empty()) {
    empty = "No EPUBs in this collection";
  }
  if (empty) {
    tr.RenderTextCentered(empty, 110, 0xFFDDDDDD);
    if (emptySub)
      tr.RenderTextCentered(emptySub, 138, kGray, TextStyle::SMALL);
  }

  // The list.
  if (sel < scroll)
    scroll = sel;
  if (sel >= scroll + kRows)
    scroll = sel - kRows + 1;
  for (int row = 0; row < kRows && scroll + row < (int)visible.size(); row++) {
    int idx = scroll + row;
    const ZoteroBook &b = shelf.books[visible[idx]];
    int y = kTop + row * kRowH;
    bool selected = idx == sel;
    bool grey = b.ImagesOnly();
    if (selected) {
      Fill(r, 20, y, 440, kRowH - 2, 255, 255, 255, 28);
      float pulse = (SDL_sinf(frame * 0.12f) + 1.0f) * 0.5f;
      Fill(r, 20, y, 3, kRowH - 2, 255, 159, 10, 150 + (int)(pulse * 105));
    }

    // Status on the right.
    std::string status;
    uint32_t color = kGray;
    bool downloading = st.current == b.key;
    if (downloading) {
      long long total = st.total > 0 ? st.total : b.size;
      int pct = total > 0 ? (int)(st.done * 100 / total) : 0;
      if (st.phase != ZoteroService::DOWNLOADING)
        status = "Starting";
      else
        status = std::to_string(std::min(99, std::max(0, pct))) + "%";
      color = kOrange;
      Fill(r, 380, y + 27, 60, 3, 255, 255, 255, 50);
      Fill(r, 380, y + 27, 60 * std::min(99, std::max(0, pct)) / 100, 3, 255,
           159, 10, 255);
    } else if (st.Pending(b.key)) {
      status = "Queued";
    } else if (onPsp.count(b.key)) {
      status = "On PSP";
      color = kBlue;
    } else if (st.failed.count(b.key)) {
      status = "Failed";
      color = kRed;
    } else if (!b.Uploaded()) {
      status = "Not synced";
      color = kDim;
    } else if (grey) {
      color = kDim;
    }
    int statusW = 0;
    if (!status.empty()) {
      statusW = tr.MeasureTextWidth(status.c_str(), TextStyle::SMALL);
      tr.RenderText(status.c_str(), 440 - statusW, y + 8, color,
                    TextStyle::SMALL);
    }

    int textW = 440 - 34 - std::max(statusW, downloading ? 60 : 0) - 12;
    std::string title = Ellipsize(tr, b.title, textW, TextStyle::NORMAL,
                                  FACE_BOLD);
    tr.RenderText(title.c_str(), 34, y + 1,
                  grey ? kDim : b.Uploaded() ? kWhite : 0xFFAAAAAA,
                  TextStyle::NORMAL, 0.0f, FACE_BOLD);
    std::string sub = b.creators;
    for (const std::string &part : {b.year, Shelf::FormatSize(b.size)})
      if (!part.empty())
        sub += (sub.empty() ? "" : "  \xC2\xB7  ") + part;
    sub = Ellipsize(tr, sub, textW, TextStyle::SMALL);
    tr.RenderText(sub.c_str(), 34, y + 20, grey ? 0xFF555555 : kGray,
                  TextStyle::SMALL);
  }

  // Scroll bar.
  int n = (int)visible.size();
  if (n > kRows) {
    int trackH = kRows * kRowH - 4;
    Fill(r, 466, kTop, 3, trackH, 255, 255, 255, 30);
    int thumbH = std::max(12, trackH * kRows / n);
    int thumbY = kTop + (trackH - thumbH) * scroll / (n - kRows);
    Fill(r, 466, thumbY, 3, thumbH, 255, 255, 255, 120);
  }

  // Footer: a note or details of the selection, then the buttons.
  Fill(r, 0, kFooterY, 480, 272 - kFooterY, 255, 255, 255, 20);
  const ZoteroBook *b = Selected();
  std::string line;
  uint32_t lineColor = kGray;
  if (b && confirmKey == b->key && now < confirmUntil) {
    line = "Press Square again to remove this book from the PSP";
    lineColor = kOrange;
  } else if (b && incompatibleKey == b->key && now < incompatibleUntil) {
    line = "Incompatible EPUB Format";
    lineColor = kOrange;
  } else if (!note.empty() && now < noteUntil) {
    line = note;
    lineColor = noteError ? kRed : 0xFFDDDDDD;
  } else if (b && st.current == b->key && st.phase == ZoteroService::DOWNLOADING) {
    long long total = st.total > 0 ? st.total : b->size;
    line = "Downloading " + Shelf::FormatSize(st.done) + " of " +
           Shelf::FormatSize(total);
  } else if (b && st.failed.count(b->key)) {
    line = st.failed.at(b->key);
    lineColor = kRed;
  } else if (b && !b->Uploaded() && !onPsp.count(b->key)) {
    line = "Not in Zotero storage yet: sync it from Zotero on your computer";
  } else if (st.configured && !shelf.books.empty()) {
    char buf[64];
    snprintf(buf, sizeof buf, "%d book%s  \xC2\xB7  %d on this PSP", n,
             n == 1 ? "" : "s", (int)onPsp.size());
    line = buf;
  }
  line = Ellipsize(tr, line, 440, TextStyle::SMALL);
  tr.RenderText(line.c_str(), 40, kFooterY + 2, lineColor, TextStyle::SMALL);

  int x = 40, y = kFooterY + 19;
  if (b && st.configured) {
    bool here = onPsp.count(b->key) > 0;
    if (st.Pending(b->key)) {
      x = Hint(r, tr, PAD_SQUARE, "Cancel", x, y);
    } else if (here && b->ImagesOnly()) {
      x = Hint(r, tr, PAD_SQUARE, "Remove", x, y);
    } else if (here) {
      x = Hint(r, tr, PAD_CROSS, "Read", x, y);
      x = Hint(r, tr, PAD_SQUARE, "Remove", x, y);
    } else if (b->Uploaded() && !b->ImagesOnly()) {
      x = Hint(r, tr, PAD_CROSS, "Download", x, y);
    }
  }
  if (st.configured)
    x = Hint(r, tr, PAD_TRIANGLE, "Refresh", x, y);
  Hint(r, tr, PAD_CIRCLE, "Back", x, y);
}
