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

const Loader loaders[] = {
	{ "net.fabricmc.fabric-loader", "Fabric", "fabric" },
	{ "org.quiltmc.quilt-loader", "Quilt", "quilt" },
	{ "net.minecraftforge", "Forge", "forge" },
	{ "net.neoforged", "NeoForge", "neoforge" },
	{ NULL, NULL, NULL }
};

static const Loader *
loaderfind(const char *s, int slug)
{
	int i;

	if (!s)
		return NULL;
	for (i = 0; loaders[i].uid; i++)
		if (!strcmp(slug ? loaders[i].slug : loaders[i].uid, s))
			return &loaders[i];
	return NULL;
}

const Loader *
loaderbyuid(const char *uid)
{
	return loaderfind(uid, 0);
}

const Loader *
loaderbyslug(const char *slug)
{
	return loaderfind(slug, 1);
}

static char *
instdir(const char *id)
{
	return datapath("instances/%s", id);
}

static int
validid(const char *id)
{
	return id && *id && strcmp(id, ".") && strcmp(id, "..") &&
	       !strchr(id, '/') && safepath(id);
}

static char *
mkid(const char *name)
{
	size_t i, n = strlen(name);
	char *id;
	unsigned char c;

	id = xcalloc((n > 200 ? 200 : n) + 9, 1);
	for (i = 0; i < n && i < 200; i++) {
		c = (unsigned char)name[i];
		id[i] = c < 0x20 || c == 0x7f || c == '/' || c == '\\' ?
		        '-' : (char)c;
	}
	if (!*id || !strcmp(id, ".") || !strcmp(id, ".."))
		strcpy(id, "instance");
	else if (*id == '.')
		id[0] = '-';
	return id;
}

static char *
newid(const char *name)
{
	char *base = mkid(name), *id, *path;
	struct stat st;
	int n;

	for (n = 0; n <= 100000; n++) {
		id = n ? strfmt("%s-%d", base, n) : xstrdup(base);
		path = instdir(id);
		if (lstat(path, &st) < 0) {
			if (errno == ENOENT || errno == ENOTDIR) {
				free(path);
				free(base);
				return id;
			}
			seterr("%s: %s", path, strerror(errno));
			free(path);
			free(id);
			break;
		}
		free(path);
		free(id);
	}
	if (n > 100000)
		seterr("too many instances named %s", name);
	free(base);
	return NULL;
}

/* --- instance.cfg --- */

static char *
cfgescape(const char *s)
{
	size_t n = strlen(s), i, k, adv;
	char *out = xcalloc(n * 6 + 3, 1), *p = out;
	const unsigned char *u = (const unsigned char *)s;
	unsigned cp;
	int q = 0;

	for (i = 0; i < n; i++)
		if (s[i] == ';' || s[i] == ',' || s[i] == '=' || s[i] == '"')
			q = 1;
	if (n && (*s == ' ' || s[n - 1] == ' '))
		q = 1;
	if (q)
		*p++ = '"';
	for (i = 0; i < n; i += adv) {
		if (u[i] < 0x80) {
			adv = 1;
			if (u[i] == '\\' || u[i] == '"') {
				*p++ = '\\';
				*p++ = (char)u[i];
			} else if (u[i] < 0x20 || u[i] == 0x7f)
				p += sprintf(p, "\\x%04x", u[i]);
			else
				*p++ = (char)u[i];
			continue;
		}
		adv = (u[i] & 0xE0) == 0xC0 ? 2 : (u[i] & 0xF0) == 0xE0 ? 3 :
		      (u[i] & 0xF8) == 0xF0 ? 4 : 1;
		cp = adv == 2 ? (u[i] & 0x1F) : adv == 3 ? (u[i] & 0x0F) :
		     adv == 4 ? (u[i] & 0x07) : u[i];
		if (adv == 1 || i + adv > n) {
			adv = 1;
			cp = u[i];
		} else {
			for (k = 1; k < adv; k++)
				cp = (cp << 6) | (u[i + k] & 0x3F);
		}
		if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
			cp = 0xFFFD;
		if (cp < 0x10000)
			p += sprintf(p, "\\x%04x", cp);
		else {
			cp -= 0x10000;
			p += sprintf(p, "\\x%04x\\x%04x", 0xD800 + (cp >> 10),
			             0xDC00 + (cp & 0x3FF));
		}
	}
	if (q)
		*p++ = '"';
	*p = '\0';
	return out;
}

