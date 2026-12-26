/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <ftw.h>
#include <libgen.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "util.h"

char errstr[512];
char *datadir;
int (*progresshook)(const char *what, long done, long total);

int
seterr(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(errstr, sizeof(errstr), fmt, ap);
	va_end(ap);
	return -1;
}

void
die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	if (*fmt && fmt[strlen(fmt) - 1] == ':')
		fprintf(stderr, " %s", strerror(errno));
	fputc('\n', stderr);
	exit(1);
}

void *
xcalloc(size_t n, size_t size)
{
	void *p = calloc(n, size);
	if (!p)
		die("out of memory");
	return p;
}

void *
xrealloc(void *p, size_t size)
{
	void *q = realloc(p, size ? size : 1);
	if (!q)
		die("out of memory");
	return q;
}

char *
xstrdup(const char *s)
{
	char *p;

	if (!s)
		return NULL;
	if (!(p = strdup(s)))
		die("out of memory");
	return p;
}

char *
strfmt(const char *fmt, ...)
{
	va_list ap;
	char *s;
	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) < 0)
		die("asprintf:");
	va_end(ap);
	return s;
}

char *
strrepl(const char *s, const char *from, const char *to)
{
	const char *p, *f;
	char *out, *q;
	size_t fl = strlen(from), tl = strlen(to), n = 0;

	if (!fl)
		return xstrdup(s);
	for (p = s; (f = strstr(p, from)); p = f + fl)
		n += (size_t)(f - p) + tl;
	n += strlen(p);
	out = xcalloc(n + 1, 1);
	q = out;
	for (p = s; (f = strstr(p, from)); p = f + fl) {
		memcpy(q, p, (size_t)(f - p));
		q += f - p;
		memcpy(q, to, tl);
		q += tl;
	}
	strcpy(q, p);
	return out;
}

int
hassuffix(const char *s, const char *suffix)
{
	size_t sl = strlen(s), fl = strlen(suffix);

	return sl >= fl && !strcmp(s + sl - fl, suffix);
}

void
strvpush(Strv *sv, char *s)
{
	size_t n = sv->n;

	if ((n & (n + 1)) == 0)
		sv->v = xrealloc(sv->v, (n + 1) * 2 * sizeof(char *));
	sv->v[n] = s;
	sv->v[n + 1] = NULL;
	sv->n = n + 1;
}

