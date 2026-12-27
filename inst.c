/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mctui.h"

typedef struct {
	Inst in;
	Json *groups;
} Load;

const Loader loaders[] = {
	{ "net.fabricmc.fabric-loader", "Fabric", "fabric" },
	{ "org.quiltmc.quilt-loader", "Quilt", "quilt" },
	{ "net.minecraftforge", "Forge", "forge" },
	{ "net.neoforged", "NeoForge", "neoforge" },
	{ NULL, NULL, NULL }
};

/* by uid or modrinth name */
const Loader *
loaderby(const char *s)
{
	const Loader *l;

	for (l = loaders; l->uid; l++)
		if (streq(s, l->uid) || streq(s, l->slug))
			return l;
	return NULL;
}

/* an unused directory name resembling name */
static char *
newid(const char *name)
{
	size_t n = MIN(strlen(name), 200);
	char *base, *p, *id;
	struct stat st;
	int i;

	while (n && ((unsigned char)name[n] & 0xc0) == 0x80)
		n--;
	base = substrdup(name, n);
	if (!*name)
		err("it needs a name");
	for (p = base; *p; p++)
		if (!safepath((char[]){ *p, 0 }) || (p == base && *p == '.'))
			*p = '-';
	for (id = base, i = 1; lstat(datapath("instances/%s", id), &st) == 0; i++)
		id = strfmt("%s-%d", base, i);
	return id;
}

/* the line in [General] that sets key, *end is the start of the next one */
static char *
cfgfind(char *l, const char *key, char **end)
{
	size_t n = strlen(key);
	int general = 1;

	for (; *l; l = *end) {
		l += strspn(l, " \t");
		*end = l + strcspn(l, "\n");
		*end += **end == '\n';
		if (*l == '[')
			general = !strncasecmp(l, "[General]", 9);
		if (general && !strncmp(l, key, n) && l[n + strspn(l + n, " \t")] == '=')
			return l;
	}
	return NULL;
}

/* files are written by QSettings: "..." around values with special characters, \x41 escapes */
static char *
cfgget(char *s, const char *key)
{
	static const char esc[] = "nrtabfv", chr[] = "\n\r\t\a\b\f\v";
	char *end, *out, *o, saved;
	const char *p;
	unsigned cp, hi = 0;
	int n;

	if (!s || !(s = cfgfind(s, key, &end)))
		return NULL;
	while (end > s && strchr(" \t\r\n", end[-1]))
		end--;
	saved = *end;
	*end = '\0';
	s = strchr(s, '=') + 1;
	for (out = o = xstrdup(s += strspn(s, " \t")); *s; s++) {
		if (*s == '"')
			continue;
		if (*s != '\\' || !s[1]) {
			*o++ = *s;
		} else if (*++s == 'x' && sscanf(s + 1, "%4x%n", &cp, &n) == 1) {
			s += n;
			if (hi && cp >= 0xdc00 && cp < 0xe000)
				cp += 0x10000 + ((hi - 0xd800) << 10) - 0xdc00;
			hi = cp >= 0xd800 && cp < 0xdc00 ? cp : 0;
			if (cp && (cp < 0xd800 || cp >= 0xe000))
				o = pututf8(o, cp);
		} else {
			*o++ = (p = strchr(esc, *s)) ? chr[p - esc] : *s;
		}
	}
	*o = '\0';
	*end = saved;
	if (out[0] == '@' && out[1] == '@') /* a plain @ starts a type */
		memmove(out, out + 1, strlen(out));
	return *out ? out : NULL;
}

char *
instget(const Inst *in, const char *key)
{
	return cfgget(readfile(strfmt("%s/instance.cfg", in->dir), NULL), key);
}

int
insttrue(const Inst *in, const char *key)
{
	return streq(instget(in, key), "true");
}

void
instset(const Inst *in, const char *key, const char *val)
{
	char *path = strfmt("%s/instance.cfg", in->dir), *buf = readfile(path, NULL), *l, *end, *esc, *o;

	buf = buf ? buf : xstrdup("");
	while ((l = cfgfind(buf, key, &end)))
		memmove(l, end, strlen(end) + 1);
	if (val && *val) {
		esc = o = xcalloc(strlen(val) + 2, 6);
		if (*val == '@')
			*o++ = '@';
		for (; *val; val++)
			if ((unsigned char)*val < 0x20)
				o += sprintf(o, *val == '\n' ? "\\n" : "\\x%x\"\"", *val);
			else
				o += sprintf(o, strchr("\\\"", *val) ? "\\%c" : "%c", *val);
		for (l = buf; *l && strncasecmp(l, "[General]", 9); l += *l == '\n')
			l += strcspn(l, "\n");
		if (*l) {
			end = l + strcspn(l, "\n");
			buf = strfmt("%.*s\n%s=\"%s\"%s", (int)(end - buf), buf, key, esc, *end ? end : "\n");
		} else {
			buf = strfmt("[General]\n%s=\"%s\"\n%s", key, esc, buf);
		}
	}
	writefile(path, buf, strlen(buf), 0644);
}

