PSPReader v2.0.0 Release Package

Install:

1. Copy the included `PSPReader` folder into `PSP/GAME/` on your Memory Stick.
2. Keep the `fonts/`, `hyph/` and `assets/` directories next to `EBOOT.PBP`.
3. Put your `.epub` files in `PSP/GAME/PSPReader/books/`.
4. Launch PSPReader from the PSP Game menu.

Your own fonts: copy .ttf/.otf files into PSPReader/fonts/custom/, restart,
then pick them in Settings -> Font (see fonts/custom/README.txt).

Zotero over Wi-Fi: copy `zotero.txt.example` to `PSPReader/zotero.txt`, add an
API key and your userID from zotero.org/settings/keys (with write access if
you want your reading position sent back to Zotero), and keep
`cacert.pem` next to `EBOOT.PBP`. Then press Triangle in the library to
browse your Zotero EPUBs and download them one at a time.

Reader controls:

- Right / R: next page. Left / L: previous page.
- Up / Down: text size.
- Square: bookmark this page.
- Triangle: Contents & Bookmarks.
- Circle: rotate.
- Select: settings.
- Start: library.

Included:

- `PSPReader/EBOOT.PBP`
- `PSPReader/fonts/PTSerif-{Regular,Bold,Italic,BoldItalic}.ttf` (OFL 1.1)
- `PSPReader/fonts/Inter-{Regular,Bold,Italic,BoldItalic}.ttf` (OFL 1.1)
- `PSPReader/fonts/DroidSansFallback.ttf` (Apache 2.0)
- `PSPReader/fonts/NotoSerifExtra-{Regular,Bold,Italic,BoldItalic}.ttf`, `NotoSerifHebrew-{Regular,Bold}.ttf`, `NotoSansMath-Fraktur.ttf` (OFL 1.1, see `Noto-OFL.txt`): Greek, Hebrew, transliteration and Fraktur
- `PSPReader/assets/logo_small.png`: splash logo
- `PSPReader/fonts/custom/README.txt`: how to add your own fonts
- `PSPReader/hyph/*.pat`: hyphenation patterns (see hyph/LICENSES.txt)
- `PSPReader/cacert.pem`: root certificates for HTTPS (Mozilla CA list, MPL 2.0)
- `PSPReader/zotero.txt.example`: Zotero settings template
- libcurl (curl license) and Mbed TLS (Apache 2.0) are built into EBOOT.PBP

Upgrading from PSP-BookReader 1.x: move `books/`, `config.bin` and `progress.bin`
from `PSP/GAME/PSP-BookReader` into `PSP/GAME/PSPReader`.
