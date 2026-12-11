{lite}PSPReader v{version}
{/lite}{zotero}PSPReader+Zotero v{version}
{/zotero}
Install:

1. Copy the included `PSPReader` folder into `PSP/GAME/` on your Memory Stick.
2. Keep the `fonts/`, `hyph/` and `assets/` directories next to `EBOOT.PBP`.
3. Put your `.epub` files in `PSP/GAME/PSPReader/books/`.
4. Launch PSPReader from the PSP Game menu.

Your own fonts: copy .ttf/.otf files into PSPReader/fonts/custom/, restart,
then pick them in Settings -> Font (see fonts/custom/README.txt).
{lite}
This is PSPReader without Zotero: it never uses Wi-Fi. For Zotero
downloads and reading-position sync, install PSPReader+Zotero instead.
{/lite}{zotero}
Zotero over Wi-Fi:

1. Sign in at zotero.org/settings/keys and create a private key with "Allow
   library access". Tick "Allow write access" too if you want your reading
   position sent back to Zotero.
2. Copy `zotero.txt.example` to `PSPReader/zotero.txt` and fill in the key
   and your userID (shown on the same page).
3. Keep `cacert.pem` next to `EBOOT.PBP`, and set up a Wi-Fi connection in
   the PSP's Settings > Network Settings.
4. Turn on the Wi-Fi switch and press Triangle in the library to browse your
   Zotero EPUBs. Cross downloads a book, Square removes it from the PSP.

When you leave a book from Zotero, PSPReader sends your place to Zotero and
shows "Place saved to Zotero". Opening a book you read further in Zotero
moves to that place.
{/zotero}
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
{zotero}- `PSPReader/cacert.pem`: root certificates for HTTPS (Mozilla CA list, MPL 2.0)
- `PSPReader/zotero.txt.example`: Zotero settings template
- libcurl (curl license) and Mbed TLS (Apache 2.0) are built into EBOOT.PBP
{/zotero}
Both packages install to the same `PSP/GAME/PSPReader` folder and share
books, settings and progress: you can switch by copying the other package's
files over the folder.

Upgrading from PSP-BookReader 1.x: move `books/`, `config.bin` and `progress.bin`
from `PSP/GAME/PSP-BookReader` into `PSP/GAME/PSPReader`.