void
strvfree(Strv *sv)
{
	while (sv->n)
		free(sv->v[--sv->n]);
	free(sv->v);
	sv->v = NULL;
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

int
hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c |= 0x20;
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

char *
pututf8(char *o, unsigned cp)
{
	int n = cp < 0x80 ? 1 : cp < 0x800 ? 2
			    : cp < 0x10000 ? 3
					   : 4;
	int i;

	if (n == 1) {
		*o++ = cp;
		return o;
	}
	*o++ = (char)((0xff << (8 - n)) | cp >> (6 * (n - 1)));
	for (i = n - 2; i >= 0; i--)
		*o++ = (char)(0x80 | (cp >> (6 * i) & 0x3f));
	return o;
}

int
strvsplit(Strv *sv, const char *s)
{
	char *buf, c;
	size_t i = 0, n;

	buf = xcalloc(strlen(s) + 1, 1);
	for (;;) {
		while (isspace((unsigned char)s[i]))
			i++;
		if (!s[i])
			break;
		n = 0;
		while (s[i] && !isspace((unsigned char)s[i])) {
			c = s[i++];
			if (c == '\'' || c == '"') {
				while (s[i] && s[i] != c) {
					if (c == '"' && s[i] == '\\' && !s[++i])
						goto fail;
					buf[n++] = s[i++];
				}
				if (s[i] != c)
					goto fail;
				i++;
			} else if (c == '\\') {
				if (!s[i])
					goto fail;
				buf[n++] = s[i++];
			} else
				buf[n++] = c;
		}
		buf[n] = '\0';
		strvpush(sv, xstrdup(buf));
	}
	free(buf);
	return 0;
fail:
	free(buf);
	return seterr("unterminated quote");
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

	return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static char *
normpath(const char *path)
{
	char *p = xstrdup(path);
	size_t n = strlen(p);

	while (n > 1 && p[n - 1] == '/')
		p[--n] = '\0';
	return p;
}

int
mkdirp(const char *path)
{
	char *p;
	int r = -1;

	p = normpath(path);
	if (isdir(p))
		r = 0;
	else if (mkparent(p) == 0) {
		if (mkdir(p, 0777) == 0 || (errno == EEXIST && isdir(p)))
			r = 0;
		else
			seterr("%s: %s", p, strerror(errno));
	}
	free(p);
	return r;
}

int
mkparent(const char *path)
{
	char *p = xstrdup(path);
	int r = mkdirp(dirname(p));

	free(p);
	return r;
}

char *
readfile(const char *path, size_t *len)
{
	char *buf;
	FILE *f = fopen(path, "rb");
	struct stat st;

	if (!f) {
		seterr("%s: %s", path, strerror(errno));
		return NULL;
	}
	fstat(fileno(f), &st);
	buf = xcalloc((size_t)st.st_size + 1, 1);
	if (fread(buf, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
		seterr("%s: read error", path);
		fclose(f);
		free(buf);
		return NULL;
	}
	fclose(f);
	if (len)
		*len = (size_t)st.st_size;
	return buf;
}

int
writefile(const char *path, const void *buf, size_t len, mode_t mode)
{
	char *tmp;
	FILE *f = NULL;
	int fd = -1, e;

	if (mkparent(path) < 0)
		return -1;
	tmp = strfmt("%s.XXXXXX", path);
	if ((fd = mkstemp(tmp)) < 0) {
		e = errno;
		free(tmp);
		return seterr("%s: %s", path, strerror(e));
	}
	f = fdopen(fd, "wb");
	if (!f || fchmod(fd, mode) < 0)
		goto fail;
	fd = -1;
	if (fwrite(buf, 1, len, f) != len)
		goto fail;
	e = fclose(f);
	f = NULL;
	if (e != 0)
		goto fail;
	if (rename(tmp, path) < 0)
		goto fail;
	free(tmp);
	return 0;
fail:
	e = errno;
	if (f)
		fclose(f);
	else if (fd >= 0)
		close(fd);
	unlink(tmp);
	free(tmp);
	return seterr("%s: %s", path, strerror(e));
}

static int
rmrf_cb(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
	if ((type == FTW_DP || type == FTW_DNR ? rmdir(path) : unlink(path)) >= 0 || errno == ENOENT)
		return 0;
	seterr("%s: %s", path, strerror(errno));
	return 1;
}

int
rmrf(const char *path)
{
	char *p = normpath(path);
	int r = nftw(p, rmrf_cb, 16, FTW_DEPTH | FTW_PHYS);

	if (r < 0 && errno == ENOENT)
		r = 0;
	else if (r < 0)
		seterr("%s: %s", p, strerror(errno));
	else if (r > 0)
		r = -1;
	free(p);
	return r;
}

static int
cprf1(const char *src, const char *dst)
{
	struct stat st, dstst;
	DIR *d;
	struct dirent *de;
	char *cs, *cd, *buf, *rs, *rd, *p, *slash, *base, *rp;
	ssize_t n;
	size_t len;
	int r = 0;

	if (lstat(src, &st) < 0)
		return seterr("%s: %s", src, strerror(errno));
	if (S_ISLNK(st.st_mode)) {
		buf = xcalloc((size_t)st.st_size + 1, 1);
		if ((n = readlink(src, buf, (size_t)st.st_size + 1)) < 0) {
			seterr("%s: %s", src, strerror(errno));
			free(buf);
			return -1;
		}
		buf[n] = '\0';
		if ((unlink(dst) < 0 && errno != ENOENT) || symlink(buf, dst) < 0) {
			seterr("%s: %s", dst, strerror(errno));
			free(buf);
			return -1;
		}
		free(buf);
		return 0;
	}
	if (S_ISREG(st.st_mode)) {
		buf = readfile(src, &len);
		if (!buf)
			return -1;
		r = writefile(dst, buf, len, st.st_mode & 07777);
		free(buf);
		return r;
	}
	if (!S_ISDIR(st.st_mode))
		return seterr("%s: unsupported file type", src);
	rs = realpath(src, NULL);
	if (rs) {
		p = xstrdup(dst);
		slash = strrchr(p, '/');
		base = slash ? slash + 1 : p;
		if (slash && slash != p)
			*slash = '\0';
		if ((rp = realpath(slash ? (slash == p ? "/" : p) : ".", NULL))) {
			rd = !rp[1] ? strfmt("/%s", base) : strfmt("%s/%s", rp, base);
			n = (ssize_t)strlen(rs);
			r = rs[0] == '/' && !rs[1] ? 1 : !strncmp(rd, rs, (size_t)n) && (rd[n] == '\0' || rd[n] == '/');
			free(rd);
			free(rp);
		}
		free(p);
		free(rs);
	}
	if (r)
		return seterr("cannot copy directory into itself");
	if (lstat(dst, &dstst) == 0 && !S_ISDIR(dstst.st_mode))
		return seterr("%s: not a directory", dst);
	if (lstat(dst, &dstst) < 0 && mkdir(dst, 0700) < 0)
		return seterr("%s: %s", dst, strerror(errno));
	d = opendir(src);
	if (!d)
		return seterr("%s: %s", src, strerror(errno));
	while ((de = readdir(d))) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		cs = strfmt("%s/%s", src, de->d_name);
		cd = strfmt("%s/%s", dst, de->d_name);
		r = cprf1(cs, cd);
		free(cs);
		free(cd);
		if (r < 0)
			break;
	}
	closedir(d);
	if (r < 0)
		return -1;
	if (chmod(dst, st.st_mode & 07777) < 0)
		return seterr("%s: %s", dst, strerror(errno));
	return 0;
}

int
cprf(const char *src, const char *dst)
{
	char *s = normpath(src), *d = normpath(dst);
	int r = cprf1(s, d);

	free(s);
	free(d);
	return r;
}

static int
dircmp(const struct dirent **a, const struct dirent **b)
{
	return strcasecmp((*a)->d_name, (*b)->d_name);
}

int
listdir(Strv *sv, const char *path)
{
	struct dirent **list;
	int i, n;

	n = scandir(path, &list, NULL, dircmp);
	if (n < 0)
		return seterr("%s: %s", path, strerror(errno));
	for (i = 0; i < n; i++) {
		if (strcmp(list[i]->d_name, ".") && strcmp(list[i]->d_name, ".."))
			strvpush(sv, xstrdup(list[i]->d_name));
		free(list[i]);
	}
	free(list);
	return 0;
}

int
safepath(const char *rel)
{
	const char *p;
	unsigned char c;

	if (!rel || !*rel || *rel == '/')
		return 0;
	for (p = rel; *p; p++) {
		c = (unsigned char)*p;
		if (c == '\\' || c < 0x20 || c == 0x7f)
			return 0;
		if ((p == rel || p[-1] == '/') && p[0] == '.' && p[1] == '.' &&
		    (p[2] == '/' || p[2] == '\0'))
			return 0;
	}
	return 1;
}

struct hash {
	uint32_t h[5];
	uint64_t len;
	size_t n;
	unsigned char buf[64];
	int words, big;
};

static const uint32_t md5k[64] = {
	0xd76aa478,
	0xe8c7b756,
	0x242070db,
	0xc1bdceee,
	0xf57c0faf,
	0x4787c62a,
	0xa8304613,
	0xfd469501,
	0x698098d8,
	0x8b44f7af,
	0xffff5bb1,
	0x895cd7be,
	0x6b901122,
	0xfd987193,
	0xa679438e,
	0x49b40821,
	0xf61e2562,
	0xc040b340,
	0x265e5a51,
	0xe9b6c7aa,
	0xd62f105d,
	0x02441453,
	0xd8a1e681,
	0xe7d3fbc8,
	0x21e1cde6,
	0xc33707d6,
	0xf4d50d87,
	0x455a14ed,
	0xa9e3e905,
	0xfcefa3f8,
	0x676f02d9,
	0x8d2a4c8a,
	0xfffa3942,
	0x8771f681,
	0x6d9d6122,
	0xfde5380c,
	0xa4beea44,
	0x4bdecfa9,
	0xf6bb4b60,
	0xbebfbc70,
	0x289b7ec6,
	0xeaa127fa,
	0xd4ef3085,
	0x04881d05,
	0xd9d4d039,
	0xe6db99e5,
	0x1fa27cf8,
	0xc4ac5665,
	0xf4292244,
	0x432aff97,
	0xab9423a7,
	0xfc93a039,
	0x655b59c3,
	0x8f0ccc92,
	0xffeff47d,
	0x85845dd1,
	0x6fa87e4f,
	0xfe2ce6e0,
	0xa3014314,
	0x4e0811a1,
	0xf7537e82,
	0xbd3af235,
	0x2ad7d2bb,
	0xeb86d391,
};

static uint32_t
rol32(uint32_t x, int n)
{
	return x << n | x >> (32 - n);
}

static void
hashblock(struct hash *c, const unsigned char *p)
{
	uint32_t *h = c->h, w[80], o[5], f, t;
	int i, g;

	memcpy(o, h, c->big ? 20 : 16);
	if (c->big) {
		static const uint32_t k[4] = { 0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6 };
		for (i = 0; i < 16; i++, p += 4)
			w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
			       (uint32_t)p[2] << 8 | p[3];
		for (i = 16; i < 80; i++)
			w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
		for (i = 0; i < 80; i++) {
			f = i < 20 ? (h[1] & h[2]) | (~h[1] & h[3]) : i >= 40 && i < 60 ? (h[1] & h[2]) | (h[1] & h[3]) | (h[2] & h[3])
											: h[1] ^ h[2] ^ h[3];
			t = rol32(h[0], 5) + f + h[4] + w[i] + k[i / 20];
			h[4] = h[3];
			h[3] = h[2];
			h[2] = rol32(h[1], 30);
			h[1] = h[0];
			h[0] = t;
		}
	} else {
		static const int s[16] = {
			7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21
		};
		static const int ga[4] = { 1, 5, 3, 7 }, gb[4] = { 0, 1, 5, 0 };
		for (i = 0; i < 16; i++, p += 4)
			w[i] = (uint32_t)p[0] | (uint32_t)p[1] << 8 |
			       (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
		for (i = 0; i < 64; i++) {
			f = i < 16 ? (h[1] & h[2]) | (~h[1] & h[3]) : i < 32 ? (h[1] & h[3]) | (h[2] & ~h[3])
								  : i < 48   ? h[1] ^ h[2] ^ h[3]
									     : h[2] ^ (h[1] | ~h[3]);
			g = (ga[i >> 4] * i + gb[i >> 4]) % 16;
			t = h[0] + f + md5k[i] + w[g];
			h[0] = h[3];
			h[3] = h[2];
			h[2] = h[1];
			h[1] += rol32(t, s[(i & 3) + (i >> 4) * 4]);
		}
	}
	for (i = 0; i < (c->big ? 5 : 4); i++)
		h[i] += o[i];
}

static const struct hash sha1iv = {
	{ 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 }, 0, 0, { 0 }, 5, 1
};
static const struct hash md5iv = {
	{ 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0 }, 0, 0, { 0 }, 4, 0
};

static void
hashupdate(struct hash *c, const void *data, size_t len)
{
	const unsigned char *p = data;
	size_t k;

	c->len += len;
	for (; len; p += k, len -= k) {
		k = MIN(64 - c->n, len);
		memcpy(c->buf + c->n, p, k);
		c->n += k;
		if (c->n == 64) {
			hashblock(c, c->buf);
			c->n = 0;
		}
	}
}

static void
hashfinal(struct hash *c, unsigned char *out)
{
	uint64_t bits = c->len * 8;
	int i;

	c->buf[c->n++] = 0x80;
	if (c->n > 56) {
		memset(c->buf + c->n, 0, 64 - c->n);
		hashblock(c, c->buf);
		c->n = 0;
	}
	memset(c->buf + c->n, 0, 56 - c->n);
	for (i = 0; i < 8; i++)
		c->buf[56 + i] = bits >> (c->big ? 56 - 8 * i : 8 * i);
	hashblock(c, c->buf);
	for (i = 0; i < c->words * 4; i++)
		out[i] = c->h[i / 4] >> (c->big ? 24 - 8 * (i % 4) : 8 * (i % 4));
}

void
sha1buf(const void *buf, size_t len, char hex[41])
{
	struct hash c = sha1iv;
	unsigned char d[20];
	size_t i;

	hashupdate(&c, buf, len);
	hashfinal(&c, d);
	for (i = 0; i < 20; i++)
		sprintf(hex + i * 2, "%02x", d[i]);
}

int
sha1file(const char *path, char hex[41])
{
	char *buf;
	size_t len;

	hex[0] = '\0';
	buf = readfile(path, &len);
	if (!buf)
		return -1;
	sha1buf(buf, len, hex);
	free(buf);
	return 0;
}

void
md5buf(const void *buf, size_t len, unsigned char out[16])
{
	struct hash c = md5iv;

	hashupdate(&c, buf, len);
	hashfinal(&c, out);
}

char *
urlencode(const char *s)
{
	static const char digits[] = "0123456789ABCDEF";
	const unsigned char *p;
	char *out, *q;

	if (!s)
		return NULL;
	out = xcalloc(strlen(s) * 3 + 1, 1);
	for (q = out, p = (const unsigned char *)s; *p; p++) {
		if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
		    (*p >= '0' && *p <= '9') || strchr("-_.~", *p))
			*q++ = *p;
		else {
			*q++ = '%';
			*q++ = digits[*p >> 4];
			*q++ = digits[*p & 15];
		}
	}
	*q = '\0';
	return out;
}

int
initdirs(const char *override)
{
	const char *env;
	char *raw, *abs;

	if (override && *override)
		raw = xstrdup(override);
	else if ((env = getenv("MCTUI_DIR")) && *env)
		raw = xstrdup(env);
	else if ((env = getenv("XDG_DATA_HOME")) && *env)
		raw = strfmt("%s/minecraft-tui", env);
	else if ((env = getenv("HOME")) && *env)
		raw = strfmt("%s/.local/share/minecraft-tui", env);
	else
		return seterr("cannot determine data directory");
	abs = NULL;
	if (mkdirp(raw) == 0 && !(abs = realpath(raw, NULL)))
		seterr("%s: %s", raw, strerror(errno));
	free(raw);
	if (!abs)
		return -1;
	free(datadir);
	datadir = abs;
	return 0;
}

char *
datapath(const char *fmt, ...)
{
	va_list ap;
	char *rel, *out;
	va_start(ap, fmt);
	if (vasprintf(&rel, fmt, ap) < 0)
		die("asprintf:");
	va_end(ap);
	out = strfmt("%s/%s", datadir, rel);
	free(rel);
	return out;
}

int
progress(const char *what, long done, long total)
{
	return progresshook ? progresshook(what, done, total) : 0;
}
