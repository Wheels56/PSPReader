#!/bin/bash
# Builds both release EBOOTs:
#   dist/build/lite/EBOOT.PBP     PSPReader (make PLUGINS=0, no Wi-Fi)
#   dist/build/plugins/EBOOT.PBP  PSPReader+Plugins
# Run from WSL (or any Linux with PSPDEV installed), then package with
#   python tools/package_release.py <version>
# The full build is left in place at the end.
set -e
export PSPDEV=${PSPDEV:-/usr/local/pspdev}
export PATH="$PSPDEV/bin:$PATH"
cd "$(dirname "$0")/.."
for variant in lite plugins; do
  make clean >/dev/null 2>&1
  if [ "$variant" = lite ]; then
    make -j8 PLUGINS=0 >/dev/null
  else
    make -j8 >/dev/null
  fi
  mkdir -p "dist/build/$variant"
  cp EBOOT.PBP "dist/build/$variant/EBOOT.PBP"
  echo "$variant: $(stat -c %s EBOOT.PBP) bytes"
done
