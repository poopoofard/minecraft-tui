#!/bin/bash
# See LICENSE file for copyright and license details.
# Build the native libraries of LWJGL 3 that Minecraft needs on OpenIndiana.
# usage: lwjgl.sh lwjgl-source glfw-source outdir
[ $# = 3 ] || { echo "usage: $0 lwjgl-source glfw-source outdir" >&2; exit 1; }
set -u
L=$(cd "$1" && pwd)/modules/lwjgl; G=$(cd "$2" && pwd)/src; mkdir -p "$3"; OUT=$(cd "$3" && pwd)
W=$(mktemp -d); trap 'rm -r "${W:?}"' EXIT
J=$(dirname "$(dirname "$(readlink -f /usr/bin/javac)")")/include
H=$(cd "$(dirname "$0")" && pwd)
CF="-m64 -std=gnu11 -O2 -fPIC -pthread -DNDEBUG -D__EXTENSIONS__ -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -w"
JF="-include $H/compat.h -DLWJGL_LINUX -DLWJGL_x64 -I$J -I$J/solaris -I$L/core/src/main/c -I$L/core/src/main/c/linux"
fail=0
lib() { # name flags libs sources...
	local n=$1 f=$2 l=$3 s o; shift 3; mkdir -p "$W/$n"
	cat >"$W/cc" <<-EOF
		o=$W/$n/\$(basename \$1 .c).o
		gcc $CF $f -c -o \$o \$1 2>\$o.err || { echo "FAILED \$1"; grep error: \$o.err; }
	EOF
	printf '%s\n' "$@" | xargs -P 4 -n 1 sh "$W/cc"
	gcc -m64 -shared -pthread -Wl,-z,defs -Wl,-h,lib$n.so -o "$OUT/lib$n.so" "$W/$n"/*.o $l 2>&1 | grep -v '^collect2' | head -15
	[ -s "$OUT/lib$n.so" ] && echo "built lib$n.so" || { echo "NOT BUILT lib$n.so"; fail=1; }
}
lib lwjgl "$JF -DCOMPAT_FFI -I/usr/lib/amd64/libffi-3.2.1/include" "-lffi -lsocket" "$H/compat.c" "$L"/core/src/main/c/*.c "$L"/core/src/generated/c/*.c \
	$(ls "$L"/core/src/generated/c/linux/*.c | grep -Ev "uring|UIO")
lib lwjgl_opengl "$JF -I$L/opengl/src/main/c" "" $(ls "$L"/opengl/src/generated/c/*.c | grep -v WGL)
lib lwjgl_stb "$JF -isystem $L/stb/src/main/c" "-lm" "$L"/stb/src/generated/c/*.c
lib lwjgl_tinyfd "$JF -I$L/tinyfd/src/main/c" "" "$L"/tinyfd/src/main/c/*.c "$L"/tinyfd/src/generated/c/*.c
lib glfw "-D_GLFW_X11 -D_GLFW_BUILD_DLL -I$G/../include" "-lm -lrt -lX11" \
	"$G"/{context,init,input,monitor,platform,vulkan,window,egl_context,osmesa_context,null_init,null_monitor,null_window,null_joystick}.c \
	"$G"/{posix_module,posix_time,posix_thread,posix_poll,x11_init,x11_monitor,x11_window,xkb_unicode,glx_context}.c
ln -sf /usr/lib/amd64/libopenal.so.1 "$OUT/libopenal.so"
ln -sf /usr/lib/amd64/libfreetype.so.6 "$OUT/libfreetype.so"
exit $fail
