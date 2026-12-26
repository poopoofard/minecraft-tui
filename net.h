/* See LICENSE file for copyright and license details. */
/* One file to fetch. All strings are owned by the Dl vector. */
typedef struct {
	char *url;
	char *path;     /* absolute destination */
	char *sha1;     /* lowercase hex or NULL */
	long size;      /* expected size or 0 */
	int exec;       /* chmod 755 */
} Dl;

typedef struct {
	Dl *v;
	size_t n;
} Dls;

int netinit(void);
void netfree(void);

/* Simple requests. hdrs is a NULL-terminated array of "Name: value" or NULL.
 * Body is malloc'd and NUL-terminated. status may be NULL; when NULL any
 * status >= 400 is an error, otherwise the body is returned whatever the status. */
char *httpget(const char *url, const char **hdrs, long *status);
char *httppost(const char *url, const char **hdrs, const char *body, long *status);

/* like httpget but cached on disk at path: refetch if older than maxage seconds
 * (0 = always try), falling back to the stale copy when offline. */
char *httpcached(const char *url, const char *path, long maxage);

/* copies its string arguments; duplicate paths are allowed and dropped by dlrun */
void dladd(Dls *d, const char *url, const char *path, const char *sha1, long size, int exec);
void dlfree(Dls *d);
/* Fetch everything not already present and valid, maxconns (config.h) in parallel,
 * retrying each file 3 times, verifying sha1, writing "<path>.part" then renaming.
 * Existing files: valid if size matches (or sha1 matches when size is unknown);
 * existing with neither size nor sha1 is valid. Calls progress(what, done, total files). */
int dlrun(Dls *d, const char *what);
