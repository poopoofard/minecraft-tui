/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../mctui.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s [%s]\n", __FILE__, __LINE__, #x, errstr); exit(1); } } while (0)
/* whether the statement ends in err(); needs gcc's nested functions */
#define FAILS(...) ({ void f_(void *a_) { __VA_ARGS__; } try(f_, NULL) < 0; })
