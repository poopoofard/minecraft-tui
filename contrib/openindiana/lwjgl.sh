#!/bin/sh
# See LICENSE file for copyright and license details.
# Get the native libraries of the LWJGL version that Minecraft needs on OpenIndiana.
# usage: lwjgl.sh version [outdir], minecraft-tui looks in the default outdir
[ $# = 1 ] || [ $# = 2 ] || { echo "usage: $0 version [outdir]" >&2; exit 1; }
set -u
V=$1; OUT=${2:-${XDG_DATA_HOME:-$HOME/.local/share}/minecraft-tui/lwjgl/$V}
W=$(mktemp -d) || exit 1
trap 'rm -r "${W:?}"' 0
trap 'exit 1' INT HUP TERM
DEST=$OUT; OUT=$W/out; mkdir "$OUT"
finish() { # the launcher takes what is there, so only put complete results there
	mkdir -p "$DEST" && mv -f "$OUT"/* "$DEST" && echo "done: $DEST" && exit 0
	exit 1
}
H=$(cd "$(dirname "$0")" && pwd)
GH=https://github.com
A=/usr/lib/amd64

get() { # url dir
	mkdir -p "$W/$2" && echo "getting $1" && curl -fsSL -o "$W/$2.pkg" "$1" || exit 1
	case $1 in
	*.zip) python3 -I -m zipfile -e "$W/$2.pkg" "$W/$2" ;;
	*) python3 -I -m tarfile -e "$W/$2.pkg" "$W/$2" ;;
	esac || exit 1
	set -- "$W/$2"/*; D=$1
}
syslib() { # name package, a library of the system
	[ -e "$A/$1" ] || { echo "$1 is missing, install $2" >&2; exit 1; }
	ln -sf "$A/$1" "$OUT/${1%.so.*}.so"
}

syslib libopenal.so.1 library/audio/openal
case $V in
2.*) # the last release has natives for solaris, those of newer nightlies are the same
	get https://downloads.sourceforge.net/project/java-game-lib/Official%20Releases/LWJGL%202.9.3/lwjgl-2.9.3.zip lwjgl
	cp "$D/native/solaris/liblwjgl64.so" "$OUT" && ln -sf "$A/libopenal.so.1" "$OUT/libopenal64.so" || exit 1
	finish ;;
esac
syslib libfreetype.so.6 system/library/freetype-2
case $V in
3.4*) for i in cmake ninja; do
		command -v $i >/dev/null || { echo "$i is missing, install developer/build/$i" >&2; exit 1; }
	done ;;
esac

J=$(dirname "$(dirname "$(readlink -f /usr/bin/javac)")")/include
[ -f "$J/jni.h" ] || { echo "jni.h is missing, install runtime/java/openjdk21" >&2; exit 1; }
get $GH/LWJGL/lwjgl3/archive/refs/tags/$V.tar.gz lwjgl; L=$D/modules/lwjgl
CF="-m64 -std=gnu11 -O2 -fPIC -pthread -DNDEBUG -D__EXTENSIONS__ -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -w"
JF="-include $H/compat.h -DLWJGL_LINUX -DLWJGL_x64 -I$J -I$J/solaris -I$L/core/src/main/c -I$L/core/src/main/c/linux"
fail=0
objs() { # name flags sources...
	n=$1 f=$2; shift 2; mkdir -p "$W/$n"
	cat >"$W/cc" <<-EOF
		o=$W/$n/\$(basename \$1).o
		gcc $CF $f -c -o \$o \$1 2>\$o.err || { echo "FAILED \$1"; grep error: \$o.err; exit 1; }
	EOF
	printf '%s\n' "$@" | xargs -P 4 -n 1 sh "$W/cc" || fail=1
}
lib() { # name flags libs sources...
	n=$1 f=$2 l=$3; shift 3; objs $n "$f" "$@"
	gcc -m64 -shared -pthread -Wl,-z,defs -Wl,-h,lib$n.so -o "$OUT/lib$n.so" "$W/$n"/*.o $l 2>&1 | grep -v '^collect2' | head -15
	[ -s "$OUT/lib$n.so" ] && echo "built lib$n.so" || { echo "NOT BUILT lib$n.so"; fail=1; }
}

# what it calls C with
if [ -d "$L/core/src/main/c/dyncall" ]; then
	get https://dyncall.org/r1.0/dyncall-1.0.tar.gz dyncall
	CC="-I$D/dyncall -I$D/dyncallback -I$D/dynload"
	objs lwjgl "$CC" $(ls "$D"/dyncall/dyncall_vector.c "$D"/dyncall/dyncall_api.c \
		"$D"/dyncall/dyncall_callvm.c "$D"/dyncall/dyncall_callvm_base.c \
		"$D"/dyncall/dyncall_callf.c "$D"/dyncall/dyncall_struct.c \
		"$D"/dyncall/dyncall_call.S \
		"$D"/dyncallback/dyncall_callback.c "$D"/dyncallback/dyncall_thunk.c \
		"$D"/dyncallback/dyncall_alloc_wx.c "$D"/dyncallback/dyncall_args.c \
		"$D"/dyncallback/dyncall_callback_arch.S \
		"$D"/dynload/dynload.c "$D"/dynload/dynload_syms.c)
else
	get $GH/libffi/libffi/releases/download/v3.8.0/libffi-3.8.0.tar.gz libffi
	(cd "$D" && CC="gcc -m64" bash ./configure --disable-shared --disable-docs --disable-dependency-tracking) >"$W/ffi.log" 2>&1
	I=$(dirname "$(ls "$D"/*/fficonfig.h "$D"/fficonfig.h 2>/dev/null | head -1)")
	[ -f "$I/include/ffi.h" ] || { tail "$W/ffi.log"; exit 1; }
	CC="-DCOMPAT_FFI -DHAVE_CONFIG_H -I$I -I$I/include -I$D/include -I$D/src/x86"
	objs lwjgl "$CC" $(ls "$D"/src/prep_cif.c "$D"/src/types.c "$D"/src/raw_api.c \
		"$D"/src/java_raw_api.c "$D"/src/closures.c "$D"/src/tramp.c \
		"$D"/src/x86/ffi64.c "$D"/src/x86/ffiw64.c \
		"$D"/src/x86/unix64.S "$D"/src/x86/win64.S)
fi
lib lwjgl "$JF $CC" "-lsocket" "$L"/core/src/main/c/*.c "$L"/core/src/generated/c/*.c \
	$(ls "$L"/core/src/generated/c/linux/*.c | grep -Ev "uring|UIO")
lib lwjgl_opengl "$JF -I$L/opengl/src/main/c" "" $(ls "$L"/opengl/src/generated/c/*.c | grep -v WGL)
lib lwjgl_stb "$JF -isystem $L/stb/src/main/c" "-lm" "$L"/stb/src/generated/c/*.c
lib lwjgl_tinyfd "$JF -I$L/tinyfd/src/main/c" "" "$L"/tinyfd/src/main/c/*.c "$L"/tinyfd/src/generated/c/*.c

[ -d "$L/spng" ] && lib lwjgl_spng "$JF -I$L/spng/src/main/c -I$L/core/src/main/c/dependencies/miniz" "-lm" \
	"$L"/core/src/main/c/dependencies/miniz/*.c "$L"/spng/src/generated/c/*.c

# shader compilers, Minecraft 26 needs them; this takes most of the time
if [ -d "$L/shaderc" ] && [ "${V#3.4}" != "$V" ]; then
	get $GH/KhronosGroup/SPIRV-Cross/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz spvc; X=$D
	get $GH/KhronosGroup/glslang/archive/168d452a4f460d24b588fed08477a81c44ee27a1.tar.gz glslang; GL=$D
	get $GH/KhronosGroup/SPIRV-Tools/archive/b707790a898e44038547df54580022fc1cf89c3d.tar.gz tools; ST=$D
	get $GH/KhronosGroup/SPIRV-Headers/archive/29981f65241605e08b0ede4cfeb999fe3b723c6a.tar.gz headers; SH=$D
	get $GH/google/shaderc/archive/refs/tags/v2026.3.tar.gz shaderc
	cat >"$W/CMakeLists.txt" <<-EOF
		cmake_minimum_required(VERSION 3.22)
		project(shaders C CXX)
		set(CMAKE_CXX_STANDARD 17)
		set(CMAKE_POSITION_INDEPENDENT_CODE ON)
		add_subdirectory($D shaderc)
		target_compile_definitions(shaderc PRIVATE SHADERC_SHAREDLIB SHADERC_IMPLEMENTATION)
		file(GLOB SRC $X/spirv_*.cpp)
		add_library(spirv-cross SHARED \${SRC})
		target_compile_definitions(spirv-cross PRIVATE SPVC_EXPORT_SYMBOLS SPIRV_CROSS_C_API_CPP=1
			SPIRV_CROSS_C_API_GLSL=1 SPIRV_CROSS_C_API_HLSL=1 SPIRV_CROSS_C_API_MSL=1 SPIRV_CROSS_C_API_REFLECT=1)
	EOF
	(cmake -G Ninja -S "$W" -B "$W/b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ \
		-DCMAKE_C_FLAGS="-m64 -w -D__EXTENSIONS__" -DCMAKE_CXX_FLAGS="-m64 -w -D__EXTENSIONS__" \
		-DCMAKE_SHARED_LINKER_FLAGS="-static-libstdc++ -static-libgcc" \
		-DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON \
		-DENABLE_GLSLANG_BINARIES=OFF -DSPIRV_SKIP_EXECUTABLES=ON -DSPIRV_SKIP_TESTS=ON \
		-DSHADERC_GLSLANG_DIR="$GL" -DSHADERC_SPIRV_TOOLS_DIR="$ST" -DSHADERC_SPIRV_HEADERS_DIR="$SH" &&
	ninja -C "$W/b" -j 4 shaderc glslang-default-resource-limits spirv-cross) >"$W/shaders.log" 2>&1 || { grep -i error "$W/shaders.log" | head -20; fail=1; }
	cp "$W/b/libspirv-cross.so" "$OUT" && echo "built libspirv-cross.so" || fail=1
	# LWJGL also wants the functions of the libraries that shaderc uses
	g++ -m64 -shared -static-libstdc++ -static-libgcc -Wl,-z,defs -Wl,-h,libshaderc.so -o "$OUT/libshaderc.so" \
		-Wl,-z,allextract $(find "$W/b" -name '*.a') -Wl,-z,defaultextract && echo "built libshaderc.so" || fail=1
fi

# windows and input
[ -d "$L/sdl" ] && syslib libSDL3.so.0 library/sdl3
get $GH/glfw/glfw/archive/refs/tags/3.4.tar.gz glfw; G=$D/src
lib glfw "-D_GLFW_X11 -D_GLFW_BUILD_DLL -I$D/include" "-lm -lrt -lX11" \
	"$G"/context.c "$G"/init.c "$G"/input.c "$G"/monitor.c "$G"/platform.c \
	"$G"/vulkan.c "$G"/window.c "$G"/egl_context.c "$G"/osmesa_context.c \
	"$G"/null_init.c "$G"/null_monitor.c "$G"/null_window.c "$G"/null_joystick.c \
	"$G"/posix_module.c "$G"/posix_time.c "$G"/posix_thread.c "$G"/posix_poll.c \
	"$G"/x11_init.c "$G"/x11_monitor.c "$G"/x11_window.c "$G"/xkb_unicode.c \
	"$G"/glx_context.c
[ $fail = 0 ] && finish
echo "failed, nothing was installed" >&2
exit 1
