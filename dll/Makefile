CC      = x86_64-w64-mingw32-gcc
CFLAGS  = -O2 -Wall -Wextra -std=c11 -Iminhook/include
MH_SRC  = minhook/src/buffer.c minhook/src/hook.c minhook/src/trampoline.c minhook/src/hde/hde64.c
LDFLAGS = -shared -static-libgcc -Wl,--enable-stdcall-fixup -s -lshell32 -lole32 -luuid

GAME_DIR ?= $(HOME)/.local/share/Steam/steamapps/common/Heretic + Hexen
VERSION  ?= dev
CFLAGS  += -DHM_VERSION=\"$(VERSION)\"

all: winhttp.dll

proxy_stubs.S winhttp.def proxy_names.h &: gen_proxy.py winhttp_exports.txt
	python3 -I gen_proxy.py

menu_patch.h: gen_menu.py ../ui/patch_menu.py ../ui/hx.js
	python3 -I gen_menu.py

winhttp.dll: main.c game.c players.c menu.c game.h menu_patch.h proxy_stubs.S winhttp.def proxy_names.h
	$(CC) $(CFLAGS) -o $@ main.c game.c players.c menu.c $(MH_SRC) proxy_stubs.S winhttp.def $(LDFLAGS)

install: winhttp.dll
	cp winhttp.dll "$(GAME_DIR)/winhttp.dll"

uninstall:
	rm -f "$(GAME_DIR)/winhttp.dll" "$(GAME_DIR)/hexenmod.log" "$(GAME_DIR)/menu/index.js"
	-rmdir "$(GAME_DIR)/menu"

dist: winhttp.dll
	rm -rf ../build/pkg && mkdir -p ../build/pkg
	cp winhttp.dll ../release/README.txt ../build/pkg/
	cp minhook/LICENSE.txt ../build/pkg/LICENSE-MinHook.txt
	cp ../LICENSE ../build/pkg/LICENSE.txt
	cd ../build/pkg && rm -f ../coop-saves-$(VERSION).zip && zip -q -X ../coop-saves-$(VERSION).zip *
	@echo "build/coop-saves-$(VERSION).zip"

clean:
	rm -f winhttp.dll proxy_stubs.S winhttp.def proxy_names.h menu_patch.h

.PHONY: all install uninstall dist clean
