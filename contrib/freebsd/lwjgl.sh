#!/bin/sh
# See LICENSE file for copyright and license details.
# Get the native libraries of the LWJGL version that Minecraft needs on FreeBSD.
# usage: lwjgl.sh version [outdir], minecraft-tui looks in the default outdir
[ $# = 1 ] || [ $# = 2 ] || { echo "usage: $0 version [outdir]" >&2; exit 1; }
set -u
V=$1; OUT=${2:-${XDG_DATA_HOME:-$HOME/.local/share}/minecraft-tui/lwjgl/$V}
case $V in
""|.*|*..*|*[!0-9.]*) echo "invalid version $V" >&2; exit 1 ;;
esac
case $V-$(uname -m) in
2.*|*-amd64) ;;
*) echo "LWJGL 3 only works on amd64" >&2; exit 1 ;;
esac
case $V in
3.3.[4-9]*|3.3.[1-9][0-9]*|3.[4-9]*|3.[1-9][0-9]*|[4-9]*)
	echo "the launcher downloads the natives of LWJGL $V itself" >&2
	exit 1 ;;
esac
W=$(mktemp -d) || exit 1
trap 'rm -r "${W:?}"' 0
trap 'exit 1' INT HUP TERM
DEST=$OUT; OUT=$W/out; mkdir "$OUT"
finish() { # the launcher takes what is there, so only put complete results there
	mkdir -p "$DEST" && mv -f "$OUT"/* "$DEST" && echo "done: $DEST" && exit 0
	exit 1
}
cp "$(dirname "$0")/compat.h" "$W" || exit 1
GH=https://github.com
A=/usr/local/lib
N=$(sysctl -n hw.ncpu)
mkdir -p "$W/inc/X11"
echo '#include <stdlib.h>' >"$W/inc/alloca.h" # FreeBSD keeps alloca in stdlib.h, stb asks for it
: >"$W/inc/X11/X.h" # 3.2.2's DynamicLinkLoader includes X11 headers it does not use
: >"$W/inc/X11/Xlib.h"
echo '#include "jawt.h"' >"$W/inc/jawt_md.h" # JAWT wrappers need no X11 types

get() { # url dir
	mkdir -p "$W/$2" && echo "getting $1" && fetch -q -o "$W/$2.pkg" "$1" || exit 1
	tar -xf "$W/$2.pkg" -C "$W/$2" || exit 1
	set -- "$W/$2"/*; D=$1
}
syslib() { # name package, a library of the system
	[ -e "$A/$1" ] || { echo "$1 is missing, install $2" >&2; exit 1; }
	ln -sf "$A/$1" "$OUT/$1"
}

case $V in
2.*) # the package has the last release's native library
	[ -e "$A/lwjgl/liblwjgl64.so" ] || { echo "liblwjgl64.so is missing, install lwjgl" >&2; exit 1; }
	syslib libopenal.so openal-soft
	ln -sf "$A/lwjgl/liblwjgl64.so" "$OUT/liblwjgl64.so" || exit 1
	ln -sf "$A/libopenal.so" "$OUT/libopenal64.so" || exit 1
	finish ;;
esac

syslib libglfw.so glfw
syslib libopenal.so openal-soft
case $V in
3.3.2|3.3.3) syslib libfreetype.so freetype2 ;;
esac

J=$(ls -d /usr/local/openjdk*/include 2>/dev/null | sed 's|/usr/local/openjdk\([0-9]*\)/include|\1 &|' |
	sort -n | tail -1 | cut -d' ' -f2)
