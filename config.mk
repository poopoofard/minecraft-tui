# minecraft-tui version
VERSION = 0.1

# paths
PREFIX = /usr/local
MANPREFIX = $(PREFIX)/share/man

PKG_CONFIG = pkg-config
PKGS = ncursesw libcurl libarchive libcrypto

INCS = `$(PKG_CONFIG) --cflags $(PKGS)`
LIBS = `$(PKG_CONFIG) --libs $(PKGS)`

# flags
# POSIX.1-2001 with XSI, whatever the .pc files say; __EXTENSIONS__ is for the headers of libraries on illumos
CPPFLAGS = -U_DEFAULT_SOURCE -U_XOPEN_SOURCE -D_XOPEN_SOURCE=600 -D__EXTENSIONS__ -DNCURSES_WIDECHAR=1 \
	-D_FILE_OFFSET_BITS=64
CFLAGS = -std=c99 -pedantic -Wall -Wextra -Wno-unused-parameter -Os $(INCS)

CC = cc

# OpenIndiana, uncomment
#CC = gcc -m64
# with the openssl that libcurl uses
#PKG_CONFIG = PKG_CONFIG_PATH=/usr/openssl/3/lib/amd64/pkgconfig:/usr/lib/amd64/pkgconfig pkg-config
#PKGS = libcurl libarchive libcrypto
#INCS = -I/usr/include/ncurses `$(PKG_CONFIG) --cflags $(PKGS)`
#LIBS = -lncursesw -lsocket `$(PKG_CONFIG) --libs $(PKGS)`

# FreeBSD, uncomment
# its headers hide too much from _XOPEN_SOURCE and use _Generic
#CPPFLAGS = -Wno-c11-extensions -DNCURSES_WIDECHAR=1 -DVERSION=\"$(VERSION)\"
# libarchive is in the base system, without a .pc file
#PKGS = ncursesw libcurl libcrypto
#LIBS = -larchive `$(PKG_CONFIG) --libs $(PKGS)`
