# minecraft-tui - minimal Minecraft launcher
# See LICENSE file for copyright and license details.
.POSIX:

include config.mk

LIB = util.o json.o net.o zip.o inst.o content.o meta.o java.o auth.o launch.o modrinth.o
OBJ = $(LIB) ui.o main.o
TESTS = tests/util tests/json tests/net tests/zip tests/inst tests/content tests/meta \
	tests/java tests/auth tests/launch tests/modrinth

all: minecraft-tui

config.h:
	cp config.def.h $@

.SUFFIXES:
.SUFFIXES: .c .o

.c.o:
	$(CC) -c $(CFLAGS) $(CPPFLAGS) -DVERSION=\"$(VERSION)\" -o $@ $<

$(OBJ): config.h config.mk mctui.h

minecraft-tui: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDFLAGS) $(LIBS)

$(TESTS): $(LIB) tests/test.h

.c:
	$(CC) $(CFLAGS) $(CPPFLAGS) -DVERSION=\"$(VERSION)\" -o $@ $< $(LIB) $(LDFLAGS) $(LIBS)

check: $(TESTS) FORCE
	@for t in $(TESTS); do echo "$$t"; ./$$t || exit 1; done

clean: FORCE
	rm -f minecraft-tui $(OBJ) $(TESTS) minecraft-tui-$(VERSION).tar.gz

dist: clean FORCE
	mkdir -p minecraft-tui-$(VERSION)
	cp -R LICENSE README.md Makefile config.mk config.def.h mctui.h minecraft-tui.1 *.c \
		tests contrib minecraft-tui-$(VERSION)
	tar -cf - minecraft-tui-$(VERSION) | gzip >minecraft-tui-$(VERSION).tar.gz
	rm -rf minecraft-tui-$(VERSION)

install: all FORCE
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(MANPREFIX)/man1
	cp -f minecraft-tui $(DESTDIR)$(PREFIX)/bin
	chmod 755 $(DESTDIR)$(PREFIX)/bin/minecraft-tui
	sed "s/VERSION/$(VERSION)/g" minecraft-tui.1 > $(DESTDIR)$(MANPREFIX)/man1/minecraft-tui.1
	chmod 644 $(DESTDIR)$(MANPREFIX)/man1/minecraft-tui.1

uninstall: FORCE
	rm -f $(DESTDIR)$(PREFIX)/bin/minecraft-tui $(DESTDIR)$(MANPREFIX)/man1/minecraft-tui.1

FORCE:
	@:
