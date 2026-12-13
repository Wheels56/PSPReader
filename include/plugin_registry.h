#pragma once

// The plugins built into this EBOOT (plugins.cpp lists them). Each
// plugin's file defines its maker; see docs/PLUGINS.md.

class Plugin;

Plugin *NewZoteroPlugin();
Plugin *NewCalibrePlugin();