[ -n "$J" ] && [ -f "$J/jni.h" ] || { echo "jni.h is missing, install openjdk21 or newer" >&2; exit 1; }
get $GH/LWJGL/lwjgl3/archive/refs/tags/$V.tar.gz lwjgl; L=$D/modules/lwjgl
CF="-m64 -std=gnu11 -O2 -fPIC -pthread -DNDEBUG -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -w"
JF="-include $W/compat.h -DLWJGL_LINUX -DLWJGL_x64 -I$W/inc -I$J -I$J/freebsd -I$L/core/src/main/c -I$L/core/src/main/c/linux"
fail=0
objs() { # name flags sources...
	local n=$1 f=$2; shift 2; mkdir -p "$W/$n"
	cat >"$W/cc" <<-EOF
		o=$W/$n/\$(basename \$1).o
		cc $CF $f -c -o \$o \$1 2>\$o.err || { echo "FAILED \$1"; grep error: \$o.err; exit 1; }
	EOF
	printf '%s\n' "$@" | xargs -P "$N" -n 1 sh "$W/cc" || fail=1
}
lib() { # name flags libs sources...
	local n=$1 f=$2 l=$3; shift 3; objs $n "$f" "$@"
	cc -m64 -shared -pthread -Wl,-z,defs -Wl,-soname,lib$n.so -o "$OUT/lib$n.so" "$W/$n"/*.o $l >"$W/$n.log" 2>&1 &&
		echo "built lib$n.so" || { head -15 "$W/$n.log"; echo "NOT BUILT lib$n.so"; fail=1; }
}

# what it calls C with
if [ -d "$L/core/src/main/c/dyncall" ]; then
	get https://dyncall.org/r1.0/dyncall-1.0.tar.gz dyncall
	CC="-I$D/dyncall -I$D/dyncallback -I$D/dynload"
	objs lwjgl "$CC" \
		"$D/dyncall/dyncall_vector.c" "$D/dyncall/dyncall_api.c" \
		"$D/dyncall/dyncall_callvm.c" "$D/dyncall/dyncall_callvm_base.c" \
		"$D/dyncall/dyncall_callf.c" "$D/dyncall/dyncall_struct.c" \
		"$D/dyncall/dyncall_call.S" \
		"$D/dyncallback/dyncall_callback.c" "$D/dyncallback/dyncall_thunk.c" \
		"$D/dyncallback/dyncall_alloc_wx.c" "$D/dyncallback/dyncall_args.c" \
		"$D/dyncallback/dyncall_callback_arch.S" \
		"$D/dynload/dynload.c" "$D/dynload/dynload_syms.c"
else
	get $GH/libffi/libffi/releases/download/v3.8.0/libffi-3.8.0.tar.gz libffi
	(cd "$D" && CC=cc ./configure --disable-shared --disable-docs --disable-dependency-tracking) >"$W/ffi.log" 2>&1
	I=$(dirname "$(ls "$D"/*/fficonfig.h "$D"/fficonfig.h 2>/dev/null | head -1)")
	[ -f "$I/include/ffi.h" ] || { tail "$W/ffi.log"; exit 1; }
	CC="-DCOMPAT_FFI -DHAVE_CONFIG_H -I$I -I$I/include -I$D/include -I$D/src/x86"
	objs lwjgl "$CC" "$D"/src/prep_cif.c "$D"/src/types.c "$D"/src/raw_api.c \
		"$D"/src/java_raw_api.c "$D"/src/closures.c "$D"/src/tramp.c \
		"$D"/src/x86/ffi64.c "$D"/src/x86/ffiw64.c \
		"$D"/src/x86/unix64.S "$D"/src/x86/win64.S
fi
lib lwjgl "$JF $CC" "" "$L"/core/src/main/c/*.c "$L"/core/src/generated/c/*.c \
	"$L"/jawt/src/generated/c/*.c \
	$(ls "$L"/core/src/generated/c/linux/*.c | grep -Ev 'uring|UIO')
lib lwjgl_opengl "$JF -I$L/opengl/src/main/c" "" $(ls "$L"/opengl/src/generated/c/*.c | grep -v WGL)
lib lwjgl_stb "$JF -isystem $L/stb/src/main/c" "-lm" "$L"/stb/src/generated/c/*.c
lib lwjgl_tinyfd "$JF -I$L/tinyfd/src/main/c" "" "$L"/tinyfd/src/main/c/*.c "$L"/tinyfd/src/generated/c/*.c

[ $fail = 0 ] && finish
echo "failed, nothing was installed" >&2
exit 1
