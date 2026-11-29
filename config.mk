_VERSION = 0.1
VERSION  = $(_VERSION)

PKG_CONFIG = pkg-config

# Install locations
PREFIX     = /usr/local
BINDIR     = $(PREFIX)/bin
DATADIR    = $(PREFIX)/share
SYSCONFDIR = /etc

# SceneFX 0.5 needs the wlroots 0.20 ABI.
WLR_INCS = `$(PKG_CONFIG) --cflags wlroots-0.20`
WLR_LIBS = `$(PKG_CONFIG) --libs wlroots-0.20`

# XWayland support (comment both lines out to build without it).
XWAYLAND = -DXWAYLAND
XLIBS    = xcb xcb-icccm

CC = cc
