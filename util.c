/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <libgen.h>
#include <openssl/evp.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "mctui.h"

typedef struct Mem Mem;
struct Mem {
	Mem *prev, *next;
};

char errstr[512];
char *datadir;
static Mem *memtop;
static jmp_buf *trap;

void
err(const char *fmt, ...)
{
	char buf[sizeof errstr]; /* errstr itself may be an argument */
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	strcpy(errstr, buf);
	if (trap)
		longjmp(*trap, 1);
	fprintf(stderr, "minecraft-tui: %s\n", errstr);
	exit(1);
}

int
try(void (*fn)(void *), void *arg)
{
	jmp_buf env, *prev = trap;

	trap = &env;
	if (setjmp(env) == 0) {
		fn(arg);
		trap = prev;
		return 0;
	}
	trap = prev;
	return -1;
}

void *
xrealloc(void *p, size_t size)
{
	Mem *m = p ? (Mem *)p - 1 : NULL, *prev = m ? m->prev : memtop, *next = m ? m->next : NULL;

	if (!(m = realloc(m, sizeof *m + size)))
		err("out of memory");
	m->prev = prev;
	m->next = next;
	if (prev)
		prev->next = m;
	if (next)
		next->prev = m;
	else
		memtop = m;
	return m + 1;
}

void *
xcalloc(size_t n, size_t size)
{
	if (size && n > SIZE_MAX / 2 / size)
		err("out of memory");
	return memset(xrealloc(NULL, n * size), 0, n * size);
}

void *
memmark(void)
{
	return xcalloc(1, 0);
}

void
memfree(void *mark)
{
	Mem *m, *end = ((Mem *)mark - 1)->prev;

	while ((m = memtop) != end) {
		memtop = m->prev;
		free(m);
	}
	if (memtop)
		memtop->next = NULL;
}

char *
substrdup(const char *s, size_t n)
{
	return memcpy(xcalloc(n + 1, 1), s, n);
}

char *
xstrdup(const char *s)
{
	return s ? substrdup(s, strlen(s)) : NULL;
}

char *
strfmt(const char *fmt, ...)
{
	va_list ap;
	size_t n;
	char *s;

	va_start(ap, fmt);
	n = (size_t)vsnprintf(NULL, 0, fmt, ap) + 1;
	va_end(ap);
	s = xcalloc(n, 1);
	va_start(ap, fmt);
	vsnprintf(s, n, fmt, ap);
	va_end(ap);
	return s;
}

char *
strrepl(const char *s, const char *from, const char *to)
{
	const char *f;
	size_t n = strlen(s) + 1;
	char *out, *q;

	for (f = s; (f = strstr(f, from)); f += strlen(from))
		n += strlen(to);
	for (out = q = xcalloc(n, 1); (f = strstr(s, from)); s = f + strlen(from))
		q += sprintf(q, "%.*s%s", (int)(f - s), s, to);
	strcpy(q, s);
	return out;
}

int
hassuffix(const char *s, const char *suffix)
{
	size_t sl = strlen(s), fl = strlen(suffix);

	return sl >= fl && !strcasecmp(s + sl - fl, suffix);
}

int
streq(const char *a, const char *b)
{
	return a && b && !strcmp(a, b);
}

char *
urlencode(const char *s)
{
	char *out = xcalloc(strlen(s) * 3 + 1, 1), *q = out;

	for (; *s; s++)
		q += sprintf(q, isalnum((unsigned char)*s) || strchr("-_.~", *s) ? "%c" : "%%%02X",
		             (unsigned char)*s);
	return out;
}

char *
pututf8(char *o, unsigned cp)
{
	int n = cp < 0x80 ? 0 : cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3; /* continuation bytes */

	*o++ = (char)(n ? 0xff00 >> (n + 1) | cp >> 6 * n : cp);
	while (n--)
		*o++ = (char)(0x80 | (cp >> 6 * n & 0x3f));
	return o;
}

void
strvpush(Strv *sv, const char *s)
{
	if ((sv->n & (sv->n + 1)) == 0)
		sv->v = xrealloc(sv->v, (sv->n + 1) * 2 * sizeof *sv->v);
	sv->v[sv->n++] = (char *)s;
	sv->v[sv->n] = NULL;
}

void
strvadd(Strv *sv, const char *const *more)
{
	while (*more)
		strvpush(sv, *more++);
}

int
strvhas(const Strv *sv, const char *s)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (!strcmp(sv->v[i], s))
			return 1;
	return 0;
}

void
strvsplit(Strv *sv, const char *s)
{
	char *o, *w, q;

	while (*(s += strspn(s, " \t\r\n"))) {
		w = o = xcalloc(strlen(s) + 1, 1);
		for (q = 0; *s && (q || !strchr(" \t\r\n", *s)); s++) {
			if (q ? *s == q : *s == '\'' || *s == '"')
				q = q ? 0 : *s;
			else if (*s == '\\' && q != '\'' && !*++s)
				err("unterminated quote");
			else
				*o++ = *s;
		}
		if (q)
			err("unterminated quote");
		strvpush(sv, w);
	}
}

int
exists(const char *path)
{
	return access(path, F_OK) == 0;
}

int
isdir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

char *
abspath(const char *path)
{
	char *real = realpath(path, NULL), *s;

	if (!real)
		syserr(path);
	s = xstrdup(real);
	free(real);
	return s;
}

