/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <stdlib.h>
#include "mctui.h"
#include "config.h"

#if defined(__sun) /* nobody has natives for it, but those of linux are of no use */
#define OS "solaris-x86_64"
#define LEGACYOS "solaris"
#elif defined(__FreeBSD__)
#ifdef __aarch64__
#define OS "freebsd-arm64"
#else
#define OS "freebsd-x86_64"
#endif
#define LEGACYOS "freebsd"
#elif defined(__aarch64__)
#define OS "linux-arm64"
#define LEGACYOS "" /* plain "linux" means x86 */
#else
#define OS "linux-x86_64"
#define LEGACYOS "linux"
#endif

typedef struct {
	const char *uid, *ver;
	int dep; /* not chosen by the user, so others may ask for a different version */
	Json *j;
} Comp;

typedef struct {
	Comp *v;
	size_t n;
} Comps;

typedef struct {
	const char *key, *ver;
	Dl art, nat; /* path NULL if there is none */
} Lib;

typedef struct {
	Lib *v;
	size_t n;
} Libs;

void
metaversions(Vers *vs, const char *uid, const char *mcver)
{
	const Json *e, *r;
	const char *ver, *want, *date;

	if (!safename(uid))
		err("invalid component");
	jforeach(e, jget(fetch(strfmt("%s/%s/index.json", metaurl, uid),
	                       datapath("meta/%s/index.json", uid), metamaxage), "versions")) {
		want = NULL;
		jforeach(r, jget(e, "requires"))
			if (streq(jstr(r, "uid"), "net.minecraft"))
				want = jstr(r, "equals");
		if (!safename(ver = jstr(e, "version")) || (mcver && want && strcmp(want, mcver)))
			continue;
		date = jstr(e, "releaseTime");
		PUSH(vs, (Ver){ ver, jstr(e, "type"), strfmt("%.10s", date ? date : ""), jbool(e, "recommended") });
	}
}

static void
setver(Comp *c, const char *ver, const Inst *in)
{
	if (!safename(c->uid) || !safename(ver))
		err("invalid component %s", c->uid ? c->uid : "");
	c->ver = ver;
	if (!(c->j = jload(strfmt("%s/patches/%s.json", in->dir, c->uid))))
		c->j = fetch(strfmt("%s/%s/%s.json", metaurl, c->uid, urlencode(ver)),
		             datapath("meta/%s/%s.json", c->uid, ver), 86400);
}

static Comp *
find(const Comps *cs, const char *uid)
{
	size_t i;

	for (i = 0; i < cs->n; i++)
		if (streq(cs->v[i].uid, uid))
			return &cs->v[i];
	return NULL;
}

/* the version to use of a component nobody wants a specific version of */
static const char *
defaultver(const Comps *cs, const char *uid)
{
	const Comp *mc = find(cs, "net.minecraft");
	Vers vs = { 0 };
	size_t i;

	if (mc && streq(uid, "net.fabricmc.intermediary"))
		return mc->ver;
	metaversions(&vs, uid, mc ? mc->ver : NULL);
	for (i = 0; i < vs.n; i++)
		if (vs.v[i].recommended)
			return vs.v[i].version;
	return vs.n ? vs.v[0].version : NULL;
}

/* add what c requires, or change its version; returns whether it did */
static int
require(Comps *cs, size_t i, const Inst *in)
{
	const Json *r;
	const char *uid, *want;
	Comp *c, new;
	int changed = 0;

	jforeach(r, jget(cs->v[i].j, "requires")) {
		uid = jstr(r, "uid");
		if (!(want = jstr(r, "equals")))
			want = jstr(r, "suggests");
		if (!(c = find(cs, uid))) {
			new = (Comp){ .uid = uid, .dep = 1 };
			setver(&new, want ? want : defaultver(cs, uid), in);
			PUSH(cs, new);
			changed = 1;
		} else if (want && strcmp(c->ver, want) && (c->dep || jbool(c->j, "volatile"))) {
			setver(c, want, in);
			changed = 1;
		}
	}
	return changed;
}

static int
allowed(const Json *lib)
{
	const Json *r, *rules = jget(lib, "rules");
	const char *os;
	int allow = !rules || !rules->child;

	jforeach(r, rules) {
		os = jstr(jget(r, "os"), "name");
		if (!os || !strcmp(os, OS) || !strcmp(os, LEGACYOS))
			allow = streq(jstr(r, "action"), "allow");
	}
	return allow;
}

/* a library, or the variant cls of it */
static Dl
libfile(const Inst *in, const Json *lib, char *const *name, const char *cls)
{
	const Json *spec = jget(lib, "downloads");
	const char *url, *base = jstr(lib, "url");
	char *rel;

	spec = cls ? jget(jget(spec, "classifiers"), cls) : jget(spec, "artifact");
	cls = cls ? cls : name[3];
	rel = strfmt("%s/%s/%s/%s-%s%s%s.%s", strrepl(name[0], ".", "/"), name[1], name[2], name[1],
	             name[2], cls ? "-" : "", cls ? cls : "", name[4]);
	if (!safepath(rel))
		err("unsafe library name %s", rel);
	if (streq(jstr(lib, "MMC-hint"), "local"))
		return (Dl){ .path = strfmt("%s/libraries/%s", in->dir, strrchr(rel, '/') + 1) };
	if (!(url = jstr(spec, "url")) && !(url = jstr(lib, "MMC-absoluteUrl"))) {
		base = base ? base : liburl;
		url = strfmt("%s%s%s", base, hassuffix(base, "/") ? "" : "/", rel);
	}
	return (Dl){ .url = url, .path = datapath("libraries/%s", rel), .sum = jstr(spec, "sha1"),
	             .size = (long)jnum(spec, "size") };
}

