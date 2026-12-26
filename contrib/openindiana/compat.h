/* what LWJGL expects of linux */
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/lwp.h>
#define SYS_gettid 0
#define syscall(n) _lwp_self()
#ifdef COMPAT_FFI
#include <ffi.h>
#ifndef FFI_MS_CDECL /* calling conventions of other machines */
#define FFI_MS_CDECL 0
#endif
#ifndef FFI_VFP
#define FFI_VFP 0
#endif
#endif
