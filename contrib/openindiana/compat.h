/* what LWJGL expects of linux */
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/lwp.h>
#define SYS_gettid 0
#define syscall(n) _lwp_self()
/* calling conventions libffi 3.2.1 does not know, 0 is refused by it. Do not use the
 * libffi headers of LWJGL instead, their closures have a different layout. */
#define FFI_WIN64 0
#define FFI_GNUW64 0
#define FFI_EFI64 0
#define FFI_MS_CDECL 0
#define FFI_VFP 0
#ifdef COMPAT_FFI
#include <ffi.h>
ffi_status ffi_get_struct_offsets(ffi_abi abi, ffi_type *t, size_t *offsets); /* compat.c */
#endif