/* split "group:artifact:version[:classifier][@extension]" */
static void
splitname(const Json *lib, char **name)
{
	char *s = strfmt("%s", jstr(lib, "name") ? jstr(lib, "name") : ""), *ext = strchr(s, '@');
	int i;

	if (ext)
		*ext++ = '\0';
	for (i = 0; i < 4; i++)
		name[i] = strtoken(&s, ":");
	name[4] = ext ? ext : "jar";
	if (!name[2])
		err("invalid library name %s", name[0]);
}

static const char *
addfile(Profile *p, Strv *list, const Dl *f)
{
	if (f->url)
		dladd(&p->dls, f->url, f->path, f->sum, f->size, f->exec);
	if (f->path && list && !strvhas(list, f->path)) /* natives often repeat their library */
		strvpush(list, f->path);
	return f->path;
}

static const char *
addone(Profile *p, const Inst *in, Strv *list, const Json *lib)
{
	char *name[5];
	Dl f;

	splitname(lib, name);
	f = libfile(in, lib, name, NULL);
	return addfile(p, list, &f);
}

/* like strcmp(), but numbers in the versions are compared by value */
static int
vercmp(const char *a, const char *b)
{
	char *enda, *endb;
	long x, y;

	while (*a && *b) {
		if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
			x = strtol(a, &enda, 10);
			y = strtol(b, &endb, 10);
			if (x != y)
				return x < y ? -1 : 1;
			a = enda;
			b = endb;
		} else if (*a++ != *b++) {
			return (unsigned char)a[-1] - (unsigned char)b[-1];
		}
	}
	return (unsigned char)*a - (unsigned char)*b;
}

#if defined(__FreeBSD__) && defined(__x86_64__)
/* LWJGL has natives for FreeBSD since 3.3.4, but the metadata only lists those of linux */
static const Json *
bsdlib(const Json *lib)
{
	static const char suffix[] = "-natives-linux";
	char *name[5];
	Json *new;

	splitname(lib, name);
	if (strcmp(name[0], "org.lwjgl") || !hassuffix(name[1], suffix) || vercmp(name[2], "3.3.4") < 0)
		return lib;
	new = jnew(JOBJ, NULL);
	jsets(new, "name", strfmt("org.lwjgl:%s:%s:natives-freebsd",
	                          substrdup(name[1], strlen(name[1]) - strlen(suffix)),
	                          substrdup(name[2], strcspn(name[2], "-")))); /* some are "-mojang" */
	jsets(new, "url", "https://repo1.maven.org/maven2");
	return new;
}
#endif

/* of the same library the newest version is used */
static void
addlib(Libs *ls, const Inst *in, const Json *lib)
{
	const Json *natives = jget(lib, "natives");
	const char *cls;
	char *name[5];
	Lib new = { 0 };
	size_t i;

#if defined(__FreeBSD__) && defined(__x86_64__)
	lib = bsdlib(lib);
#endif
	if (!allowed(lib))
		return;
	splitname(lib, name);
	if (!(cls = jstr(natives, OS)))
		cls = jstr(natives, LEGACYOS);
	if (cls && jget(jget(jget(lib, "downloads"), "classifiers"), cls = strrepl(cls, "${arch}", "64")))
		new.nat = libfile(in, lib, name, cls);
	if (!natives || jget(jget(lib, "downloads"), "artifact"))
		new.art = libfile(in, lib, name, NULL);
	if (!new.art.path && !new.nat.path)
		return;
	new.key = strfmt("%s:%s:%s", name[0], name[1], name[3] ? name[3] : cls ? cls : "");
	new.ver = name[2];
	for (i = 0; i < ls->n && strcmp(ls->v[i].key, new.key); i++)
		;
	if (i == ls->n)
		PUSH(ls, new);
	else if (vercmp(new.ver, ls->v[i].ver) > 0)
		ls->v[i] = new;
}

static void
append(Strv *sv, const Json *arr)
{
	const Json *e;

	jforeach(e, arr)
		if (e->type == JSTR)
			strvpush(sv, e->str);
}

