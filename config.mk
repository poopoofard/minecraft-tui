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
CPPFLAGS = -D_DEFAULT_SOURCE -D__EXTENSIONS__ -U_XOPEN_SOURCE -D_XOPEN_SOURCE=700 -D_FILE_OFFSET_BITS=64 -DVERSION=\"$(VERSION)\"
CFLAGS = -std=c99 -pedantic -Wall -Wextra -Wno-unused-parameter -Os $(INCS) $(CPPFLAGS)
LDFLAGS = $(LIBS)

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