static int
hexread(const char *s, size_t n, unsigned *out)
{
	int i, h;
	unsigned v = 0;

	for (i = 0; i < 4 && (size_t)i < n && (h = hexval(s[i])) >= 0; i++)
		v = (v << 4) | (unsigned)h;
	if (!i)
		return 0;
	*out = v;
	return i;
}

static char *
cfgvalparse(const char *s, size_t n)
{
	static const char from[] = "\\\"nrt";
	static const char to[] = "\\\"\n\r\t";
	char *out = xcalloc(n + 1, 1), *o = out;
	const char *e = s + n, *q;
	unsigned cp, lo;
	int quoted = 0, cnt, lc;

	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	quoted = s < e && *s == '"';
	if (quoted)
		s++;
	else
		while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
			e--;
	while (s < e) {
		if (quoted && *s == '"')
			break;
		if (*s != '\\' || s + 1 >= e) {
			*o++ = *s++;
			continue;
		}
		s++;
		if (*s != 'x') {
			q = *s ? strchr(from, *s) : NULL;
			if (q) {
				*o++ = to[q - from];
				s++;
			} else {
				*o++ = '\\';
				*o++ = *s++;
			}
			continue;
		}
		cnt = hexread(s + 1, (size_t)(e - s - 1), &cp);
		if (!cnt) {
			*o++ = '\\';
			*o++ = 'x';
			s++;
			continue;
		}
		s += 1 + cnt;
		if (cp >= 0xD800 && cp <= 0xDBFF && s + 2 < e &&
		    s[0] == '\\' && s[1] == 'x') {
			lc = hexread(s + 2, (size_t)(e - s - 2), &lo);
			if (lc && lo >= 0xDC00 && lo <= 0xDFFF) {
				cp = 0x10000 + ((cp - 0xD800) << 10) +
				     (lo - 0xDC00);
				s += 2 + lc;
			} else
				cp = 0xFFFD;
		} else if (cp >= 0xD800 && cp <= 0xDFFF)
			cp = 0xFFFD;
		if (cp)
			o = pututf8(o, cp);
	}
	*o = '\0';
	return out;
}

static int
cfgparse(const char *line, size_t len, const char *key, size_t klen,
         int *isgen, const char **val, size_t *vlen)
{
	const char *ts, *te, *eq, *ke;

	ts = line;
	te = line + len;
	while (ts < te && (*ts == ' ' || *ts == '\t'))
		ts++;
	while (te > ts && (te[-1] == ' ' || te[-1] == '\t'))
		te--;
	if (ts == te || *ts == ';' || *ts == '#')
		return 0;
	if (*ts == '[' && te[-1] == ']') {
		*isgen = ((size_t)(te - ts) == 9 &&
		          !memcmp(ts, "[General]", 9));
		return 1;
	}
	eq = memchr(ts, '=', (size_t)(te - ts));
	if (!eq)
		return 0;
	ke = eq;
	while (ke > ts && (ke[-1] == ' ' || ke[-1] == '\t'))
		ke--;
	if ((size_t)(ke - ts) != klen || memcmp(ts, key, klen))
		return 0;
	*val = eq + 1;
	*vlen = (size_t)((line + len) - (eq + 1));
	return 2;
}

