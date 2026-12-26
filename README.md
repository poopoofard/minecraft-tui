# minecraft-tui

minecraft-tui is a minimal Minecraft launcher for the terminal. It manages
instances, accounts, Java runtimes, mods and worlds in a Prism Launcher
compatible data directory, is keyboard driven, and is configured by editing
`config.h`.

## Features

- Instances for vanilla, Fabric, Quilt, Forge and NeoForge, with groups and
  play time.
- Downloads game files, libraries and assets from the meta server, with
  optional automatic Java runtime downloads.
- Manages mods, resource packs, shaders, worlds and screenshots per instance:
  toggle, delete, update, add from local files or add from Modrinth.
- Browsing and installing Modrinth modpacks, `.mrpack` import, Prism instance
  zip import and export.
- Microsoft device code login, offline profiles and import of valid sessions
  from Prism Launcher.
- Foreground launch from the command line with `-l`, plus a full-screen curses
  interface.
- Colours, programs and defaults set in `config.h`.

## What it deliberately does not do

- No CurseForge support, since it requires an API key.
- No skins, no mod icons.
- No themes or colours beyond `config.h`.
- No background service, no self-updater, no telemetry.

## Requirements

- C compiler, `make`, `pkg-config`
- ncursesw, libcurl, libarchive, OpenSSL libcrypto
- at run time `cp`, `rm` and, for logs and notes, a pager and an editor

Java is optional: if no installed Java matches an instance, minecraft-tui can
download a runtime.

## Installation

Edit `config.mk` to change `PREFIX` or `VERSION`, then:

	make
	make install

`make` copies `config.def.h` to `config.h` if it does not exist yet.
`make check` runs the tests, `make check-ui` those of the interface (needs
python), and `make uninstall` removes the binary and man
page.

### OpenIndiana

	pkg install developer/gcc-14 developer/build/pkg-config system/header

then uncomment the OpenIndiana lines at the end of `config.mk` and build as
above. Java runtimes are not downloaded there, install one with `pkg`, such as
`runtime/java/openjdk21`.

Nobody publishes LWJGL, the library the game uses for graphics, sound and input,
for illumos, so you have to build it. Look up the version the game uses in the
`libraries/org/lwjgl/lwjgl` directory once the first start has failed; this is
for 3.3.3, that of Minecraft 1.21.1:

	curl -LO https://github.com/LWJGL/lwjgl3/archive/refs/tags/3.3.3.tar.gz
	curl -LO https://github.com/glfw/glfw/archive/refs/tags/3.4.tar.gz
	for i in 3.3.3 3.4; do python3 -m tarfile -e $i.tar.gz; done
	contrib/openindiana/lwjgl.sh lwjgl3-3.3.3 glfw-3.4 ~/lwjgl-3.3.3

Then set the JVM arguments of the instance to

	-Dorg.lwjgl.librarypath=/export/home/you/lwjgl-3.3.3 -XX:+UseSerialGC

The second one avoids a crash of OpenJDK 21 in its default garbage collector.
LWJGL complains about incompatible versions because these are not its own
builds; that is harmless. The game needs OpenGL 3.2.

## Running

	minecraft-tui

starts the curses interface on the instances screen. Press `?` on any screen
for its keys. Use `-d` to select another data directory; the default is
`$MCTUI_DIR`, or `$XDG_DATA_HOME/minecraft-tui`, or
`~/.local/share/minecraft-tui`.

To launch an instance in the foreground without curses:

	minecraft-tui -l <instance> [-D | -o] [-w <world>] [-s <server>]

`-L` lists instances as `id<TAB>name<TAB>mcver<TAB>loader`. See
minecraft-tui(1) for all options.

## Configuration

Copy `config.def.h` to `config.h` and edit it, then rebuild. It contains the
network URLs, download and cache limits, the Microsoft client id, default
memory and JVM arguments, the automatic Java download switch, the opener,
editor and pager programs, timeout and colour table.

## Sharing data with Prism Launcher

	minecraft-tui -d ~/.local/share/PrismLauncher

uses the same instances, libraries and assets as Prism Launcher. Accounts are
kept in the separate file `mctui-accounts.json` in that directory; Prism's
`accounts.json` is only read when you press `p` on the accounts screen. Do not
run the same instance from both programs at the same time.

## Microsoft login

Microsoft login needs your own Azure application client id:

1. Register an application at portal.azure.com (Microsoft Entra ID, App
   registrations) for personal Microsoft accounts only.
2. Enable "Allow public client flows".
3. Request Minecraft API permission with the form at
   https://aka.ms/mce-reviewappid.
4. Set `msaclientid` in `config.h`, or export `$MCTUI_CLIENT_ID`.

Until then you can import a still valid session from Prism by pressing `p` on
the accounts screen (it lasts until token expiry, about a day), or play the
demo with `D` on the instances screen. Offline profiles need one account which
proved ownership first.

## Credits

Game metadata comes from Prism Launcher's meta server, and content from the
Modrinth API. minecraft-tui is not affiliated with Mojang, Microsoft or Prism
Launcher.

## License

MIT/X Consortium license, see LICENSE.
