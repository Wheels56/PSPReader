PSPReader - your own reading fonts
==================================

Put .ttf or .otf files in this folder, restart PSPReader, then choose the
font in Settings (SELECT) -> Font. Press Left/Right on Font to cycle through
Serif, Sans and every family found here.

Name the files by family and style so bold and italic text use the right
faces:

    Literata-Regular.ttf      Literata-Bold.ttf
    Literata-Italic.ttf       Literata-BoldItalic.ttf

- Dashes, underscores, spaces or CamelCase all work: "Open_Sans_Bold.ttf",
  "Georgia Bold Italic.ttf", "GeorgiaBold.ttf".
- "Oblique" counts as italic; "Roman", "Book" and "Normal" count as regular.
- A single file is enough: missing bold/italic faces are generated from it.
- Variable fonts such as "Literata[opsz,wght].ttf" work as one family (bold
  is then generated, not taken from the weight axis).

Notes
- Fonts are only read at startup, so restart the app after copying new ones.
- If a chosen font is removed, PSPReader falls back to Serif.
- Books in Chinese, Japanese or Korean keep using the bundled
  DroidSansFallback font. Menus and headers always use Inter.
- Large fonts (several MB) take a moment to load on the PSP. Fonts with
  smaller files load faster.
- Make sure the font's license lets you use it this way. Fonts from Google
  Fonts (fonts.google.com) are free to use.