static char *
cfgget(const char *dir, const char *key)
{
	char *path, *buf, *res = NULL, *nl, *p;
	const char *val;
	size_t len, llen, vlen, klen;
	int gen = 1, isgen = 0, t;

	path = strfmt("%s/instance.cfg", dir);
	buf = readfile(path, &len);
	free(path);
	if (!buf)
		return NULL;
	klen = strlen(key);
	for (p = buf; p < buf + len; p = nl ? nl + 1 : buf + len) {
		nl = memchr(p, '\n', (size_t)(buf + len - p));
		llen = nl ? (size_t)(nl - p) : (size_t)(buf + len - p);
		if (llen && p[llen - 1] == '\r')
			llen--;
		t = cfgparse(p, llen, key, klen, &isgen, &val, &vlen);
		if (t == 1)
			gen = isgen;
		else if (t == 2 && gen) {
			free(res);
			res = cfgvalparse(val, vlen);
		}
	}
	free(buf);
	return res;
}

static int
cfgset(const char *dir, const char *key, const char *val)
{
	char *path, *buf, *out = NULL, *esc, *newval = NULL;
	const char *p, *nl, *valp, *eol = "\n";
	FILE *w = NULL;
	size_t len, llen, rawlen, vlen, klen, olen = 0;
	int gen = 1, isgen = 0, t, found = 0, any = 0, first = 1, atend = 1;
	int r = -1;

	path = strfmt("%s/instance.cfg", dir);
	buf = readfile(path, &len);
	if (!buf) {
		if (exists(path)) {
			free(path);
			return -1;
		}
		if (!val) {
			free(path);
			return 0;
		}
		buf = xstrdup("");
		len = 0;
	}
	klen = strlen(key);
	if (val) {
		esc = cfgescape(val);
		newval = strfmt("%s=%s", key, esc);
		free(esc);
	}
	w = open_memstream(&out, &olen);
	if (!w) {
		seterr("open_memstream: %s", strerror(errno));
		goto done;
	}
	for (p = buf; p < buf + len; p = nl ? nl + 1 : buf + len) {
		nl = memchr(p, '\n', (size_t)(buf + len - p));
		rawlen = nl ? (size_t)(nl - p) + 1 : (size_t)(buf + len - p);
		llen = nl ? rawlen - 1 : rawlen;
		if (first && nl && llen && p[llen - 1] == '\r')
			eol = "\r\n";
		if (llen && p[llen - 1] == '\r')
			llen--;
		if (llen)
			any = 1;
		t = cfgparse(p, llen, key, klen, &isgen, &valp, &vlen);
		if (t == 1) {
			if (gen && !isgen && val && !found) {
				if (first) {
					fputs("[General]", w);
					fputs(eol, w);
				} else if (!atend)
					fputs(eol, w);
				fputs(newval, w);
				fputs(eol, w);
				atend = 1;
				found = 1;
			}
			gen = isgen;
		}
		if (t == 2 && gen) {
			if (!found && val) {
				fputs(newval, w);
				fputs(eol, w);
			}
			found = 1;
			atend = 1;
		} else {
			fwrite(p, 1, rawlen, w);
			atend = rawlen && p[rawlen - 1] == '\n';
		}
		first = 0;
	}
	if (!found && val) {
		if (!any) {
			fputs("[General]", w);
			fputs(eol, w);
		} else if (!atend)
			fputs(eol, w);
		fputs(newval, w);
		fputs(eol, w);
	}
	fclose(w);
	w = NULL;
	r = writefile(path, out ? out : "", olen, 0644);
done:
	if (w)
		fclose(w);
	free(out);
	free(buf);
	free(newval);
	free(path);
	return r;
}

char *
instget(const Inst *in, const char *key)
{
	return cfgget(in->dir, key);
}

int
instset(const Inst *in, const char *key, const char *val)
{
	return cfgset(in->dir, key, val);
}

/* --- instgroups.json --- */

