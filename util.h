/* See LICENSE file for copyright and license details. */
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

/* growable NULL-terminated string vector; zero-initialise before use */
typedef struct {
	char **v;
	size_t n;
} Strv;

/* Error convention: fallible functions return 0 on success and -1 (or NULL)
 * on failure after calling seterr(). Out of memory always calls die(). */
extern char errstr[512];
int seterr(const char *fmt, ...); /* formats errstr, always returns -1 */

void die(const char *fmt, ...); /* to stderr, exit 1; trailing ':' appends strerror */
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t size);
char *xstrdup(const char *s); /* NULL -> NULL */
char *strfmt(const char *fmt, ...); /* malloc'd sprintf */
char *strrepl(const char *s, const char *from, const char *to); /* malloc'd, all occurrences */
int hassuffix(const char *s, const char *suffix);

void strvpush(Strv *sv, char *s); /* takes ownership of s, keeps v[n] == NULL */
void strvfree(Strv *sv);
int strvsplit(Strv *sv, const char *s); /* append shell-like words of s; handles '' "" and \ ; no expansion */

int strvhas(const Strv *sv, const char *s);

int hexval(int c);                     /* hex digit value or -1 */
char *pututf8(char *o, unsigned cp);   /* writes 1-4 bytes, returns the end; no NUL */

int exists(const char *path);
int isdir(const char *path);
int mkdirp(const char *path); /* mkdir -p */
int mkparent(const char *path); /* mkdir -p on dirname of path */
char *readfile(const char *path, size_t *len); /* NUL-terminated; len may be NULL */
int writefile(const char *path, const void *buf, size_t len, mode_t mode); /* atomic: temp file in same dir + rename; creates parents */
int rmrf(const char *path); /* never follows symlinks; missing path is success */
int cprf(const char *src, const char *dst); /* recursive copy, keeps modes and symlinks */
int listdir(Strv *sv, const char *path); /* append sorted (strcasecmp) entry names without . and .. */
int safepath(const char *rel); /* 1 if a relative path from an untrusted archive/index is safe:
                                  not empty, not absolute, no ".." component, no backslash, no control chars */
int sha1file(const char *path, char hex[41]);
void sha1buf(const void *buf, size_t len, char hex[41]);
void md5buf(const void *buf, size_t len, unsigned char out[16]); /* for offline UUIDs */
char *urlencode(const char *s);

/* data directory, set up by initdirs(). Layout is Prism Launcher compatible. */
extern char *datadir;
/* override (from -d) or $MCTUI_DIR or $XDG_DATA_HOME/minecraft-tui or ~/.local/share/minecraft-tui */
int initdirs(const char *override);
char *datapath(const char *fmt, ...); /* malloc'd "datadir/<fmt>" */

/* Progress hook. The UI installs one; default is NULL. Long operations call
 * progress() regularly; a nonzero return means the user asked to cancel and
 * the operation must stop and fail with seterr("cancelled"). total 0 = unknown. */
extern int (*progresshook)(const char *what, long done, long total);
int progress(const char *what, long done, long total);