static Json *
loadgroups(void)
{
	Json *root = jloadobj(datapath("instgroups.json")), *gs;

	jsets(root, "formatVersion", "1");
	if (!(gs = jget(root, "groups")) || gs->type != JOBJ)
		jset(root, "groups", jnew(JOBJ, NULL));
	return root;
}

/* take an instance out of its group and return that, or NULL */
static const char *
ungroup(Json *root, const char *id)
{
	Json *gs = jget(root, "groups"), *g, *list, **p;
	const char *group = NULL;
	int removed;

	jforeach(g, gs) {
		if (!(list = jget(g, "instances")) || list->type != JARR)
			continue;
		for (removed = 0, p = &list->child; *p;) {
			if (streq((*p)->str, id)) {
				if (!group)
					group = g->key;
				*p = (*p)->next;
				removed = 1;
			} else {
				p = &(*p)->next;
			}
		}
		if (removed && !list->child)
			jset(gs, g->key, NULL);
	}
	return group;
}

/* groups is loaded when it is needed first, a list of instances shares it */
static void
load(Inst *in, const char *id, Json **groups)
{
	const char *uid, *ver;
	char *s, *cfg = NULL;
	Json *c;

	*in = (Inst){ .id = xstrdup(id), .name = xstrdup(id), .dir = datapath("instances/%s", id) };
	if (!safename(id) || !(cfg = readfile(strfmt("%s/instance.cfg", in->dir), NULL)))
		err("%s: not an instance", id);
	in->gamedir = strfmt("%s/.minecraft", in->dir);
	if (!exists(in->gamedir))
		in->gamedir = strfmt("%s/minecraft", in->dir);
	if ((s = cfgget(cfg, "name")))
		in->name = s;
	in->played = (s = cfgget(cfg, "totalTimePlayed")) ? MAX(atol(s), 0) : 0;
	*groups = *groups ? *groups : loadgroups();
	in->group = ungroup(*groups, id);
	jforeach(c, jget(jload(strfmt("%s/mmc-pack.json", in->dir)), "components")) {
		if (!(uid = jstr(c, "uid")) || !(ver = jstr(c, "version")))
			continue;
		if (!strcmp(uid, "net.minecraft")) {
			in->mcver = ver;
		} else if (loaderby(uid)) {
			in->loader = loaderby(uid);
			in->loaderver = ver;
		}
	}
}

void
instload(Inst *in, const char *id)
{
	Json *groups = NULL;

	load(in, id, &groups);
}

static void
tryload(void *arg)
{
	Load *l = arg;

	load(&l->in, l->in.id, &l->groups);
}

static int
instcmp(const void *a, const void *b)
{
	const Inst *x = a, *y = b;
	int r = !x->group - !y->group;

	if (!r && x->group)
		r = strcasecmp(x->group, y->group);
	if (!r)
		r = strcasecmp(x->name, y->name);
	return r ? r : strcmp(x->id, y->id);
}

void
instlist(Insts *is)
{
	Strv names = { 0 };
	Load l = { .groups = NULL };
	size_t i;

	listdir(&names, datapath("instances"));
	for (i = 0; i < names.n; i++) {
		l.in.id = names.v[i];
		if (!safename(l.in.id) || !exists(datapath("instances/%s/instance.cfg", l.in.id)))
			continue;
		/* one with a broken file is listed with what could be read */
		try(tryload, &l);
		PUSH(is, l.in);
	}
	if (is->n)
		qsort(is->v, is->n, sizeof *is->v, instcmp);
}

/* the components named here are the ones we replace or resolve again */
static int
ours(const Json *c)
{
	const char *uid = jstr(c, "uid");

	return !uid || !strcmp(uid, "net.minecraft") || loaderby(uid) || jbool(c, "dependencyOnly") ||
	       !strncmp(uid, "org.lwjgl", 9) || !strcmp(uid, "net.fabricmc.intermediary");
}

void
instsetversion(const Inst *in, const char *mcver, const Loader *loader, const char *loaderver)
{
	char *path = strfmt("%s/mmc-pack.json", in->dir);
	Json *old = jget(jload(path), "components"), *root, *list, *c, *next;

	root = jparse("{\"components\": [{\"uid\": \"net.minecraft\", \"important\": true}], \"formatVersion\": 1}");
	list = jget(root, "components");
	jsets(list->child, "version", mcver);
	if (loader) {
		c = jadd(list, jnew(JOBJ, NULL));
		jsets(c, "uid", loader->uid);
		jsets(c, "version", loaderver);
	}
	for (c = old ? old->child : NULL; c; c = next) {
		next = c->next;
		c->next = NULL;
		if (!ours(c))
			jadd(list, c);
	}
	jsave(path, root, 0644);
}

static void
rmtmp(void *path)
{
	rmrf(path);
}

/* run fn; if it fails remove the temporary dir and fail with the same error */
static void
tmpop(void (*fn)(void *), void *arg, const char *tmp)
{
	char msg[sizeof errstr];

	if (!try(fn, arg))
		return;
	strcpy(msg, errstr);
	try(rmtmp, (void *)tmp);
	err("%s", msg);
}

