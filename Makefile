PKGS = wlroots-0.18 wayland-server xkbcommon
WAYLAND_PROTOCOLS = $(shell pkg-config --variable=pkgdatadir wayland-protocols)
WAYLAND_SCANNER = $(shell pkg-config --variable=wayland_scanner wayland-scanner)
PREFIX ?= /usr/local
CFLAGS += -Os -Wall -Wextra -ffunction-sections -fdata-sections -DWLR_USE_UNSTABLE -I. $(shell pkg-config --cflags $(PKGS))
LDFLAGS += -Wl,--gc-sections -s
LDLIBS = $(shell pkg-config --libs $(PKGS))

cornwm: cornwm.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

cornwm.o: cornwm.c config.h xdg-shell-protocol.h

xdg-shell-protocol.h:
	$(WAYLAND_SCANNER) server-header $(WAYLAND_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml $@

install: cornwm
	install -Dm755 cornwm $(DESTDIR)$(PREFIX)/bin/cornwm

clean:
	rm -f cornwm cornwm.o xdg-shell-protocol.h

.PHONY: install clean
