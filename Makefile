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

.c.o:
	$(CC) -c $(CFLAGS) -o $@ $<

$(OBJ): config.h config.mk mctui.h

minecraft-tui: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LDFLAGS)

tests/%: tests/%.c $(LIB) tests/test.h
	$(CC) $(CFLAGS) -std=gnu99 -Wno-pedantic -o $@ $< $(LIB) $(LDFLAGS)

check: $(TESTS)
	@for t in $(TESTS); do echo "$$t"; ./$$t || exit 1; done

# drive the interface in a pseudo terminal
check-ui:
	python3 tests/ui.py
	python3 tests/main.py

clean:
	rm -f minecraft-tui $(OBJ) $(TESTS) minecraft-tui-$(VERSION).tar.gz

dist: clean
	mkdir -p minecraft-tui-$(VERSION)
	cp -R LICENSE README.md Makefile config.mk config.def.h mctui.h minecraft-tui.1 *.c \
		tests contrib minecraft-tui-$(VERSION)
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

.PHONY: all check check-ui clean dist install uninstall