void
mkdirs(const char *path)
{
	if (isdir(path))
		return;
	mkparent(path);
	if (mkdir(path, 0777) < 0 && !isdir(path))
		syserr(path);
}

void
mkparent(const char *path)
{
	mkdirs(dirname(xstrdup(path)));
}

static char *
slurp(FILE *f, size_t *len)
{
	char *buf = NULL;
	size_t n = 0, r;

	do {
		buf = xrealloc(buf, n * 2 + 4096);
		n += r = fread(buf + n, 1, n + 4095, f);
	} while (r);
	buf[n] = '\0';
	if (len)
		*len = n;
	return buf;
}

char *
readfile(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	char *buf;

	if (!f && errno == ENOENT)
		return NULL;
	if (!f)
		syserr(path);
	buf = slurp(f, len);
	if (ferror(f)) {
		fclose(f);
		syserr(path);
	}
	fclose(f);
	return buf;
}

void
writefile(const char *path, const void *buf, size_t len, mode_t mode)
{
	char *tmp = strfmt("%s.XXXXXX", path);
	FILE *f;
	int fd, ok;

	mkparent(path);
	if ((fd = mkstemp(tmp)) < 0 || !(f = fdopen(fd, "wb")))
		syserr(path);
	ok = fchmod(fd, mode) == 0 && fwrite(buf, 1, len, f) == len;
	if (fclose(f) || !ok || rename(tmp, path) < 0) {
		unlink(tmp);
		syserr(path);
	}
}

void
rmrf(const char *path)
{
	char *out;

	if (run((char *[]){ "rm", "-rf", "--", (char *)path, NULL }, &out))
		err("%s", out);
}

void
cprf(const char *src, const char *dst)
{
	size_t n = strlen(src);
	char *out;

	if (!strncmp(dst, src, n) && dst[n] == '/') /* not every cp notices */
		err("%s: cannot be copied into itself", src);
	if (run((char *[]){ "cp", "-RPp", "--", (char *)src, (char *)dst, NULL }, &out))
		err("%s", out);
}

static int
dircmp(const struct dirent **a, const struct dirent **b)
{
	return strcasecmp((*a)->d_name, (*b)->d_name);
}

void
listdir(Strv *sv, const char *path)
{
	struct dirent **list;
	int i, n = scandir(path, &list, NULL, dircmp);

	if (n < 0 && errno == ENOENT)
		return;
	if (n < 0)
		syserr(path);
	for (i = 0; i < n; i++) {
		if (strcmp(list[i]->d_name, ".") && strcmp(list[i]->d_name, ".."))
			strvpush(sv, xstrdup(list[i]->d_name));
		free(list[i]);
	}
	free(list);
}

int
safepath(const char *rel)
{
	const char *p;

	if (!rel || !*rel || *rel == '/')
		return 0;
	for (p = rel; *p; p++) {
		if (*p == '\\' || iscntrl((unsigned char)*p))
			return 0;
		if ((p == rel || p[-1] == '/') && !strncmp(p, "..", 2) && (!p[2] || p[2] == '/'))
			return 0;
	}
	return 1;
}

int
safename(const char *s)
{
	return safepath(s) && *s != '.' && !strchr(s, '/');
}

char *
hash(const char *alg, const void *buf, size_t len)
{
	unsigned char md[EVP_MAX_MD_SIZE];
	unsigned i, n;
	char *s;

	if (!EVP_Digest(buf, len, md, &n, EVP_get_digestbyname(alg), NULL))
		err("%s: digest failed", alg);
	s = xcalloc(n * 2 + 1, 1);
	for (i = 0; i < n; i++)
		sprintf(s + i * 2, "%02x", md[i]);
	return s;
}

int
ishex(const char *s, size_t n)
{
	return s && strlen(s) == n && strspn(s, "0123456789abcdefABCDEF") == n;
}

int
run(char *const *argv, char **out)
{
	int fd[2], st;
	pid_t pid;
	FILE *f;

	if (pipe(fd) < 0 || (pid = fork()) < 0)
		syserr(argv[0]);
	if (pid == 0) {
		dup2(open("/dev/null", O_RDONLY), 0);
		dup2(fd[1], 1);
		dup2(fd[1], 2);
		close(fd[0]);
		close(fd[1]);
		execvp(argv[0], argv);
		_exit(127);
	}
	close(fd[1]);
	f = fdopen(fd[0], "r");
	*out = slurp(f, NULL);
	fclose(f);
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	return st;
}

int
detach(void)
{
	pid_t pid = fork();

	if (pid < 0)
		syserr("fork");
	if (pid > 0) {
		waitpid(pid, NULL, 0);
		return 0;
	}
	if (fork())
		_exit(0);
	setsid();
	return 1;
}

void
initdirs(const char *dir)
{
	static const char *const env[][2] = {
		{ "MCTUI_DIR", "" }, { "XDG_DATA_HOME", "/minecraft-tui" },
		{ "HOME", "/.local/share/minecraft-tui" }
	};
	const char *e;
	size_t i;

	for (i = 0; !dir && i < LEN(env); i++)
		if ((e = getenv(env[i][0])) && *e)
			dir = strfmt("%s%s", e, env[i][1]);
	if (!dir)
		err("cannot determine data directory");
	mkdirs(dir);
	datadir = abspath(dir);
}
