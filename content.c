/* See LICENSE file for copyright and license details. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "util.h"
#include "json.h"
#include "zip.h"
#include "inst.h"
#include "content.h"

const char *contentdir[CLAST] = {
	"mods", "resourcepacks", "shaderpacks", "saves", "screenshots"
};

static char *
substrdup(const char *s, size_t n)
{
	char *out = xcalloc(n + 1, 1);

	if (n)
		memcpy(out, s, n);
	return out;
}

static char *
cleanstr(const char *s)
{
	char *out, *o;
	unsigned char c;

	if (!s)
		return NULL;
	out = xcalloc(strlen(s) + 1, 1);
	for (o = out; (c = (unsigned char)*s); s++)
		if (c >= 0x20 && c != 0x7f)
			*o++ = (char)c;
	if (!*out) {
		free(out);
		return NULL;
	}
	return out;
}

static char *
tomlbasic(const char *s, size_t n)
{
	static const char from[] = "btnfr\"\\";
	static const char to[] = "\b\t\n\f\r\"\\";
	char *out = xcalloc(n + 1, 1), *o = out;
	const char *e = s + n, *q;
	unsigned char c;

	while (s < e) {
		c = (unsigned char)*s++;
		if (c == '"')
			break;
		if (c == '\\') {
			if (s >= e)
				break;
			c = (unsigned char)*s++;
			if (c && (q = strchr(from, c)))
				c = (unsigned char)to[q - from];
		}
		*o++ = (char)c;
	}
	*o = '\0';
	return out;
}

static char *
tomlvalue(const char *s, size_t n)
{
	size_t i;

	while (n && (*s == ' ' || *s == '\t')) {
		s++;
		n--;
	}
	if (!n)
		return xstrdup("");
	if (*s == '"')
		return tomlbasic(s + 1, n - 1);
	if (*s == '\'') {
		for (i = 1; i < n && s[i] != '\''; i++)
			;
		return substrdup(s + 1, i - 1);
	}
	return NULL;
}

static char *
tomlget(const char *s, const char *end, const char *key)
{
	size_t n = strlen(key);
	const char *p = s, *q, *e;

	for (;;) {
		p = memmem(p, (size_t)(end - p), key, n);
		if (!p)
			return NULL;
		q = p;
		while (q > s && q[-1] != '\n')
			q--;
		while (q < p && (*q == ' ' || *q == '\t'))
			q++;
		if (q == p)
			break;
		p += n;
	}
	p += n;
	while (p < end && (*p == ' ' || *p == '\t'))
		p++;
	if (p >= end || *p != '=')
		return NULL;
	p++;
	while (p < end && (*p == ' ' || *p == '\t'))
		p++;
	e = memchr(p, '\n', (size_t)(end - p));
	if (!e)
		e = end;
	if (e > p && e[-1] == '\r')
		e--;
	return tomlvalue(p, (size_t)(e - p));
}

static void
tomlscan(const char *s, char **name, char **ver)
{
	const char *p, *end;

	*name = NULL;
	*ver = NULL;
	p = strstr(s, "[[mods]]");
	if (!p)
		return;
	p += 8;
	end = strstr(p, "\n[");
	if (!end)
		end = p + strlen(p);
	*name = tomlget(p, end, "displayName");
	*ver = tomlget(p, end, "version");
}

static char *
manifestver(const char *arc)
{
	char *s, *p, *e, *res;
	size_t n;

	s = zipread(arc, "META-INF/MANIFEST.MF", NULL);
	if (!s)
		return NULL;
	p = strcasestr(s, "Implementation-Version:");
	if (!p) {
		free(s);
		return NULL;
	}
	p += 23;
	while (*p == ' ' || *p == '\t')
		p++;
	e = p;
	while (*e && *e != '\r' && *e != '\n')
		e++;
	while (e > p && (e[-1] == ' ' || e[-1] == '\t'))
		e--;
	n = (size_t)(e - p);
	res = substrdup(p, n);
	free(s);
	return res;
}

static void
jsonmeta(const char *s, int kind, char **name, char **ver)
{
	Json *j, *list, *e;
	const char *n = NULL, *v = NULL;

	j = jparse(s);
	if (!j)
		return;
	if (kind == 0) {
		n = jstr(j, "name");
		v = jstr(j, "version");
	} else if (kind == 1) {
		n = jstr(jget(jget(j, "quilt_loader"), "metadata"), "name");
		v = jstr(jget(j, "quilt_loader"), "version");
	} else {
		list = j->type == JARR ? j : jget(j, "modList");
		if (list && list->type == JARR) {
			jforeach(e, list)
				if (e->type == JOBJ)
					break;
			n = jstr(e, "name");
			v = jstr(e, "version");
		}
	}
	if (n)
		*name = xstrdup(n);
	if (v && !(kind == 0 && !strcmp(v, "${version}")))
		*ver = xstrdup(v);
	jfree(j);
}

static void
modmeta(const char *arc, char **name, char **ver)
{
	static const struct {
		const char *member;
		int kind;
	} files[] = {
		{ "fabric.mod.json", 0 }, { "quilt.mod.json", 1 },
		{ "META-INF/mods.toml", 2 }, { "META-INF/neoforge.mods.toml", 2 },
		{ "mcmod.info", 3 }
	};
	char *s, *raw;
	size_t i;
	int kind = -1;

	*name = NULL;
	*ver = NULL;
	for (i = 0; i < LEN(files); i++) {
		s = zipread(arc, files[i].member, NULL);
		if (!s)
			continue;
		kind = files[i].kind;
		if (kind == 2)
			tomlscan(s, name, ver);
		else
			jsonmeta(s, kind, name, ver);
		free(s);
		break;
	}
	if (kind == 2 && *ver && !strcmp(*ver, "${file.jarVersion}")) {
		free(*ver);
		*ver = manifestver(arc);
	}
	raw = cleanstr(*name);
	free(*name);
	*name = raw;
	raw = cleanstr(*ver);
	free(*ver);
	*ver = raw;
}

static int
hasext(const char *s, const char *ext)
{
	size_t n = strlen(s), m = strlen(ext);

	return n > m && !strcasecmp(s + n - m, ext);
}

static int
lexists(const char *path)
{
	struct stat st;

	return lstat(path, &st) == 0;
}

static int
safeentry(const char *s)
{
	return s && *s && strcmp(s, ".") && strcmp(s, "..") &&
	       !strchr(s, '/') && safepath(s);
}

static int
namecmp(const void *a, const void *b)
{
	const Content *x = a, *y = b;
	int r;

	r = strcasecmp(x->name, y->name);
	if (r)
		return r;
	r = strcmp(x->name, y->name);
	if (r)
		return r;
	return strcmp(x->file, y->file);
}

static int
newestcmp(const void *a, const void *b)
{
	const Content *x = a, *y = b;

	if (x->mtime != y->mtime)
		return x->mtime > y->mtime ? -1 : 1;
	return namecmp(a, b);
}

static char *
contentpath(const Inst *in, int kind)
{
	return strfmt("%s/%s", in->gamedir ? in->gamedir : in->dir,
	              contentdir[kind]);
}

int
contentlist(Contents *cs, const Inst *in, int kind)
{
	char *dir, *path, *base, *ld;
	Strv names = { NULL, 0 };
	struct stat st;
	Content *v = NULL, c;
	size_t i, n = 0, cap = 0, flen, blen;
	int dis, dp, rp, ok;

	cs->v = NULL;
	cs->n = 0;
	if (kind < 0 || kind >= CLAST)
		return seterr("invalid content kind");
	dir = contentpath(in, kind);
	if (!isdir(dir)) {
		free(dir);
		return 0;
	}
	if (listdir(&names, dir) < 0) {
		free(dir);
		return -1;
	}
	for (i = 0; i < names.n; i++) {
		flen = strlen(names.v[i]);
		dis = hassuffix(names.v[i], ".disabled");
		blen = flen - (dis ? 9 : 0);
		if (!blen)
			continue;
		path = strfmt("%s/%s", dir, names.v[i]);
		if (stat(path, &st) < 0) {
			free(path);
			continue;
		}
		base = substrdup(names.v[i], blen);
		dp = S_ISDIR(st.st_mode);
		rp = S_ISREG(st.st_mode);
		ok = 0;
		if (kind == CMODS)
			ok = rp && (hasext(base, ".jar") ||
			               hasext(base, ".zip") ||
			               hasext(base, ".litemod"));
		else if (kind == CRESOURCE || kind == CSHADER)
			ok = dp || (rp && hasext(base, ".zip"));
		else if (kind == CWORLD) {
			if (dp) {
				ld = strfmt("%s/level.dat", path);
				ok = exists(ld);
				free(ld);
			}
		} else if (kind == CSCREEN)
			ok = rp && hasext(base, ".png");
		if (!ok) {
			free(base);
			free(path);
			continue;
		}
		c.file = xstrdup(names.v[i]);
		c.name = c.version = NULL;
		c.enabled = !dis;
		c.size = (long)st.st_size;
		c.mtime = (long)st.st_mtime;
		if (kind == CMODS && rp)
			modmeta(path, &c.name, &c.version);
		if (!c.name)
			c.name = cleanstr(base);
		free(base);
		free(path);
		if (n == cap) {
			cap = cap ? cap * 2 : 8;
			v = xrealloc(v, cap * sizeof *v);
		}
		v[n++] = c;
	}
	strvfree(&names);
	free(dir);
	cs->v = v;
	cs->n = n;
	if (n > 1) {
		if (kind == CWORLD || kind == CSCREEN)
			qsort(v, n, sizeof *v, newestcmp);
		else
			qsort(v, n, sizeof *v, namecmp);
	}
	return 0;
}

void
contentsfree(Contents *cs)
{
	size_t i;

	for (i = 0; i < cs->n; i++) {
		free(cs->v[i].file);
		free(cs->v[i].name);
		free(cs->v[i].version);
	}
	free(cs->v);
	cs->v = NULL;
	cs->n = 0;
}

int
contenttoggle(const Inst *in, int kind, const Content *c)
{
	char *dir, *src, *dst, *newfile;
	size_t n = strlen(c->file);
	int r = -1;

	if (kind < 0 || kind >= CLAST || !safeentry(c->file))
		return seterr("invalid content");
	dir = contentpath(in, kind);
	if (hassuffix(c->file, ".disabled")) {
		if (n == 9) {
			free(dir);
			return seterr("invalid content name");
		}
		newfile = substrdup(c->file, n - 9);
	} else
		newfile = strfmt("%s.disabled", c->file);
	if (!safeentry(newfile))
		seterr("invalid content name");
	else {
		src = strfmt("%s/%s", dir, c->file);
		dst = strfmt("%s/%s", dir, newfile);
		if (lexists(dst))
			seterr("%s: exists", dst);
		else if (rename(src, dst) < 0)
			seterr("%s: %s", src, strerror(errno));
		else
			r = 0;
		free(dst);
		free(src);
	}
	free(newfile);
	free(dir);
	return r;
}

int
contentdelete(const Inst *in, int kind, const Content *c)
{
	char *dir, *path;
	int r;

	if (kind < 0 || kind >= CLAST || !safeentry(c->file))
		return seterr("invalid content");
	dir = contentpath(in, kind);
	path = strfmt("%s/%s", dir, c->file);
	r = rmrf(path);
	free(path);
	free(dir);
	return r;
}

static int
addworldzip(const char *dir, const char *zip, const char *base)
{
	char *name, *dest, *tmp, *root = NULL, *d, *fn;
	Strv names = { NULL, 0 };
	size_t i, n = strlen(base);
	int r = -1;

	if (n > 4 && hasext(base, ".zip"))
		n -= 4;
	name = substrdup(base, n);
	if (!safeentry(name)) {
		seterr("invalid world name");
		free(name);
		return -1;
	}
	dest = strfmt("%s/%s", dir, name);
	tmp = strfmt("%s/.add-%ld", dir, (long)getpid());
	if (rmrf(tmp) < 0 || mkdirp(tmp) < 0)
		goto out;
	if (unzip(zip, tmp, "", NULL, 0) < 0)
		goto out;
	fn = strfmt("%s/level.dat", tmp);
	if (exists(fn))
		root = xstrdup(tmp);
	free(fn);
	if (!root && listdir(&names, tmp) == 0) {
		for (i = 0; i < names.n && !root; i++) {
			if (names.v[i][0] == '.')
				continue;
			d = strfmt("%s/%s", tmp, names.v[i]);
			fn = strfmt("%s/level.dat", d);
			if (isdir(d) && exists(fn))
				root = d;
			else
				free(d);
			free(fn);
		}
	}
	strvfree(&names);
	if (!root) {
		seterr("%s: no level.dat in world archive", zip);
		goto out;
	}
	if (lexists(dest))
		seterr("%s already exists", name);
	else if (rename(root, dest) < 0)
		seterr("%s: %s", dest, strerror(errno));
	else
		r = 0;
out:
	rmrf(tmp);
	free(root);
	free(tmp);
	free(dest);
	free(name);
	return r;
}

int
contentadd(const Inst *in, int kind, const char *path)
{
	char *dir, *base, *dest = NULL, *ld;
	const char *end, *p;
	struct stat st;
	size_t blen;
	int r = -1;

	if (kind < 0 || kind >= CLAST || !path || !*path)
		return seterr("invalid content path");
	if (stat(path, &st) < 0)
		return seterr("%s: %s", path, strerror(errno));
	dir = contentpath(in, kind);
	if (mkdirp(dir) < 0) {
		free(dir);
		return -1;
	}
	end = path + strlen(path);
	while (end > path && end[-1] == '/')
		end--;
	p = end;
	while (p > path && p[-1] != '/')
		p--;
	blen = (size_t)(end - p);
	base = blen ? substrdup(p, blen) : NULL;
	if (!base || !safeentry(base)) {
		seterr("%s: invalid name", path);
		free(base);
		free(dir);
		return -1;
	}
	dest = strfmt("%s/%s", dir, base);
	if (lexists(dest)) {
		seterr("%s already exists", base);
		goto out;
	}
	if (kind == CWORLD) {
		if (S_ISDIR(st.st_mode)) {
			ld = strfmt("%s/level.dat", path);
			if (!exists(ld)) {
				seterr("%s: not a world directory", path);
				free(ld);
				goto out;
			}
			free(ld);
			r = cprf(path, dest);
		} else if (S_ISREG(st.st_mode) && hasext(base, ".zip")) {
			r = addworldzip(dir, path, base);
		} else
			seterr("%s: not a world directory or zip", path);
	} else if (S_ISREG(st.st_mode) ||
	           (S_ISDIR(st.st_mode) &&
	            (kind == CRESOURCE || kind == CSHADER)))
		r = cprf(path, dest);
	else
		seterr("%s: unsupported file type", path);
	if (r < 0)
		rmrf(dest);
out:
	free(dest);
	free(base);
	free(dir);
	return r;
}
