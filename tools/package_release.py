"""Packages the two release zips from the EBOOTs tools/build_release.sh made.

    python tools/package_release.py 2.3.0

writes dist/PSPReader-v2.3.0.zip (no plugins) and
dist/PSPReader-Plugins-v2.3.0.zip (PSPReader+Plugins). Each holds README.txt
and a PSPReader folder to copy to PSP/GAME/. RELEASE_PACKAGE_README.txt is
the README for both: text between {plugins} and {/plugins} is only in the
Plugins package, text between {lite} and {/lite} only in the other.
"""

import os
import re
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

COMMON = [
    ("fonts", "fonts"),
    ("hyph", "hyph"),
    ("assets/logo_small.png", "assets/logo_small.png"),
]
PLUGINS_ONLY = [
    ("cacert.pem", "plugins/cacert.pem"),
    ("plugins/zotero/settings.txt.example",
     "plugins/zotero/settings.txt.example"),
    ("plugins/calibre/settings.txt.example",
     "plugins/calibre/settings.txt.example"),
    ("docs/PLUGINS.md", "PLUGINS.md"),
]


def readme(version, plugins):
    text = open(os.path.join(ROOT, "RELEASE_PACKAGE_README.txt"),
                encoding="utf-8").read()
    keep, drop = ("plugins", "lite") if plugins else ("lite", "plugins")
    text = re.sub(r"\{%s\}.*?\{/%s\}" % (drop, drop), "", text, flags=re.S)
    text = text.replace("{%s}" % keep, "").replace("{/%s}" % keep, "")
    return text.replace("{version}", version).replace("\n", "\r\n")


def add_tree(z, src, dest):
    path = os.path.join(ROOT, src)
    if os.path.isfile(path):
        z.write(path, "PSPReader/" + dest)
        return
    for base, dirs, files in os.walk(path):
        dirs.sort()
        for name in sorted(files):
            full = os.path.join(base, name)
            rel = os.path.relpath(full, path).replace(os.sep, "/")
            z.write(full, "PSPReader/%s/%s" % (dest, rel))


def package(version, plugins):
    variant = "plugins" if plugins else "lite"
    name = "PSPReader-Plugins-v%s.zip" if plugins else "PSPReader-v%s.zip"
    out = os.path.join(ROOT, "dist", name % version)
    eboot = os.path.join(ROOT, "dist", "build", variant, "EBOOT.PBP")
    if not os.path.isfile(eboot):
        sys.exit("missing %s: run tools/build_release.sh first" % eboot)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("README.txt", readme(version, plugins))
        z.writestr("PSPReader/books/", "")
        z.write(eboot, "PSPReader/EBOOT.PBP")
        for src, dest in COMMON + (PLUGINS_ONLY if plugins else []):
            add_tree(z, src, dest)
    print("%s: %d bytes" % (out, os.path.getsize(out)))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    package(sys.argv[1], plugins=False)
    package(sys.argv[1], plugins=True)