static void
merge(Profile *p, Libs *libs, const Comp *c, const Inst *in)
{
	const Json *e, *j = c->j;
	const char *path, *arg, *s;

	if (!strcmp(c->uid, "net.minecraft")) {
		p->mcver = c->ver;
		p->mctype = jstr(j, "type");
	}
	if ((s = jstr(j, "mainClass")))
		p->mainclass = s;
	if ((s = jstr(j, "minecraftArguments")))
		p->mcargs = s;
	if ((e = jget(j, "assetIndex"))) {
		if (!safename(p->assetid = jstr(e, "id")) || !jstr(e, "url"))
			err("invalid asset index");
		dladd(&p->dls, jstr(e, "url"), datapath("assets/indexes/%s.json", p->assetid),
		      jstr(e, "sha1"), (long)jnum(e, "size"), 0);
	}
	if ((e = jget(j, "compatibleJavaMajors")))
		p->javamajors = e;
	append(&p->jvmargs, jget(j, "+jvmArgs"));
	append(&p->tweakers, jget(j, "+tweakers"));
	append(&p->traits, jget(j, "+traits"));
	jforeach(e, jget(j, "libraries"))
		addlib(libs, in, e);
	jforeach(e, jget(j, "+libraries"))
		addlib(libs, in, e);
	jforeach(e, jget(j, "jarMods"))
		addone(p, in, &p->jarmods, e);
	jforeach(e, jget(j, "+agents")) {
		path = addone(p, in, NULL, e);
		arg = jstr(e, "argument");
		strvpush(&p->jvmargs, strfmt("-javaagent:%s%s%s", path, arg ? "=" : "", arg ? arg : ""));
	}
	jforeach(e, jget(j, "mavenFiles"))
		if (hassuffix(path = addone(p, in, NULL, e), "-installer.jar"))
			p->forgeinstaller = path;
	if ((e = jget(j, "mainJar")))
		p->mainjar = addone(p, in, NULL, e);
}

static int
compcmp(const void *a, const void *b)
{
	const Comp *x = a, *y = b;
	double ox = jnum(x->j, "order"), oy = jnum(y->j, "order");

	return ox < oy ? -1 : ox > oy;
}

void
metaresolve(Profile *p, const Inst *in)
{
	/* Prism has its own launcher class for these versions */
	static const char legacy[] = "[{\"name\": \"net.minecraft:launchwrapper:1.5\"},"
	                             "{\"name\": \"net.sf.jopt-simple:jopt-simple:4.5\"},"
	                             "{\"name\": \"org.ow2.asm:asm-all:4.1\"}]";
	const Json *e;
	Comps cs = { 0 };
	Comp c;
	Libs libs = { 0 };
	size_t i;
	int tries = 0;

	*p = (Profile){ 0 };
	jforeach(e, jget(jload(strfmt("%s/mmc-pack.json", in->dir)), "components")) {
		c = (Comp){ .uid = jstr(e, "uid"), .dep = jbool(e, "dependencyOnly") };
		setver(&c, jstr(e, "version"), in);
		PUSH(&cs, c);
	}
	if (!cs.n)
		err("mmc-pack.json has no components");
	for (i = 0; i < cs.n; i++)
		if (require(&cs, i, in)) {
			if (++tries > 100)
				err("the requirements of %s contradict each other", cs.v[i].uid);
			i = (size_t)-1;
		}
	qsort(cs.v, cs.n, sizeof *cs.v, compcmp);
	for (i = 0; i < cs.n; i++)
		merge(p, &libs, &cs.v[i], in);
	if (!p->mainclass && strvhas(&p->traits, "legacyLaunch")) {
		p->mainclass = "net.minecraft.launchwrapper.Launch";
		jforeach(e, jparse(legacy))
			addlib(&libs, in, e);
		if (streq(p->mctype, "old_alpha"))
			strvpush(&p->tweakers, "net.minecraft.launchwrapper.AlphaVanillaTweaker");
	}
	if (!p->mainclass || !p->mainjar)
		err("nothing to launch in the metadata of %s", cs.v[0].uid);
	for (i = 0; i < libs.n; i++) {
		addfile(p, &p->classpath, &libs.v[i].art);
		addfile(p, &p->natives, &libs.v[i].nat);
	}
}

char *
metaassets(const Profile *p, const Inst *in)
{
	const Json *root, *o;
	const char *h;
	char *dir = NULL, *buf, *path;
	Dls dls = { 0 };
	size_t len;

	if (!p->assetid)
		return datapath("assets");
	root = jload(datapath("assets/indexes/%s.json", p->assetid));
	jforeach(o, jget(root, "objects")) {
		if (!ishex(h = jstr(o, "hash"), 40) || !safepath(o->key))
			err("invalid asset index %s", p->assetid);
		dladd(&dls, strfmt("%s/%.2s/%s", resourceurl, h, h), datapath("assets/objects/%.2s/%s", h, h),
		      h, (long)jnum(o, "size"), 0);
	}
	dlrun(&dls, "assets");
	if (jbool(root, "virtual"))
		dir = datapath("assets/virtual/%s", p->assetid);
	else if (jbool(root, "map_to_resources"))
		dir = strfmt("%s/resources", in->gamedir);
	else
		return datapath("assets");
	jforeach(o, jget(root, "objects")) {
		h = jstr(o, "hash");
		path = strfmt("%s/%s", dir, o->key);
		if (!exists(path) && (buf = readfile(datapath("assets/objects/%.2s/%s", h, h), &len)))
			writefile(path, buf, len, 0644);
	}
	return dir;
}
