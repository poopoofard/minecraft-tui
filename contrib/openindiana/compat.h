/* what LWJGL expects of linux */
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/lwp.h>
#define SYS_gettid 0
#define syscall(n) _lwp_self()
#ifdef COMPAT_FFI
#include <ffi.h>
#define HAS_FFI_UNIX64 1 /* what LWJGL's patched x86/ffitarget.h defines */
#define HAS_FFI_WIN64 1
#define HAS_FFI_EFI64 1
#define HAS_FFI_GNUW64 1
/* calling conventions of other machines */
#ifndef FFI_SYSV
#define FFI_SYSV -1
#endif
#ifndef FFI_STDCALL
#define FFI_STDCALL -1
#endif
#ifndef FFI_THISCALL
#define FFI_THISCALL -1
#endif
#ifndef FFI_FASTCALL
#define FFI_FASTCALL -1
#endif
#ifndef FFI_MS_CDECL
#define FFI_MS_CDECL -1
#endif
#ifndef FFI_PASCAL
#define FFI_PASCAL -1
#endif
#ifndef FFI_REGISTER
#define FFI_REGISTER -1
#endif
#ifndef FFI_VFP
#define FFI_VFP -1
#endif
#endif