typedef struct {
	Inst *in;
	const char *name, *mcver, *loaderver;
	const Loader *loader;
} Create;

static void
mkcreate(void *arg)
{
	Create *c = arg;
	char *tmp = datapath("instances/.new"), *id;

	rmrf(tmp);
	id = newid(c->name);
	loadgroups(); /* an error in that file should not come halfway */
	*c->in = (Inst){ .dir = tmp };
	mkdirs(strfmt("%s/minecraft", c->in->dir));
	instsetversion(c->in, c->mcver, c->loader, c->loaderver);
	instset(c->in, "ConfigVersion", "1.3");
	instset(c->in, "InstanceType", "OneSix");
	instset(c->in, "iconKey", "default");
	instset(c->in, "name", c->name);
	if (rename(tmp, datapath("instances/%s", id)) < 0)
		syserr(tmp);
	instload(c->in, id);
}

void
instcreate(Inst *in, const char *name, const char *mcver, const Loader *loader, const char *loaderver)
{
	Create c = { .in = in, .name = name, .mcver = mcver, .loader = loader, .loaderver = loaderver };

	tmpop(mkcreate, &c, datapath("instances/.new"));
}

void
instsetgroup(const Inst *in, const char *group)
{
	Json *root = loadgroups(), *gs = jget(root, "groups"), *list;

	ungroup(root, in->id);
	if (group && *group) {
		if (!(list = jget(jget(gs, group), "instances")) || list->type != JARR)
			list = jset(jset(gs, group, jparse("{\"hidden\": false}")), "instances", jnew(JARR, NULL));
		jadd(list, jnew(JSTR, in->id));
	}
	jsave(datapath("instgroups.json"), root, 0644);
}

typedef struct {
	const Inst *in;
	const char *newname;
} Copy;

static void
mkcopy(void *arg)
{
	static const char *const keys[] = { "totalTimePlayed", "lastTimePlayed", "lastLaunchTime" };
	Copy *c = arg;
	char *tmp = datapath("instances/.copy"), *dir;
	Inst new = { 0 };
	size_t i;

	rmrf(tmp);
	loadgroups(); /* an error in that file should not come halfway */
	new.id = newid(c->newname);
	new.dir = tmp;
	cprf(abspath(c->in->dir), new.dir); /* it may be a symlink */
	unlink(strfmt("%s/mctui.pid", new.dir));
	unlink(strfmt("%s/mctui.log", new.dir));
	for (i = 0; i < LEN(keys); i++)
		instset(&new, keys[i], NULL);
	instset(&new, "name", c->newname);
	dir = datapath("instances/%s", new.id);
	if (rename(tmp, dir) < 0)
		syserr(dir);
	new.dir = dir;
	instsetgroup(&new, c->in->group);
}

void
instcopy(const Inst *in, const char *newname)
{
	Copy c = { in, newname };

	tmpop(mkcopy, &c, datapath("instances/.copy"));
}

void
instdelete(const Inst *in)
{
	if (launchpid(in))
		err("%s is running", in->name);
	rmrf(in->dir);
	instsetgroup(in, NULL);
}

void
instexport(const Inst *in, const char *zippath)
{
	static const char *const excl[] = {
		"mctui.", "natives", "logs", "minecraft/logs", ".minecraft/logs", NULL
	};

	zipdir(zippath, in->dir, excl);
}

static void
mkimport(void *arg)
{
	/* these would run whatever the archive's author likes */
	static const char *const bad[] = {
		"PreLaunchCommand", "WrapperCommand", "PostExitCommand", "JavaPath", "OverrideCommands",
		"OverrideJavaLocation"
	};
	const char *zippath = arg;
	char *tmp = datapath("instances/.import"), *name;
	Inst in = { .dir = tmp };
	Strv names = { 0 };
	size_t i;

	rmrf(tmp);
	unzip(zippath, tmp, "", NULL, 0);
	listdir(&names, tmp);
	for (i = 0; i < names.n && !exists(strfmt("%s/instance.cfg", in.dir)); i++)
		in.dir = strfmt("%s/%s", tmp, names.v[i]);
	if (!exists(strfmt("%s/instance.cfg", in.dir))) {
		rmrf(tmp);
		err("%s: no instance.cfg in archive", zippath);
	}
	for (i = 0; i < LEN(bad); i++)
		instset(&in, bad[i], NULL);
	rmrf(strfmt("%s/mctui.pid", in.dir)); /* links would redirect what we write */
	rmrf(strfmt("%s/mctui.log", in.dir));
	rmrf(strfmt("%s/mctui.notes", in.dir));
	if (!(name = instget(&in, "name")))
		instset(&in, "name", name = in.dir == tmp ? "instance" : strrchr(in.dir, '/') + 1);
	if (rename(in.dir, datapath("instances/%s", newid(name))) < 0)
		syserr(in.dir);
	rmrf(tmp);
}

void
instimport(const char *zippath)
{
	tmpop(mkimport, (void *)zippath, datapath("instances/.import"));
}