static Json *
groupsload(void)
{
	char *path;
	Json *root, *groups;

	path = datapath("instgroups.json");
	root = exists(path) ? jparsefile(path) : jnew(JOBJ);
	if (root && root->type != JOBJ) {
		seterr("%s: not an object", path);
		jfree(root);
		root = NULL;
	}
	free(path);
	if (!root)
		return NULL;
	if (!jget(root, "formatVersion"))
		jset(root, "formatVersion", jnewstr("1"));
	groups = jget(root, "groups");
	if (!groups || groups->type != JOBJ)
		jset(root, "groups", jnew(JOBJ));
	return root;
}

static char *
groupof(const char *id)
{
	char *res = NULL;
	Json *root, *g, *e;

	root = groupsload();
	jforeach(g, jget(root, "groups"))
		jforeach(e, jget(g, "instances"))
			if (!res && e->type == JSTR && e->str &&
			    !strcmp(e->str, id))
				res = xstrdup(g->key);
	jfree(root);
	return res;
}

static int
groups_modify(const char *id, const char *group)
{
	char *path;
	Json *root, *groups, *g, *next, *arr, *e, *ne;
	int r;

	if (!id || !*id)
		return seterr("invalid instance id");
	path = datapath("instgroups.json");
	if (!exists(path) && (!group || !*group)) {
		free(path);
		return 0;
	}
	root = groupsload();
	if (!root) {
		free(path);
		return -1;
	}
	groups = jget(root, "groups");
	for (g = groups->child; g; g = next) {
		next = g->next;
		arr = jget(g, "instances");
		if (!arr)
			continue;
		for (e = arr->child; e; e = ne) {
			ne = e->next;
			if (e->type == JSTR && e->str && !strcmp(e->str, id))
				jremove(arr, e);
		}
		if (!jlen(arr))
			jremove(groups, g);
	}
	if (group && *group) {
		arr = jget(groups, group);
		if (!arr || arr->type != JOBJ) {
			arr = jnew(JOBJ);
			jset(arr, "hidden", jnewbool(0));
			jset(arr, "instances", jnew(JARR));
			jset(groups, group, arr);
		}
		g = jget(arr, "instances");
		if (!g || g->type != JARR) {
			g = jnew(JARR);
			jset(arr, "instances", g);
		}
		for (e = g->child; e; e = e->next)
			if (e->type == JSTR && e->str && !strcmp(e->str, id))
				break;
		if (!e)
			jadd(g, jnewstr(id));
	}
	r = jwritefile(path, root, 0644);
	free(path);
	jfree(root);
	return r;
}

/* --- mmc-pack.json --- */

static void
readpack(Inst *in)
{
	char *path;
	const char *uid, *ver;
	Json *root, *c;

	free(in->mcver);
	free(in->loader);
	free(in->loaderver);
	in->mcver = in->loader = in->loaderver = NULL;
	path = strfmt("%s/mmc-pack.json", in->dir);
	root = exists(path) ? jparsefile(path) : NULL;
	free(path);
	jforeach(c, jget(root, "components")) {
		uid = jstr(c, "uid");
		ver = jstr(c, "version");
		if (!uid || !ver)
			continue;
		if (!strcmp(uid, "net.minecraft")) {
			if (!in->mcver)
				in->mcver = xstrdup(ver);
		} else if (!in->loader && loaderbyuid(uid)) {
			in->loader = xstrdup(uid);
			in->loaderver = xstrdup(ver);
		}
	}
	jfree(root);
}

