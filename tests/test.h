/* See LICENSE file for copyright and license details. */
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../mctui.h"

extern jmp_buf *trap;
static int failed; /* whether the last TRY() ended in err() */

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s [%s]\n", __FILE__, __LINE__, #x, errstr); exit(1); } } while (0)
/* a try() for any statement */
#define TRY(...) do { \
	jmp_buf env_, *prev_ = trap; \
	trap = &env_; \
	failed = 1; \
	if (setjmp(env_) == 0) { __VA_ARGS__; failed = 0; } \
	trap = prev_; \
} while (0)

/* mkdtemp(), which is not in POSIX.1-2001 */
static inline char *
tempdir(char *tmpl)
{
	char *x = tmpl + strlen(tmpl) - 6;
	int i = failed = 0; /* or it may be unused */

	for (i = 0; i < 1000000; i++) {
		sprintf(x, "%06ld", ((long)getpid() + i) % 1000000);
		if (mkdir(tmpl, 0700) == 0)
			return tmpl;
		if (errno != EEXIST)
			break;
	}
	return NULL;
}
