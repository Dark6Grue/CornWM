#!/bin/sh
# CornWM installer: deps -> build -> install -> session entry.
# Usage:  curl -fsSL https://raw.githubusercontent.com/YOURUSER/cornwm/main/install.sh | sh
set -eu

REPO="${CORNWM_REPO:-https://github.com/YOURUSER/cornwm.git}"
PREFIX="${PREFIX:-/usr/local}"

say() { printf '\033[1;33m[cornwm]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[cornwm]\033[0m %s\n' "$*" >&2; exit 1; }

SUDO=""
[ "$(id -u)" -ne 0 ] && { command -v sudo >/dev/null 2>&1 && SUDO="sudo" || die "need root or sudo"; }

. /etc/os-release 2>/dev/null || true
ID_ALL="${ID:-} ${ID_LIKE:-}"

say "Installing dependencies..."
case "$ID_ALL" in
	*arch*)
		$SUDO pacman -S --needed --noconfirm base-devel git pkgconf wlroots0.18 wayland wayland-protocols libxkbcommon ;;
	*debian*|*ubuntu*)
		$SUDO apt-get update
		$SUDO apt-get install -y build-essential git pkg-config libwlroots-0.18-dev libwayland-dev wayland-protocols libxkbcommon-dev ;;
	*fedora*)
		$SUDO dnf install -y gcc make git pkgconf-pkg-config wlroots0.18-devel wayland-devel wayland-protocols-devel libxkbcommon-devel ;;
	*void*)
		$SUDO xbps-install -Sy base-devel git pkg-config wlroots0.18-devel wayland-devel wayland-protocols libxkbcommon-devel ;;
	*)
		die "Unsupported distro. Install wlroots 0.18 (dev), wayland, wayland-protocols, xkbcommon, pkg-config, a C compiler and make, then run: make && sudo make install" ;;
esac

pkg-config --exists wlroots-0.18 || die "wlroots 0.18 not found on this distro (older releases ship 0.17). Build wlroots 0.18 from source first."

if [ -f cornwm.c ] && [ -f Makefile ]; then
	SRC="$PWD"
else
	SRC="$(mktemp -d)"
	say "Cloning $REPO ..."
	git clone --depth 1 "$REPO" "$SRC"
fi

say "Building..."
make -C "$SRC" clean
make -C "$SRC"

say "Installing to $PREFIX/bin ..."
$SUDO make -C "$SRC" install PREFIX="$PREFIX"

say "Registering login session..."
$SUDO mkdir -p /usr/share/wayland-sessions
printf '%s\n' '[Desktop Entry]' 'Name=CornWM' 'Comment=Tiny scrolling/tiling Wayland compositor' \
	"Exec=$PREFIX/bin/cornwm -s foot" 'Type=Application' | $SUDO tee /usr/share/wayland-sessions/cornwm.desktop >/dev/null

say "Done. Pick CornWM at your login screen, or from a TTY run: cornwm -s foot"
say "Keybinds live in config.h (edit, then 'make && sudo make install')."
