/* See LICENSE file for copyright and license details. */
#include <libgen.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mctui.h"

typedef struct {
	const char *path;
	const char *name, *version;
	char *raw[6];
	int slow;
} Meta;

static const char *const metanames[] = {
	"fabric.mod.json", "quilt.mod.json", "mcmod.info",
	"META-INF/mods.toml", "META-INF/neoforge.mods.toml", "META-INF/MANIFEST.MF", NULL
};

const char *const contentdir[CLAST] = { "mods", "resourcepacks", "shaderpacks", "saves", "screenshots" };

static char *
tomlget(const char *s, const char *key)
{
	char *copy = xstrdup(s), *l, *end, k[32], quote[2], val[256];

	while ((l = strtoken(&copy, "\n")))
		if (sscanf(l, " %31[A-Za-z] = %1[\"']%255[^\r]", k, quote, val) == 3 &&
		    !strcmp(k, key) && (end = strchr(val, *quote)))
			return substrdup(val, (size_t)(end - val));
	return NULL;
}

static void
readall(void *arg)
{
	Meta *m = arg;

	zipreads(m->path, metanames, m->raw);
}

/* a candidate's contents: from the one zipreads() pass, or one by one if that was not complete,
 * because of fabric.mod.json or an unreadable member that the precedence would not have needed */
static char *
metaread(Meta *m, size_t i)
{
	return m->slow ? zipread(m->path, metanames[i]) : m->raw[i];
}

/* the name and version a mod gives itself, in the format of whichever loader it is for */
static void
readmeta(void *arg)
{
	Meta *m = arg;
	Json *j;
	char *s, *p;
	void *mark;
	size_t i;

	mark = memmark();
	if (try(readall, m) < 0) {
		m->slow = 1;
		memfree(mark); /* drop anything read before the broken member */
	}
	if ((s = metaread(m, 0))) {
		j = jparse(s);
		m->name = jstr(j, "name");
		m->version = jstr(j, "version");
		m->slow = 1;
	} else if ((s = metaread(m, 1))) {
		j = jget(jparse(s), "quilt_loader");
		m->name = jstr(jget(j, "metadata"), "name");
		m->version = jstr(j, "version");
	} else if ((s = metaread(m, 2))) {
		j = jparse(s);
		j = j->type == JARR ? j : jget(j, "modList");
		m->name = jstr(j ? j->child : NULL, "name");
		m->version = jstr(j ? j->child : NULL, "version");
	}
	for (i = 0; !m->name && i < 2; i++) {
		if (!(s = metaread(m, 3 + i)))
			continue;
		m->name = tomlget(s, "displayName");
		m->version = tomlget(s, "version");
	}
	if (m->version && strstr(m->version, "${")) {
		m->version = NULL;
		s = metaread(m, 5);
		if (s && (p = strstr(s, "Implementation-Version: ")))
			m->version = substrdup(p + 24, strcspn(p + 24, "\r\n"));
	}
}

static int
wanted(int kind, const char *path, const char *name, const struct stat *st)
{
	int zip = S_ISREG(st->st_mode) && hassuffix(name, ".zip");

	switch (kind) {
	case CMODS:
		return zip || (S_ISREG(st->st_mode) && (hassuffix(name, ".jar") || hassuffix(name, ".litemod")));
	case CWORLD:
		return exists(strfmt("%s/level.dat", path));
	case CSCREEN:
		return S_ISREG(st->st_mode) && hassuffix(name, ".png");
	default:
		return zip || S_ISDIR(st->st_mode);
	}
}

static int
byname(const void *a, const void *b)
{
	const Content *x = a, *y = b;
	int r = strcasecmp(x->name, y->name);

	return r ? r : strcmp(x->file, y->file);
}

static int
bytime(const void *a, const void *b)
{
	const Content *x = a, *y = b;

	return x->mtime == y->mtime ? byname(a, b) : x->mtime < y->mtime ? 1 : -1;
}

char *
contentpath(const Inst *in, int kind, const char *file)
{
	return strfmt("%s/%s/%s", in->gamedir, contentdir[kind], file);
}

void
contentlist(Contents *cs, const Inst *in, int kind)
{
	Strv names = { 0 };
	struct stat st;
	Meta m;
	char *name;
	size_t i;
	int off;

	listdir(&names, contentpath(in, kind, ""));
	for (i = 0; i < names.n; i++) {
		m = (Meta){ .path = contentpath(in, kind, names.v[i]) };
		off = hassuffix(names.v[i], ".disabled");
		name = substrdup(names.v[i], strlen(names.v[i]) - (off ? 9 : 0));
		if (*name == '.' || stat(m.path, &st) < 0 || !wanted(kind, m.path, name, &st))
			continue;
		if (kind == CMODS)
			try(readmeta, &m);
		PUSH(cs, (Content){ names.v[i], m.name ? m.name : name, m.version, !off, st.st_mtime });
	}
	if (cs->n)
		qsort(cs->v, cs->n, sizeof *cs->v, kind == CWORLD || kind == CSCREEN ? bytime : byname);
}

static void
move(const char *src, const char *dst)
{
	struct stat st;

	if (lstat(dst, &st) == 0)
		err("%s already exists", strrchr(dst, '/') + 1);
	if (rename(src, dst) < 0)
		syserr(src);
}

void
contenttoggle(const Inst *in, int kind, const char *file)
{
	char *path = contentpath(in, kind, file);

	if (hassuffix(path, ".disabled"))
		move(path, substrdup(path, strlen(path) - 9));
	else
		move(path, strfmt("%s.disabled", path));
}

void
contentadd(const Inst *in, int kind, const char *path)
{
	char *tmp = contentpath(in, kind, ".add"), *root = tmp, *name = basename(xstrdup(path));
	Strv names = { 0 };
	struct stat st;
	size_t i;

	if (stat(path, &st) < 0)
		syserr(path);
	mkparent(tmp);
	rmrf(tmp);
	if (kind == CWORLD && S_ISREG(st.st_mode) && hassuffix(name, ".zip")) {
		name = substrdup(name, strlen(name) - 4);
		unzip(path, tmp, "", NULL, 0);
		listdir(&names, tmp);
		for (i = 0; i < names.n && !exists(strfmt("%s/level.dat", root)); i++)
			root = strfmt("%s/%s", tmp, names.v[i]);
	} else {
		cprf(abspath(path), tmp);
	}
	if (!safename(name) || !wanted(kind, root, name, &st)) {
		rmrf(tmp);
		err("%s: not one of the %s", path, contentdir[kind]);
	}
	move(root, contentpath(in, kind, name));
	rmrf(tmp);
}
