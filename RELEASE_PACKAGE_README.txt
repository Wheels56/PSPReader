{lite}PSPReader v{version}
{/lite}{plugins}PSPReader+Plugins v{version}
{/plugins}
Install:

1. Copy the included `PSPReader` folder into `PSP/GAME/` on your Memory Stick.
2. Keep the `fonts/`, `hyph/` and `assets/` directories next to `EBOOT.PBP`.
3. Put your `.epub` files in `PSP/GAME/PSPReader/books/`.
4. Launch PSPReader from the PSP Game menu.

Your own fonts: copy .ttf/.otf files into PSPReader/fonts/custom/, restart,
then pick them in Settings -> Font (see fonts/custom/README.txt).
{lite}
This is PSPReader without plugins: it never uses Wi-Fi. For Zotero and
Calibre downloads and reading-position sync, install PSPReader+Plugins.
{/lite}{plugins}
Plugins (Triangle on the shelf):

Each plugin has a folder in PSPReader/plugins/. A plugin is on while its
folder is there; delete a folder to switch that plugin off. Set one up by
copying its settings.txt.example to settings.txt in the same folder and
filling it in. PLUGINS.md explains everything in detail.

- Zotero (plugins/zotero/): EPUBs from your Zotero library. Create a key at
  zotero.org/settings/keys with "Allow library access" (and "Allow write
  access" to send your reading position back), then fill in key and user.
- Calibre (plugins/calibre/): EPUBs from calibre on your computer. In
  calibre, click "Connect/share > Start Content server" and put the address
  it shows in server (for example 192.168.1.20:8080).

Set up a Wi-Fi connection in the PSP's Settings > Network Settings and turn
on the Wi-Fi switch. In a plugin, Cross downloads a book and Square removes
it from the PSP. When you leave a book, your place is sent back ("Place
saved to ..."); a book read further on your computer opens at that place.

Upgrading from 2.2: your zotero.txt moves to plugins/zotero/settings.txt by
itself the first time this version starts.
{/plugins}
Reader controls:

- Right / R: next page. Left / L: previous page.
- Up / Down: text size.
- Square: bookmark this page.
- Triangle: Contents & Bookmarks.
- Circle: rotate.
- Select: settings.
- Start: library.

Troubleshooting: put an empty file named `debug.txt` in the PSPReader folder
and PSPReader writes `debug.log` there. Delete `debug.txt` to turn it off.

Included:

- `PSPReader/EBOOT.PBP`
- `PSPReader/fonts/PTSerif-{Regular,Bold,Italic,BoldItalic}.ttf` (OFL 1.1)
- `PSPReader/fonts/Inter-{Regular,Bold,Italic,BoldItalic}.ttf` (OFL 1.1)
- `PSPReader/fonts/DroidSansFallback.ttf` (Apache 2.0)
- `PSPReader/fonts/NotoSerifExtra-{Regular,Bold,Italic,BoldItalic}.ttf`, `NotoSerifHebrew-{Regular,Bold}.ttf`, `NotoSansMath-Fraktur.ttf` (OFL 1.1, see `Noto-OFL.txt`): Greek, Hebrew, transliteration and Fraktur
- `PSPReader/assets/logo_small.png`: splash logo
- `PSPReader/fonts/custom/README.txt`: how to add your own fonts
- `PSPReader/hyph/*.pat`: hyphenation patterns (see hyph/LICENSES.txt)
{plugins}- `PSPReader/PLUGINS.md`: using, setting up and writing plugins
- `PSPReader/plugins/cacert.pem`: root certificates for HTTPS (Mozilla CA list, MPL 2.0)
- `PSPReader/plugins/zotero/settings.txt.example`, `PSPReader/plugins/calibre/settings.txt.example`
- libcurl (curl license) and Mbed TLS (Apache 2.0) are built into EBOOT.PBP
{/plugins}
Both packages install to the same `PSP/GAME/PSPReader` folder and share
books, settings and progress: you can switch by copying the other package's
files over the folder.

Upgrading from PSP-BookReader 1.x: move `books/`, `config.bin` and `progress.bin`
from `PSP/GAME/PSP-BookReader` into `PSP/GAME/PSPReader`.