static int
packwrite(const char *dir, const char *mcver, const char *loader,
          const char *loaderver)
{
	char *path;
	Json *old, *root, *comps, *c, *e;
	const char *uid;
	int r;

	path = strfmt("%s/mmc-pack.json", dir);
	old = exists(path) ? jparsefile(path) : NULL;
	root = jnew(JOBJ);
	comps = jnew(JARR);
	jset(root, "components", comps);
	c = jnew(JOBJ);
	jset(c, "uid", jnewstr("net.minecraft"));
	jset(c, "version", jnewstr(mcver));
	jset(c, "important", jnewbool(1));
	jadd(comps, c);
	if (loader) {
		c = jnew(JOBJ);
		jset(c, "uid", jnewstr(loader));
		jset(c, "version", jnewstr(loaderver));
		jadd(comps, c);
	}
	jforeach(e, jget(old, "components")) {
		uid = jstr(e, "uid");
		if (!uid || !*uid || !strcmp(uid, "net.minecraft") ||
		    loaderbyuid(uid) || jbool(e, "dependencyOnly", 0) ||
		    !strcmp(uid, "org.lwjgl3") || !strcmp(uid, "org.lwjgl") ||
		    !strcmp(uid, "net.fabricmc.intermediary"))
			continue;
		jadd(comps, jcopy(e));
	}
	jset(root, "formatVersion", jnewnum(1));
	r = jwritefile(path, root, 0644);
	free(path);
	jfree(root);
	jfree(old);
	return r;
}

/* --- instances --- */

static long
cfggetlong(const char *dir, const char *key)
{
	char *s, *end;
	long v;

	s = cfgget(dir, key);
	if (!s)
		return 0;
	v = strtol(s, &end, 10);
	free(s);
	if (end == s || v < 0)
		return 0;
	return v;
}

int
instload(Inst *in, const char *id)
{
	char *path, *val;

	memset(in, 0, sizeof *in);
	if (!validid(id))
		return seterr("invalid instance id");
	in->id = xstrdup(id);
	in->dir = instdir(id);
	path = strfmt("%s/.minecraft", in->dir);
	in->gamedir = path;
	if (!exists(path)) {
		free(path);
		in->gamedir = strfmt("%s/minecraft", in->dir);
	}
	path = strfmt("%s/instance.cfg", in->dir);
	if (!exists(path)) {
		seterr("%s: no instance.cfg", in->dir);
		free(path);
		instfree(in);
		return -1;
	}
	free(path);
	val = cfgget(in->dir, "name");
	if (!val || !*val) {
		free(val);
		val = xstrdup(id);
	}
	in->name = val;
	in->played = cfggetlong(in->dir, "totalTimePlayed");
	in->lastplayed = cfggetlong(in->dir, "lastTimePlayed");
	in->group = groupof(id);
	readpack(in);
	return 0;
}

void
instfree(Inst *in)
{
	free(in->id);
	free(in->dir);
	free(in->gamedir);
	free(in->name);
	free(in->group);
	free(in->mcver);
	free(in->loader);
	free(in->loaderver);
	memset(in, 0, sizeof *in);
}

void
instsfree(Insts *is)
{
	size_t i;

	for (i = 0; i < is->n; i++)
		instfree(&is->v[i]);
	free(is->v);
	is->v = NULL;
	is->n = 0;
}

static int
instcmp(const void *a, const void *b)
{
	const Inst *x = a, *y = b;
	int r;

	if (x->group && y->group) {
		r = strcasecmp(x->group, y->group);
		if (!r)
			r = strcmp(x->group, y->group);
		if (r)
			return r;
	} else if (x->group) {
		return -1;
	} else if (y->group) {
		return 1;
	}
	r = strcasecmp(x->name, y->name);
	if (!r)
		r = strcmp(x->name, y->name);
	if (!r)
		r = strcmp(x->id, y->id);
	return r;
}

