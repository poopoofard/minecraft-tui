/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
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
jmp_buf *trap; /* not static for the tests */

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
strtoken(char **s, const char *delim)
{
	char *tok = *s;

	if (tok) {
		*s += strcspn(tok, delim);
		if (**s)
			*(*s)++ = '\0';
		else
			*s = NULL;
	}
	return tok;
}

char *
strrepl(const char *s, const char *from, const char *to)
{
	const char *f;
	size_t n = strlen(s) + 1, fl = strlen(from), tl;
	char *out, *q;

	if (!fl)
		return xstrdup(s);
	tl = strlen(to);
	for (f = s; (f = strstr(f, from)); f += fl)
		n += tl;
	for (out = q = xcalloc(n, 1); (f = strstr(s, from)); s = f + fl)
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
bufadd(Buf *b, const void *p, size_t n)
{
	if (n >= SIZE_MAX / 4 - b->n)
		err("out of memory");
	if (b->n + n >= b->size)
		b->v = xrealloc(b->v, b->size = (b->n + n) * 2 + 64);
	if (n)
		memcpy(b->v + b->n, p, n);
	b->v[b->n += n] = '\0';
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
	char real[PATH_MAX];

	if (!realpath(path, real))
		syserr(path);
	return xstrdup(real);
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
	size_t n = 0, want, r;

	do {
		if (n > SIZE_MAX / 4 - 4096)
			err("out of memory");
		buf = xrealloc(buf, n * 2 + 4096);
		want = n + 4095;
		n += r = fread(buf + n, 1, want, f);
	} while (r && (r == want || (!feof(f) && !ferror(f))));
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
	int e;

	if (!f && errno == ENOENT)
		return NULL;
	if (!f)
		syserr(path);
	buf = slurp(f, len);
	if (ferror(f)) {
		e = errno;
		fclose(f);
		errno = e;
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
	int fd, ok, e = 0;

	mkparent(path);
	if ((fd = mkstemp(tmp)) < 0)
		syserr(path);
	if (!(f = fdopen(fd, "wb"))) {
		e = errno;
		close(fd);
		unlink(tmp);
		errno = e;
		syserr(path);
	}
	ok = fchmod(fd, mode) == 0 && fwrite(buf, 1, len, f) == len;
	e = ok ? 0 : errno;
	if (fclose(f)) {
		if (!e)
			e = errno;
		ok = 0;
	}
	if (ok && rename(tmp, path) < 0) {
		e = errno;
		ok = 0;
	}
	if (!ok) {
		if (!e)
			e = errno;
		unlink(tmp);
		errno = e;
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
namecmp(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

void
listdir(Strv *sv, const char *path)
{
	size_t old = sv->n;
	struct dirent *e;
	DIR *d = opendir(path);
	int r;

	if (!d && errno == ENOENT)
		return;
	if (!d)
		syserr(path);
	while ((errno = 0, e = readdir(d)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			strvpush(sv, xstrdup(e->d_name));
	r = errno;
	closedir(d);
	if ((errno = r))
		syserr(path);
	if (sv->n > old)
		qsort(sv->v + old, sv->n - old, sizeof *sv->v, namecmp);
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

static char *
hex(const unsigned char *md, unsigned n)
{
	char *s = xcalloc(n * 2 + 1, 1);
	unsigned i;

	for (i = 0; i < n; i++)
		sprintf(s + i * 2, "%02x", md[i]);
	return s;
}

char *
hash(const char *alg, const void *buf, size_t len)
{
	unsigned char md[EVP_MAX_MD_SIZE];
	unsigned n;

	if (!EVP_Digest(buf, len, md, &n, EVP_get_digestbyname(alg), NULL))
		err("%s: digest failed", alg);
	return hex(md, n);
}

char *
hashfile(const char *alg, const char *path)
{
	unsigned char md[EVP_MAX_MD_SIZE];
	char *buf = xcalloc(1, 65536);
	EVP_MD_CTX *c;
	FILE *f = fopen(path, "rb");
	unsigned n = 0;
	size_t r;
	int ok, bad;

	if (!f)
		return NULL;
	ok = (c = EVP_MD_CTX_new()) && EVP_DigestInit_ex(c, EVP_get_digestbyname(alg), NULL);
	while (ok && (r = fread(buf, 1, 65536, f)))
		ok = EVP_DigestUpdate(c, buf, r);
	ok = ok && EVP_DigestFinal_ex(c, md, &n);
	EVP_MD_CTX_free(c);
	bad = ferror(f);
	fclose(f);
	if (!ok)
		err("%s: digest failed", alg);
	return bad ? NULL : hex(md, n);
}

int
ishex(const char *s, size_t n)
{
	return s && strlen(s) == n && strspn(s, "0123456789abcdefABCDEF") == n;
}

int
run(char *const *argv, char **out)
{
	int fd[2], st, in, e;
	pid_t pid;
	FILE *f;

	if (pipe(fd) < 0)
		syserr(argv[0]);
	if ((pid = fork()) < 0) {
		e = errno;
		close(fd[0]);
		close(fd[1]);
		errno = e;
		syserr(argv[0]);
	}
	if (pid == 0) {
		close(fd[0]);
		if (fd[1] != 1)
			dup2(fd[1], 1);
		if (fd[1] != 2)
			dup2(fd[1], 2);
		if (fd[1] > 2)
			close(fd[1]);
		if ((in = open("/dev/null", O_RDONLY)) >= 0 && in != 0) {
			dup2(in, 0);
			close(in);
		}
		execvp(argv[0], argv);
		_exit(127);
	}
	close(fd[1]);
	if (!(f = fdopen(fd[0], "r"))) {
		e = errno;
		close(fd[0]);
		while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
			;
		errno = e;
		syserr(argv[0]);
	}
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
