TARGET = PSPReader
OBJS = src/core/main.o src/core/debug_logger.o lib/pugixml/pugixml.o lib/miniz/miniz.o src/epub/epub_reader.o src/input/input_handler.o src/renderer/text_renderer.o src/renderer/cover_renderer.o src/parser/html_text_extractor.o src/library/library_manager.o src/text/hyphenator.o src/text/font_catalog.o src/text/script_runs.o src/text/json_lite.o src/zotero/zotero_api.o src/zotero/zotero_client.o src/zotero/zotero_shelf.o src/zotero/zotero_sync.o src/text/epub_cfi.o src/zotero/zotero_service.o src/core/library_screen.o src/core/plugins_screen.o src/plugins/plugins.o src/plugins/zotero_plugin.o src/calibre/calibre_api.o src/plugins/calibre_plugin.o src/net/net.o

INCDIR = include lib/pugixml lib/miniz $(shell psp-config --psp-prefix)/include/SDL2
CFLAGS = -O2 -G0 -Wall
CXXFLAGS = $(CFLAGS)
ASFLAGS = $(CFLAGS)

LIBDIR =
LDFLAGS =
# curl/mbedTLS before zlib. The C library socket glue (-lcglue) must come
# before the PSP network libraries, or socket read/write get mis-linked
# ("could not fixup imports") and return garbage byte counts.
LIBS = -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lSDL2_ttf -lharfbuzz -lfreetype -lbz2 -lSDL2_image -lSDL2main -lSDL2 -lGL -lz -lstdc++ -lpng -ljpeg -lpspvfpu -lpsphprm -lpspaudio -lpspvram -lpspgu -lpspgum -lpsppower -lpsprtc -lpspdebug -lpspdisplay -lpspge -lpspctrl -lpthreadglue -lpthread -lcglue -lpspwlan -lpspnet_apctl -lpspnet_resolver -lpspnet_inet -lpspnet -lpsputility

# make PLUGINS=0 builds PSPReader without plugins (the "PSPReader"
# package): no Wi-Fi, curl or Mbed TLS in the EBOOT, and no memory set
# aside for them. Run make clean when switching between the two.
# (ZOTERO=0, from 2.2, means the same.)
PLUGINS ?= 1
ifeq ($(ZOTERO),0)
PLUGINS := 0
endif
ifeq ($(PLUGINS),0)
OBJS := $(filter-out src/zotero/zotero_client.o src/zotero/zotero_service.o src/plugins/zotero_plugin.o src/plugins/calibre_plugin.o src/net/net.o,$(OBJS)) src/plugins/no_plugins.o
LIBS := $(filter-out -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lpspwlan -lpspnet_apctl -lpspnet_resolver -lpspnet_inet -lpspnet,$(LIBS))
CFLAGS += -DPSPREADER_LITE
endif

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = PSPReader
PSP_EBOOT_ICON = ICON0.PNG
PSP_EBOOT_PIC1 = PIC1.PNG
PSP_EBOOT_ADATA = fonts/Inter-Regular.ttf

PSPSDK=$(shell psp-config --pspsdk-path 2>/dev/null)
# Guarded so host-side tooling (make host-test) works without the PSP
# SDK installed; on a machine with psp-config nothing changes.
ifneq ($(strip $(PSPSDK)),)
include $(PSPSDK)/lib/build.mak
endif

# --- Host-side tests (no PSP toolchain needed) ---
# Regression tests for the HTML extractor and the shared blank-line
# layout logic. The only PSP dependencies (TextStyle via the
# SDL2-needing text_renderer.h; DebugLogger) are stubbed in tests/stubs,
# so this builds and runs on any host.
HOSTCXX ?= c++
# -g1 works with both GCC and Clang (-gline-tables-only is Clang-only).
HOSTDBGFLAGS ?= -g1

.PHONY: host-test
host-test: tests/host_test.cpp tests/stubs/text_renderer.h \
           tests/stubs/debug_logger.h tests/stubs/html_text_extractor.h \
           src/core/blank_line_layout.h \
           src/parser/html_text_extractor.cpp src/text/hyphenator.cpp \
           include/hyphenator.h hyph/en.pat \
           src/text/font_catalog.cpp include/font_catalog.h \
           src/text/script_runs.cpp include/script_runs.h \
           src/text/json_lite.cpp include/json_lite.h \
           src/zotero/zotero_api.cpp include/zotero_api.h \
           src/zotero/zotero_shelf.cpp include/zotero_shelf.h \
           src/zotero/zotero_sync.cpp include/zotero_sync.h \
           src/text/epub_cfi.cpp include/epub_cfi.h \
           src/calibre/calibre_api.cpp include/calibre_api.h
	cmp -s tests/stubs/html_text_extractor.h include/html_text_extractor.h || { echo 'tests/stubs/html_text_extractor.h is out of sync with include/html_text_extractor.h - refresh it with: cp include/html_text_extractor.h tests/stubs/'; exit 1; }
	$(HOSTCXX) -std=c++11 -Wall -Wextra $(HOSTDBGFLAGS) \
	  -fsanitize=address,undefined \
	  -Itests/stubs -Isrc/core -Iinclude -Ilib/pugixml tests/host_test.cpp \
	  src/parser/html_text_extractor.cpp src/text/hyphenator.cpp \
	  src/text/font_catalog.cpp src/text/script_runs.cpp \
	  src/text/json_lite.cpp src/zotero/zotero_api.cpp \
	  src/zotero/zotero_shelf.cpp src/zotero/zotero_sync.cpp \
	  src/text/epub_cfi.cpp src/calibre/calibre_api.cpp \
	  lib/pugixml/pugixml.cpp -o host-test
	./host-test --fuzz 20000; rc=$$?; rm -f host-test; rm -rf host-test.dSYM; exit $$rc