int
instlist(Insts *is)
{
	char *base;
	Strv names = { NULL, 0 };
	Inst *v = NULL, in;
	size_t i, n = 0, cap = 0;

	is->v = NULL;
	is->n = 0;
	base = datapath("instances");
	if (!isdir(base)) {
		free(base);
		return 0;
	}
	if (listdir(&names, base) < 0) {
		free(base);
		return -1;
	}
	free(base);
	for (i = 0; i < names.n; i++) {
		if (names.v[i][0] == '.')
			continue;
		if (instload(&in, names.v[i]) < 0)
			continue;
		if (n == cap) {
			cap = cap ? cap * 2 : 8;
			v = xrealloc(v, cap * sizeof *v);
		}
		v[n++] = in;
	}
	strvfree(&names);
	if (n > 1)
		qsort(v, n, sizeof *v, instcmp);
	is->v = v;
	is->n = n;
	return 0;
}

static int
vercheck(const char *mcver, const char *loader, const char *loaderver,
         const Loader **lp)
{
	*lp = NULL;
	if (!mcver || !*mcver)
		return seterr("missing minecraft version");
	if (!loader)
		return 0;
	*lp = loaderbyuid(loader);
	if (!*lp)
		*lp = loaderbyslug(loader);
	if (!*lp)
		return seterr("unknown loader: %s", loader);
	if (!loaderver || !*loaderver)
		return seterr("missing loader version");
	return 0;
}

int
instcreate(Inst *out, const char *name, const char *group, const char *mcver,
           const char *loader, const char *loaderver)
{
	const Loader *l;
	char *id, *dir, *gd, *cfgpath, *esc, *text;
	int r = -1, added = 0;

	if (!name || !*name)
		return seterr("invalid instance name");
	memset(out, 0, sizeof *out);
	if (vercheck(mcver, loader, loaderver, &l) < 0)
		return -1;
	id = newid(name);
	if (!id)
		return -1;
	dir = instdir(id);
	gd = strfmt("%s/minecraft", dir);
	cfgpath = strfmt("%s/instance.cfg", dir);
	esc = cfgescape(name);
	text = strfmt("[General]\nConfigVersion=1.3\nInstanceType=OneSix\n"
	              "name=%s\niconKey=default\n", esc);
	free(esc);
	r = mkdirp(gd);
	if (r == 0)
		r = writefile(cfgpath, text, strlen(text), 0644);
	if (r == 0)
		r = packwrite(dir, mcver, l ? l->uid : NULL,
		              l ? loaderver : NULL);
	if (r == 0 && group && *group) {
		r = groups_modify(id, group);
		if (r == 0)
			added = 1;
	}
	if (r == 0 && instload(out, id) < 0)
		r = -1;
	if (r < 0) {
		instfree(out);
		rmrf(dir);
		if (added)
			groups_modify(id, NULL);
	}
	free(text);
	free(cfgpath);
	free(gd);
	free(dir);
	free(id);
	return r;
}

int
instrename(Inst *in, const char *name)
{
	if (!name || !*name)
		return seterr("invalid instance name");
	if (cfgset(in->dir, "name", name) < 0)
		return -1;
	free(in->name);
	in->name = xstrdup(name);
	return 0;
}

int
instsetgroup(Inst *in, const char *group)
{
	if (group && !*group)
		group = NULL;
	if (groups_modify(in->id, group) < 0)
		return -1;
	free(in->group);
	in->group = group ? xstrdup(group) : NULL;
	return 0;
}

int
instsetversion(Inst *in, const char *mcver, const char *loader,
               const char *loaderver)
{
	const Loader *l;

	if (vercheck(mcver, loader, loaderver, &l) < 0)
		return -1;
	if (packwrite(in->dir, mcver, l ? l->uid : NULL,
	              l ? loaderver : NULL) < 0)
		return -1;
	readpack(in);
	return 0;
}

