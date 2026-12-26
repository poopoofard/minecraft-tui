# minecraft-tui - minimal Minecraft launcher
# See LICENSE file for copyright and license details.
.POSIX:

include config.mk

LIB = util.o json.o net.o zip.o inst.o content.o meta.o java.o auth.o launch.o modrinth.o
OBJ = $(LIB) ui.o main.o
HDR = auth.h content.h inst.h java.h json.h launch.h meta.h modrinth.h net.h ui.h util.h zip.h
TESTS = tests/util tests/json tests/net tests/zip tests/inst tests/content tests/meta \
	tests/auth tests/launch tests/modrinth

all: minecraft-tui

config.h:
	cp config.def.h $@

.c.o:
	$(CC) -c $(CFLAGS) -o $@ $<

$(OBJ): config.h config.mk $(HDR)

minecraft-tui: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDFLAGS)

$(TESTS): $(LIB)
	$(CC) $(CFLAGS) -I. -o $@ $@.c $(LIB) $(LDFLAGS)

check: $(TESTS)
	@for t in $(TESTS); do echo "$$t"; ./$$t || exit 1; done

clean:
	rm -f minecraft-tui $(OBJ) $(TESTS) minecraft-tui-$(VERSION).tar.gz

dist: clean
	mkdir -p minecraft-tui-$(VERSION)
	cp -R LICENSE README.md Makefile config.mk config.def.h minecraft-tui.1 *.c \
		$(HDR) tests minecraft-tui-$(VERSION)
	tar -czf minecraft-tui-$(VERSION).tar.gz minecraft-tui-$(VERSION)
	rm -rf minecraft-tui-$(VERSION)

install: all
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(MANPREFIX)/man1
	cp -f minecraft-tui $(DESTDIR)$(PREFIX)/bin
	chmod 755 $(DESTDIR)$(PREFIX)/bin/minecraft-tui
	sed "s/VERSION/$(VERSION)/g" minecraft-tui.1 > $(DESTDIR)$(MANPREFIX)/man1/minecraft-tui.1
	chmod 644 $(DESTDIR)$(MANPREFIX)/man1/minecraft-tui.1

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/minecraft-tui $(DESTDIR)$(MANPREFIX)/man1/minecraft-tui.1

.PHONY: all check clean dist install uninstall
