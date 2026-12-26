/* ffi_get_struct_offsets() came with libffi 3.3, the system has 3.2.1 */
#include <ffi.h>
ffi_status
ffi_get_struct_offsets(ffi_abi abi, ffi_type *t, size_t *offsets)
{
	ffi_cif cif;
	ffi_status r;
	size_t o = 0, a;
	ffi_type **e;

	if (t->type != FFI_TYPE_STRUCT)
		return FFI_BAD_TYPEDEF;
	if ((r = ffi_prep_cif(&cif, abi, 0, t, NULL)) != FFI_OK) /* sets the sizes */
		return r;
	for (e = t->elements; offsets && *e; e++) {
		a = (*e)->alignment;
		o = (o + a - 1) / a * a;
		*offsets++ = o;
		o += (*e)->size;
	}
	return FFI_OK;
}
