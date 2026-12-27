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
  add local files, delete, and for mods, resource packs and shaders enable
  or disable, update and add from Modrinth.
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

- C99 compiler, `make`, `pkg-config`
- ncursesw, libcurl, libarchive, OpenSSL libcrypto
- at run time `cp`, `rm`, `sh`, the configured opener, and for logs and
  notes a pager and an editor

The code is C99 and uses only POSIX.1-2001 (XSI), apart from ncurses,
libcurl, libarchive and libcrypto.

Java is optional: if no installed Java matches an instance, minecraft-tui can
download a runtime.

## Installation

Edit `config.mk` to change `PREFIX` or `VERSION`, then:

	make
	make install

`make` copies `config.def.h` to `config.h` if it does not exist yet.
`make check` runs the tests, and `make uninstall` removes the binary and man
page.

### OpenIndiana

	pkg install developer/gcc-14 developer/build/pkg-config system/header

then uncomment the OpenIndiana lines at the end of `config.mk` and build as
above. Java runtimes are not downloaded there, and nobody publishes the natives
of LWJGL, which the game uses for graphics, sound and input. What to install
depends on the version of Minecraft:

| Minecraft        | Java                     | LWJGL |
|------------------|--------------------------|-------|
| 1.0 - 1.12.2     | `runtime/java/openjdk8`  | 2.9.4 |
| 1.14.3 - 1.16.5  | `runtime/java/openjdk8`  | 3.2.2 |
| 1.17 - 1.18.2    | `runtime/java/openjdk17` | 3.2.2 |
| 1.19 - 1.20.1    | `runtime/java/openjdk17` | 3.3.1 |
| 1.20.2 - 1.20.4  | `runtime/java/openjdk17` | 3.3.2 |
| 1.20.5 - 1.21.11 | `runtime/java/openjdk21` | 3.3.3 |
| 26.1 - 26.2      | `runtime/java/openjdk25` | 3.4.1 |
| 26.3 - 26.4.1    | `runtime/java/openjdk25` | 3.4.3 |

For 26.1 and newer:

	pkg install runtime/java/openjdk25 library/sdl3 developer/build/cmake developer/build/ninja

then run `contrib/openindiana/lwjgl.sh` with the LWJGL version from the
table (3.4.1 for 26.1 - 26.2, 3.4.3 for 26.3 - 26.4.1).

The others only need the Java package and the script with their LWJGL version.
LWJGL 3 is built with the headers of `runtime/java/openjdk21` or newer. The
launcher finds the result on its own, and says what to run when the natives for
an instance are missing. LWJGL complains about incompatible versions because
these are not its own builds; that is harmless. Without a graphics driver use low
video settings.

### FreeBSD

	pkg install pkgconf curl

then uncomment the FreeBSD lines at the end of `config.mk` and build as above;
the base system `make` and `cc` are enough for `make check`. Java runtimes are
not downloaded there, install the one your version of Minecraft needs; 1.13
does not work:

| Minecraft        | Java        | LWJGL |
|------------------|-------------|-------|
| 1.0 - 1.12.2     | `openjdk8`  | 2.9.4 |
| 1.14 - 1.14.2    | `openjdk8`  | 3.2.1 |
| 1.14.3 - 1.16.5  | `openjdk8`  | 3.2.2 |
| 1.17 - 1.18.2    | `openjdk17` | 3.2.2 |
| 1.19 - 1.20.1    | `openjdk17` | 3.3.1 |
| 1.20.2 - 1.20.4  | `openjdk17` | 3.3.2 |
| 1.20.5 - 1.21.11 | `openjdk21` | 3.3.3 |
| 26.1 and newer   | `openjdk25` | -     |

Since 26.1 only `openal-soft` is needed besides Java on amd64: the launcher
downloads the natives that LWJGL publishes for FreeBSD. The older versions of
LWJGL have none, so get them with the version from the table, for 1.21 for
example:

	pkg install openjdk21 glfw openal-soft freetype2
	contrib/freebsd/lwjgl.sh 3.3.3

For 2.9.4 the script only needs the packages `lwjgl` and `openal-soft`. The
launcher finds the result on its own, and says what to run when it is missing.
LWJGL complains about incompatible versions of these builds; that is harmless.
LWJGL 3 only works on amd64.

Without a graphics driver, as in most virtual machines, Minecraft 26.3 and newer
find no "matching GLX visual" unless `SDL_VIDEO_FORCE_EGL=1` is in the
environment.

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
editor and pager programs, the UI refresh and kill timeouts and the colour
table.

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
the accounts screen (it lasts until token expiry, about a day), add an
offline profile there with `f`, or play the demo with `D` on the instances
screen.

## Credits

Game metadata comes from Prism Launcher's meta server, and content from the
Modrinth API. minecraft-tui is not affiliated with Mojang, Microsoft or Prism
Launcher.

## License

MIT/X Consortium license, see LICENSE.
