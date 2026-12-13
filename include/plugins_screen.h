#pragma once

// The Plugins screen (Triangle on the library shelf): the plugins
// switched on, each with what it does and how it is doing. Cross opens a
// plugin's menu, Circle goes back to the shelf.

#include "input_handler.h"
#include "plugin.h"
#include "text_renderer.h"
#include <SDL2/SDL.h>

class PluginsScreen {
public:
  struct Action {
    enum Kind { NONE, BACK, OPEN } kind = NONE;
    Plugin *plugin = nullptr; // OPEN: the plugin whose menu to show
  };

  void Enter();
  Action Update(InputHandler &in);
  void Render(SDL_Renderer *r, TextRenderer &tr, uint32_t frame);

private:
  int sel = 0, scroll = 0;
};
