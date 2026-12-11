#pragma once

// The Zotero screen (Triangle on the library shelf): the EPUBs in your
// Zotero library, filtered by collection with L/R. Cross downloads a
// book (or reads one already on the PSP), Square cancels a download or
// removes a downloaded book, Triangle checks Zotero for changes, Circle
// goes back. Downloads keep going after the screen is closed.

#include "input_handler.h"
#include "text_renderer.h"
#include "zotero_service.h"
#include <SDL2/SDL.h>
#include <set>
#include <string>
#include <vector>

// PlayStation button symbols, drawn rather than taken from a font, in an
// 11x11 box at (x, y).
enum PadButton { PAD_CROSS, PAD_CIRCLE, PAD_TRIANGLE, PAD_SQUARE };
void DrawPadButton(SDL_Renderer *r, PadButton b, int x, int y);

class ZoteroScreen {
public:
  struct Action {
    enum Kind { NONE, BACK, OPEN } kind = NONE;
    std::string path; // OPEN: the downloaded book
  };

  void Enter();
  void Leave();
  Action Update(InputHandler &in);
  void Render(SDL_Renderer *r, TextRenderer &tr, uint32_t frame);

private:
  void Sync();
  void Note(const std::string &text, bool error = false);
  const ZoteroBook *Selected() const;

  ZoteroService::Status st;
  ZoteroShelf shelf;
  int shelfSerial = -1, filesSerial = -1, messageSerial = -1;
  std::vector<int> visible;       // indices into shelf.books
  std::set<std::string> onPsp;    // keys downloaded to books/
  int filter = -1;                // collection index, -1 for all books
  int sel = 0, scroll = 0;
  std::string confirmKey;         // Square pressed once to remove
  uint32_t confirmUntil = 0;
  std::string incompatibleKey;    // Cross pressed on a page-image EPUB
  uint32_t incompatibleUntil = 0;
  std::string note;
  bool noteError = false;
  uint32_t noteUntil = 0;
};