int
instcopy(const Inst *in, const char *newname)
{
	char *id, *dir, *path;
	int r = -1;

	if (!newname || !*newname)
		return seterr("invalid instance name");
	id = newid(newname);
	if (!id)
		return -1;
	dir = instdir(id);
	if (cprf(in->dir, dir) < 0)
		goto out;
	path = strfmt("%s/mctui.pid", dir);
	rmrf(path);
	free(path);
	path = strfmt("%s/mctui.log", dir);
	rmrf(path);
	free(path);
	if (cfgset(dir, "name", newname) < 0 ||
	    cfgset(dir, "totalTimePlayed", NULL) < 0 ||
	    cfgset(dir, "lastTimePlayed", NULL) < 0 ||
	    cfgset(dir, "lastLaunchTime", NULL) < 0)
		goto out;
	if (in->group && *in->group && groups_modify(id, in->group) < 0)
		goto out;
	r = 0;
out:
	if (r < 0)
		rmrf(dir);
	free(dir);
	free(id);
	return r;
}

int
instdelete(const Inst *in)
{
	char *expected;
	int r;

	if (!validid(in->id))
		return seterr("unsafe instance path");
	expected = instdir(in->id);
	if (strcmp(expected, in->dir) != 0) {
		seterr("%s: not below instances", in->dir);
		free(expected);
		return -1;
	}
	r = rmrf(expected);
	free(expected);
	if (r < 0)
		return -1;
	return groups_modify(in->id, NULL);
}

int
instexport(const Inst *in, const char *zippath)
{
	char *excl[] = {
		"mctui.pid", "mctui.log", "logs", "minecraft/logs",
		".minecraft/logs", NULL
	};

	return zipdir(zippath, in->dir, "", excl);
}

int
instimport(const char *zippath, const char *name)
{
	static const char *const badkeys[] = {
		"PreLaunchCommand", "WrapperCommand", "PostExitCommand",
		"JavaPath", "OverrideCommands", "OverrideJavaLocation"
	};
	char *tmp, *cfg, *sub, *root = NULL, *cfgname, *finalname = NULL;
	char *id = NULL;
	Strv names = { NULL, 0 };
	size_t i;
	int setname, r = -1;

	if (!zippath || !*zippath)
		return seterr("no archive");
	if (name && !*name)
		return seterr("invalid instance name");
	tmp = datapath("instances/.import-%ld", (long)getpid());
	rmrf(tmp);
	if (unzip(zippath, tmp, "", NULL, 0) < 0)
		goto out;
	cfg = strfmt("%s/instance.cfg", tmp);
	if (exists(cfg))
		root = xstrdup(tmp);
	free(cfg);
	if (!root && listdir(&names, tmp) == 0) {
		for (i = 0; i < names.n && !root; i++) {
			if (names.v[i][0] == '.')
				continue;
			sub = strfmt("%s/%s", tmp, names.v[i]);
			cfg = strfmt("%s/instance.cfg", sub);
			if (isdir(sub) && exists(cfg))
				root = sub;
			else
				free(sub);
			free(cfg);
		}
	}
	if (!root) {
		seterr("%s: no instance.cfg in archive", zippath);
		goto out;
	}
	for (i = 0; i < LEN(badkeys); i++)
		if (cfgset(root, badkeys[i], NULL) < 0)
			goto out;
	cfgname = cfgget(root, "name");
	if (name)
		finalname = xstrdup(name);
	else if (cfgname && *cfgname)
		finalname = xstrdup(cfgname);
	else if (strcmp(root, tmp) != 0) {
		sub = strrchr(root, '/');
		finalname = xstrdup(sub + 1);
	} else
		finalname = xstrdup("instance");
	setname = name || !cfgname || !*cfgname;
	free(cfgname);
	if (setname && cfgset(root, "name", finalname) < 0)
		goto out;
	id = newid(finalname);
	if (!id)
		goto out;
	sub = instdir(id);
	if (rename(root, sub) < 0)
		seterr("%s: %s", sub, strerror(errno));
	else {
		r = 0;
		rmrf(tmp);
	}
	free(sub);
out:
	if (r < 0)
		rmrf(tmp);
	strvfree(&names);
	free(id);
	free(finalname);
	free(root);
	free(tmp);
	return r;
}
