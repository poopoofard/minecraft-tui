/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "util.h"
#include "json.h"
#include "net.h"
#include "inst.h"
#include "meta.h"
#include "config.h"

typedef struct {
	char *uid, *ver;
	int dep, order, volat;
	Json *j;
} Comp;

typedef struct {
	Comp *v;
	size_t n;
} Comps;

typedef struct {
	char *raw, *group, *artifact, *version, *classifier, *ext, *mpath;
} Coord;

typedef struct {
	char *url, *sha1, *rel;
	long size;
	int local;
} LFile;

typedef struct {
	char *key, *ver;
	int hasart, hasnat;
	LFile art, nat;
} Lib;

typedef struct {
	Lib *v;
	size_t n;
} Libs;

enum { A_LIBRARY,
       A_JARMOD,
       A_MAVEN,
       A_AGENT,
       A_MAINJAR };

static int
validid(const char *s)
{
	return s && *s && safepath(s) && !strchr(s, '/');
}

static const char *
hostarch(void)
{
	struct utsname u;

	uname(&u);
	if (!strcmp(u.machine, "aarch64") || !strcmp(u.machine, "arm64"))
		return "arm64";
	if (!strncmp(u.machine, "armv", 4) || !strcmp(u.machine, "arm"))
		return "arm32";
	if (!strcmp(u.machine, "i386") || !strcmp(u.machine, "i686"))
		return "x86";
	return "x86_64";
}

static int
legacyarch(void)
{
	const char *a = hostarch();

	return !strcmp(a, "x86_64") || !strcmp(a, "x86");
}

static int
osarch(const char *name)
{
	return name && !strncmp(name, "linux-", 6);
}

static int
nativeshasarch(const Json *natives)
{
	const Json *k;

	jforeach(k, natives) if (osarch(k->key)) return 1;
	return 0;
}

static int
osmatch(const char *name, int hasarch)
{
	const char *arch = hostarch();
	char full[32];

	if (!strcmp(name, "linux"))
		return legacyarch() ? 1 : !hasarch;
	snprintf(full, sizeof full, "linux-%s", arch);
	if (!strcmp(name, full))
		return 1;
	return !strcmp(arch, "x86_64") && !strcmp(name, "linux-x64");
}

static int
rulesallow(const Json *lib)
{
	const Json *rules = jget(lib, "rules"), *r;
	int allow = 0, hasarch = 0;

	if (!rules)
		return 1;
	if (rules->type != JARR)
		return 0;
	jforeach(r, rules) if (osarch(jstr(jget(r, "os"), "name")))
	{
		hasarch = 1;
		break;
	}
	jforeach(r, rules)
	{
		const char *nm = jstr(jget(r, "os"), "name");
		const char *act = jstr(r, "action");

		if (nm && !osmatch(nm, hasarch))
			continue;
		if (act && !strcmp(act, "allow"))
			allow = 1;
		else if (act && !strcmp(act, "disallow"))
			allow = 0;
	}
	return allow;
}

static char *
picknative(const Json *lib)
{
	const Json *nat = jget(lib, "natives");
	const char *arch = hostarch(), *v, *os = "linux";
	char key[64], *rep;

	if (!nat || nat->type != JOBJ)
		return NULL;
	snprintf(key, sizeof key, "%s-%s", os, arch);
	v = jstr(nat, key);
	if (!v && !strcmp(arch, "x86_64")) {
		snprintf(key, sizeof key, "%s-x64", os);
		v = jstr(nat, key);
	}
	if (!v && (legacyarch() || !nativeshasarch(nat)))
		v = jstr(nat, os);
	if (!v)
		return NULL;
	rep = strrepl(v, "${arch}", !strcmp(arch, "x86") ? "32" : "64");
	if (!rep || !*rep) {
		free(rep);
		return NULL;
	}
	return rep;
}

static int
badchar(unsigned char c)
{
	return c == '/' || c == '\\' || c == ':' || c == '@' ||
	       c < 0x20 || c == 0x7f;
}

static int
validcomp(const char *s)
{
	const char *p;

	if (!s || !*s || !strcmp(s, ".") || !strcmp(s, ".."))
		return 0;
	for (p = s; *p; p++)
		if (badchar((unsigned char)*p))
			return 0;
	return 1;
}

static int
validgroup(const char *g)
{
	const char *p;

	if (!g || !*g || g[0] == '.' || hassuffix(g, ".") ||
	    strstr(g, ".."))
		return 0;
	for (p = g; *p; p++)
		if (badchar((unsigned char)*p))
			return 0;
	return 1;
}

static void
coordfree(Coord *c)
{
	free(c->raw);
	free(c->mpath);
}

static char *
coordpath(const Coord *c, const char *cls)
{
	char *g, *p;

	if (!cls)
		cls = c->classifier;
	if (cls && !validcomp(cls)) {
		seterr("invalid library classifier");
		return NULL;
	}
	g = strrepl(c->group, ".", "/");
	if (cls && *cls)
		p = strfmt("%s/%s/%s/%s-%s-%s.%s", g, c->artifact, c->version,
			   c->artifact, c->version, cls, c->ext);
	else
		p = strfmt("%s/%s/%s/%s-%s.%s", g, c->artifact, c->version,
			   c->artifact, c->version, c->ext);
	free(g);
	if (!safepath(p)) {
		free(p);
		seterr("unsafe library path");
		return NULL;
	}
	return p;
}

static char *
coordkey(const Coord *c, const char *cls)
{
	const char *k = cls && *cls ? cls : c->classifier;

	return k && *k ? strfmt("%s:%s:%s", c->group, c->artifact, k) : strfmt("%s:%s", c->group, c->artifact);
}

static int
coordparse(const char *name, Coord *c)
{
	char *s, *p, *parts[4];
	int np;

	memset(c, 0, sizeof *c);
	if (!name || !*name)
		return seterr("empty library name");
	s = xstrdup(name);
	c->raw = s;
	p = strrchr(s, '@');
	if (p)
		*p++ = '\0';
	c->ext = p ? p : "jar";
	if (!validcomp(c->ext))
		goto bad;
	for (np = 0, p = s; np < 4 && p; np++) {
		parts[np] = p;
		p = strchr(p, ':');
		if (p)
			*p++ = '\0';
	}
	if (p || np < 3 || !validgroup(parts[0]) || !validcomp(parts[1]) ||
	    !validcomp(parts[2]))
		goto bad;
	c->group = parts[0];
	c->artifact = parts[1];
	c->version = parts[2];
	if (np == 4)
		c->classifier = parts[3];
	c->mpath = coordpath(c, NULL);
	if (!c->mpath) {
		coordfree(c);
		return -1;
	}
	return 0;
bad:
	coordfree(c);
	return seterr("invalid library name %s", name);
}

static int
vercmp(const char *a, const char *b)
{
	char *ea, *eb;
	long na, nb;

	while (*a && *a != '+' && *b && *b != '+') {
		if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
			na = strtol(a, &ea, 10);
			nb = strtol(b, &eb, 10);
			if (na != nb)
				return na < nb ? -1 : 1;
			a = ea;
			b = eb;
		} else if (*a != *b) {
			return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
		} else {
			a++;
			b++;
		}
	}
	if ((!*a || *a == '+') && (!*b || *b == '+'))
		return 0;
	if (!*a || *a == '+')
		return *b == '-' ? 1 : -1;
	return *a == '-' ? -1 : 1;
}

static void
lfilefree(LFile *f)
{
	free(f->url);
	free(f->sha1);
	free(f->rel);
	memset(f, 0, sizeof *f);
}

static void
libfree(Lib *l)
{
	free(l->key);
	free(l->ver);
	lfilefree(&l->art);
	lfilefree(&l->nat);
}

static char *
urlcat(const char *base, const char *rel)
{
	return hassuffix(base, "/") ? strfmt("%s%s", base, rel) : strfmt("%s/%s", base, rel);
}

static int
filespec(const Json *lib, const Json *spec, const char *base, const char *defrel,
	 LFile *f)
{
	const char *url = jstr(spec, "url");
	const char *path = jstr(spec, "path");
	const char *hint = jstr(lib, "MMC-hint");
	int specurl = url && *url;

	memset(f, 0, sizeof *f);
	if (path && *path && !safepath(path))
		return seterr("unsafe library path");
	if (!specurl && !base)
		return seterr("native library missing url");
	*f = (LFile){ .url = xstrdup(specurl ? url : base),
		      .sha1 = specurl ? xstrdup(jstr(spec, "sha1")) : NULL,
		      .size = specurl ? (long)jnum(spec, "size", 0) : 0,
		      .rel = xstrdup(path && *path ? path : defrel) };
	if (hint && !strcmp(hint, "local")) {
		free(f->url);
		free(f->sha1);
		*f = (LFile){ .rel = f->rel, .local = 1 };
	}
	return 0;
}

static int
artifact(const Json *lib, const Coord *c, int force, LFile *f)
{
	const Json *art = jpath(lib, "downloads.artifact");
	const char *abs = jstr(lib, "MMC-absoluteUrl");
	const char *url = jstr(lib, "url");
	char *base;
	int rc;

	if (!force && jlen(jget(lib, "natives")) > 0 &&
	    (!art || art->type != JOBJ))
		return 0;
	if (!abs)
		abs = jstr(lib, "MMC-absulute_url");
	if (abs && *abs)
		base = xstrdup(abs);
	else if (url && *url)
		base = urlcat(url, c->mpath);
	else
		base = urlcat(liburl, c->mpath);
	rc = filespec(lib, art, base, c->mpath, f);
	free(base);
	return rc;
}

static int
nativefile(const Json *lib, const Coord *c, const char *natcls, LFile *f)
{
	const Json *ent = jget(jget(lib, "downloads"), "classifiers");
	const char *path;
	char *rel = NULL;
	int rc;

	if (!ent || ent->type != JOBJ || !(ent = jget(ent, natcls)) ||
	    ent->type != JOBJ)
		return 0;
	path = jstr(ent, "path");
	if (!path || !*path) {
		rel = coordpath(c, natcls);
		if (!rel)
			return -1;
	}
	rc = filespec(lib, ent, NULL, rel, f);
	free(rel);
	return rc;
}

static int
emitfile(Profile *p, const Inst *in, LFile *f, Strv *list, char **out)
{
	const char *b;
	char *abs;

	if (!f->rel || (!f->local && !f->url)) {
		int r = f->rel ? seterr("missing download url") : 0;

		lfilefree(f);
		return r;
	}
	if (f->local) {
		b = strrchr(f->rel, '/');
		abs = strfmt("%s/libraries/%s", in->dir, b ? b + 1 : f->rel);
	} else {
		abs = datapath("libraries/%s", f->rel);
	}
	if (!f->local)
		dladd(&p->dls, f->url, abs, f->sha1, f->size, 0);
	if (list)
		strvpush(list, xstrdup(abs));
	if (out)
		*out = abs;
	else
		free(abs);
	lfilefree(f);
	return 0;
}

static int
hasga(Libs *ls, const char *group, const char *art)
{
	char *ga = strfmt("%s:%s", group, art);
	size_t i, len = strlen(ga);
	int found = 0;

	for (i = 0; i < ls->n && !found; i++)
		found = !strncmp(ls->v[i].key, ga, len) &&
			(!ls->v[i].key[len] || ls->v[i].key[len] == ':');
	free(ga);
	return found;
}

static int
addlega(Libs *ls, const char *name)
{
	Coord c;
	Lib l;

	if (coordparse(name, &c) < 0)
		return -1;
	if (!hasga(ls, c.group, c.artifact)) {
		memset(&l, 0, sizeof l);
		l.key = coordkey(&c, NULL);
		l.ver = xstrdup(c.version);
		l.hasart = 1;
		l.art.rel = xstrdup(c.mpath);
		l.art.url = urlcat(liburl, c.mpath);
		ls->v = xrealloc(ls->v, (ls->n + 1) * sizeof *ls->v);
		ls->v[ls->n++] = l;
	}
	coordfree(&c);
	return 0;
}

static void
setstr(char **p, const char *s)
{
	free(*p);
	*p = xstrdup(s);
}

static int
ishex40(const char *s)
{
	return s && strlen(s) == 40 &&
	       strspn(s, "0123456789abcdefABCDEF") == 40;
}

static char *
fetchmeta(const char *uid, const char *ver, long maxage)
{
	char *rel, *path, *url, *body;

	rel = ver ? strfmt("%s/%s.json", uid, ver) : strfmt("%s/index.json", uid);
	path = datapath("meta/%s", rel);
	url = urlcat(metaurl, rel);
	free(rel);
	if (mkparent(path) < 0)
		body = NULL;
	else
		body = httpcached(url, path, maxage);
	free(path);
	free(url);
	return body;
}

static int
compload(Comp *c, const Inst *in)
{
	char *path, *body;
	Json *j;

	jfree(c->j);
	c->j = NULL;
	c->order = 0;
	c->volat = 0;
	if (in && in->dir) {
		path = strfmt("%s/patches/%s.json", in->dir, c->uid);
		if (exists(path)) {
			j = jparsefile(path);
			free(path);
			if (!j)
				return -1;
			goto loaded;
		}
		free(path);
	}
	body = fetchmeta(c->uid, c->ver, 86400);
	if (!body)
		return -1;
	j = jparse(body);
	free(body);
	if (!j)
		return -1;
loaded:
	c->j = j;
	c->order = (int)jnum(j, "order", 0);
	c->volat = jbool(j, "volatile", 0);
	return 0;
}

static void
compsadd(Comps *cs, const char *uid, const char *ver, int dep)
{
	Comp c = { xstrdup(uid), xstrdup(ver), dep, 0, 0, NULL };

	cs->v = xrealloc(cs->v, (cs->n + 1) * sizeof *cs->v);
	cs->v[cs->n++] = c;
}

static size_t
compfind(const Comps *cs, const char *uid)
{
	size_t i;

	for (i = 0; i < cs->n; i++)
		if (!strcmp(cs->v[i].uid, uid))
			return i;
	return (size_t)-1;
}

static const char *
findmcver(const Comps *cs)
{
	size_t i = compfind(cs, "net.minecraft");

	return i == (size_t)-1 ? NULL : cs->v[i].ver;
}

static int
resolvecomps(Comps *cs, const Inst *in)
{
	int pass, changed;
	size_t i, j, k, idx;
	const char *mcver, *ruid, *eq, *sg, *want, *pick;

	for (pass = 0; pass < 100; pass++) {
		changed = 0;
		for (i = 0; i < cs->n; i++) {
			Json *reqs = jget(cs->v[i].j, "requires"), *r;

			if (!reqs || reqs->type != JARR)
				continue;
			jforeach(r, reqs)
			{
				ruid = jstr(r, "uid");
				eq = jstr(r, "equals");
				sg = jstr(r, "suggests");
				want = eq && *eq ? eq : (sg && *sg ? sg : NULL);
				if (!validid(ruid))
					return seterr("invalid requires uid");
				if (want && !validid(want))
					return seterr("invalid requires version");
				j = compfind(cs, ruid);
				if (j == (size_t)-1) {
					Vers vs = { NULL, 0 };

					mcver = findmcver(cs);
					if (want)
						pick = want;
					else if (!strcmp(ruid, "net.fabricmc.intermediary") && mcver)
						pick = mcver;
					else {
						if (metaversions(&vs, ruid, mcver) < 0)
							return -1;
						pick = vs.n ? vs.v[0].version : NULL;
						for (k = 0; k < vs.n; k++)
							if (vs.v[k].recommended) {
								pick = vs.v[k].version;
								break;
							}
						if (!pick)
							return seterr("no versions for %s", ruid);
					}
					idx = cs->n;
					compsadd(cs, ruid, pick, 1);
					versfree(&vs);
					if (compload(&cs->v[idx], in) < 0)
						return -1;
					changed = 1;
				} else if (j != i && want &&
					   (cs->v[j].dep || cs->v[j].volat) &&
					   strcmp(cs->v[j].ver, want) != 0) {
					free(cs->v[j].ver);
					cs->v[j].ver = xstrdup(want);
					if (compload(&cs->v[j], in) < 0)
						return -1;
					changed = 1;
				}
			}
		}
		if (!changed)
			return 0;
	}
	return seterr("dependency resolution did not converge");
}

static void
appendstrs(Strv *sv, const Json *arr)
{
	const Json *e;

	jforeach(e, arr) if (e->type == JSTR && e->str) strvpush(sv, xstrdup(e->str));
}

static int
addlib(Profile *p, const Inst *in, Libs *ls, const Json *item, int kind)
{
	const Json *lib = item;
	const char *arg, *name, *cls;
	Coord c;
	LFile f;
	Lib nl;
	char *natcls = NULL, *abs = NULL, *a;
	size_t i;
	int rc = -1;

	if (kind == A_AGENT) {
		lib = jget(item, "library");
		if (!lib || lib->type != JOBJ)
			lib = item;
	}
	if (kind != A_MAINJAR && !rulesallow(lib))
		return 0;
	name = jstr(lib, "name");
	if (!name)
		return seterr("library without name");
	if (coordparse(name, &c) < 0)
		return -1;
	if (kind == A_LIBRARY) {
		memset(&nl, 0, sizeof nl);
		natcls = picknative(lib);
		if (artifact(lib, &c, 0, &nl.art) < 0 ||
		    (natcls && nativefile(lib, &c, natcls, &nl.nat) < 0))
			goto out;
		nl.hasart = nl.art.rel != NULL;
		nl.hasnat = nl.nat.rel != NULL;
		if (!nl.hasart && !nl.hasnat) {
			rc = 0;
			goto out;
		}
		cls = c.classifier && *c.classifier ? c.classifier : natcls;
		nl.key = coordkey(&c, cls);
		nl.ver = xstrdup(c.version);
		for (i = 0; i < ls->n; i++)
			if (!strcmp(ls->v[i].key, nl.key))
				break;
		if (i == ls->n) {
			ls->v = xrealloc(ls->v, (ls->n + 1) * sizeof *ls->v);
			ls->v[ls->n++] = nl;
			memset(&nl, 0, sizeof nl);
		} else if (vercmp(nl.ver, ls->v[i].ver) > 0) {
			libfree(&ls->v[i]);
			ls->v[i] = nl;
			memset(&nl, 0, sizeof nl);
		}
		rc = 0;
		goto out;
	}
	if (artifact(lib, &c, 1, &f) < 0)
		goto out;
	rc = emitfile(p, in, &f, kind == A_JARMOD ? &p->jarmods : NULL,
		      kind == A_JARMOD ? NULL : &abs);
	if (rc == 0) {
		if (kind == A_AGENT) {
			arg = jstr(item, "argument");
			if (!arg)
				arg = jstr(lib, "argument");
			if (arg && *arg)
				a = strfmt("-javaagent:%s=%s", abs, arg);
			else
				a = strfmt("-javaagent:%s", abs);
			strvpush(&p->jvmargs, a);
		} else if (kind == A_MAVEN) {
			if (c.classifier && !strcmp(c.classifier, "installer")) {
				free(p->forgeinstaller);
				p->forgeinstaller = abs;
				abs = NULL;
			}
		} else if (kind == A_MAINJAR) {
			free(p->mainjar);
			p->mainjar = abs;
			abs = NULL;
		}
	}
out:
	free(natcls);
	free(abs);
	if (kind == A_LIBRARY)
		libfree(&nl);
	else
		lfilefree(&f);
	coordfree(&c);
	return rc;
}

static void
setfield(char **dst, const Json *j, const char *key, int any)
{
	const char *s = jstr(j, key);

	if (s && (any || *s))
		setstr(dst, s);
}

static int
mergecomps(Profile *p, const Comps *cs, const Inst *in)
{
	Libs libs = { NULL, 0 };
	const Comp *c;
	const Json *lastmain = NULL, *m;
	Json *cj, *e;
	size_t i, k;
	int rc = -1;

	for (i = 0; i < cs->n; i++) {
		c = &cs->v[i];
		cj = c->j;
		if (!strcmp(c->uid, "net.minecraft")) {
			setstr(&p->mcver, c->ver);
			setstr(&p->mctype, jstr(cj, "type"));
		}
		setfield(&p->mainclass, cj, "mainClass", 0);
		setfield(&p->mcargs, cj, "minecraftArguments", 0);
		e = jget(cj, "assetIndex");
		if (e && e->type == JOBJ) {
			setfield(&p->assetid, e, "id", 1);
			setfield(&p->asseturl, e, "url", 1);
			setfield(&p->assetsha1, e, "sha1", 1);
			if (jget(e, "size"))
				p->assetsize = (long)jnum(e, "size", 0);
		}
		e = jget(cj, "mainJar");
		if (e && (e->type == JOBJ || e->type == JNULL))
			lastmain = e->type == JOBJ ? e : NULL;
		if ((e = jget(cj, "compatibleJavaMajors")) && e->type == JARR) {
			for (k = 0, m = e->child; m && k < 15; m = m->next)
				if (m->type == JNUM)
					p->javamajors[k++] = (int)m->num;
			p->javamajors[k] = 0;
		}
		setfield(&p->javaname, cj, "compatibleJavaName", 0);
		appendstrs(&p->jvmargs, jget(cj, "+jvmArgs"));
		appendstrs(&p->tweakers, jget(cj, "+tweakers"));
		appendstrs(&p->traits, jget(cj, "+traits"));
		jforeach(e, jget(cj, "jarMods")) if (addlib(p, in, &libs, e, A_JARMOD) < 0) goto out;
		jforeach(e, jget(cj, "mavenFiles")) if (addlib(p, in, &libs, e, A_MAVEN) < 0) goto out;
		jforeach(e, jget(cj, "+agents")) if (addlib(p, in, &libs, e, A_AGENT) < 0) goto out;
		jforeach(e, jget(cj, "libraries")) if (addlib(p, in, &libs, e, A_LIBRARY) < 0) goto out;
	}
	if (strvhas(&p->traits, "legacyLaunch") &&
	    (!p->mainclass || !*p->mainclass)) {
		if (addlega(&libs, "net.minecraft:launchwrapper:1.5") < 0 ||
		    addlega(&libs, "net.sf.jopt-simple:jopt-simple:4.5") < 0 ||
		    addlega(&libs, "org.ow2.asm:asm-all:4.1") < 0)
			goto out;
		setstr(&p->mainclass, "net.minecraft.launchwrapper.Launch");
		if (p->mctype && !strcmp(p->mctype, "old_alpha") &&
		    !strvhas(&p->tweakers, "net.minecraft.launchwrapper.AlphaVanillaTweaker"))
			strvpush(&p->tweakers, xstrdup("net.minecraft.launchwrapper.AlphaVanillaTweaker"));
	}
	for (i = 0; i < libs.n; i++) {
		if ((libs.v[i].hasart &&
		     emitfile(p, in, &libs.v[i].art, &p->classpath, NULL) < 0) ||
		    (libs.v[i].hasnat &&
		     emitfile(p, in, &libs.v[i].nat, &p->natives, NULL) < 0))
			goto out;
	}
	if (lastmain && addlib(p, in, &libs, lastmain, A_MAINJAR) < 0)
		goto out;
	if (p->assetid) {
		if (!safepath(p->assetid)) {
			seterr("invalid asset index id");
			goto out;
		}
		if (p->asseturl && *p->asseturl) {
			char *path = datapath("assets/indexes/%s.json", p->assetid);

			dladd(&p->dls, p->asseturl, path, p->assetsha1, p->assetsize, 0);
			free(path);
		}
	}
	rc = 0;
out:
	for (i = 0; i < libs.n; i++)
		libfree(&libs.v[i]);
	free(libs.v);
	return rc;
}

int
metaresolve(Profile *p, const Inst *in)
{
	Json *root = NULL, *comps, *cj;
	Comps cs = { NULL, 0 };
	char *path;
	size_t i;
	int rc = -1;

	memset(p, 0, sizeof *p);
	if (!in || !in->dir)
		return seterr("invalid instance");
	path = strfmt("%s/mmc-pack.json", in->dir);
	root = jparsefile(path);
	free(path);
	if (!root)
		return -1;
	comps = jget(root, "components");
	if (!comps || comps->type != JARR) {
		seterr("mmc-pack.json: missing components");
		goto out;
	}
	jforeach(cj, comps)
	{
		const char *uid = jstr(cj, "uid");
		const char *ver = jstr(cj, "version");
		int dep = jbool(cj, "dependencyOnly", 0);
		size_t idx;

		if (!validid(uid) || !validid(ver)) {
			seterr("invalid component in mmc-pack.json");
			goto out;
		}
		idx = compfind(&cs, uid);
		if (idx != (size_t)-1) {
			free(cs.v[idx].ver);
			cs.v[idx].ver = xstrdup(ver);
			cs.v[idx].dep = dep;
		} else {
			compsadd(&cs, uid, ver, dep);
		}
	}
	if (cs.n == 0) {
		seterr("mmc-pack.json has no components");
		goto out;
	}
	for (i = 0; i < cs.n; i++)
		if (compload(&cs.v[i], in) < 0)
			goto out;
	if (resolvecomps(&cs, in) < 0)
		goto out;
	for (i = 1; i < cs.n; i++) {
		Comp tmp = cs.v[i];
		size_t j = i;

		while (j > 0 && cs.v[j - 1].order > tmp.order) {
			cs.v[j] = cs.v[j - 1];
			j--;
		}
		cs.v[j] = tmp;
	}
	if (mergecomps(p, &cs, in) < 0)
		goto out;
	rc = 0;
out:
	if (rc < 0)
		profilefree(p);
	for (i = 0; i < cs.n; i++) {
		free(cs.v[i].uid);
		free(cs.v[i].ver);
		jfree(cs.v[i].j);
	}
	free(cs.v);
	jfree(root);
	return rc;
}

void
profilefree(Profile *p)
{
	free(p->mcver);
	free(p->mctype);
	free(p->mainclass);
	free(p->mcargs);
	free(p->assetid);
	free(p->asseturl);
	free(p->assetsha1);
	free(p->javaname);
	strvfree(&p->jvmargs);
	strvfree(&p->tweakers);
	strvfree(&p->traits);
	strvfree(&p->classpath);
	strvfree(&p->natives);
	strvfree(&p->jarmods);
	free(p->mainjar);
	free(p->forgeinstaller);
	dlfree(&p->dls);
	memset(p, 0, sizeof *p);
}

int
metaversions(Vers *vs, const char *uid, const char *mcver)
{
	Json *root, *arr, *e;
	char *body;

	vs->v = NULL;
	vs->n = 0;
	if (!validid(uid))
		return seterr("invalid metadata uid");
	body = fetchmeta(uid, NULL, metamaxage);
	if (!body)
		return -1;
	root = jparse(body);
	free(body);
	if (!root)
		return -1;
	arr = jget(root, "versions");
	if (!arr || arr->type != JARR) {
		jfree(root);
		return seterr("invalid version index for %s", uid);
	}
	jforeach(e, arr)
	{
		const char *ver = jstr(e, "version");
		const char *s;
		const Json *r;
		int bad = 0;

		if (!validid(ver))
			continue;
		if (mcver) {
			jforeach(r, jget(e, "requires"))
			{
				const char *ruid = jstr(r, "uid");
				const char *eq = jstr(r, "equals");

				if (ruid && !strcmp(ruid, "net.minecraft") &&
				    eq && *eq && strcmp(eq, mcver) != 0)
					bad = 1;
			}
			if (bad)
				continue;
		}
		s = jstr(e, "releaseTime");
		vs->v = xrealloc(vs->v, (vs->n + 1) * sizeof *vs->v);
		vs->v[vs->n++] = (Ver){ xstrdup(ver), xstrdup(jstr(e, "type")),
					s ? strfmt("%.10s", s) : NULL, jbool(e, "recommended", 0) };
	}
	jfree(root);
	return 0;
}

void
versfree(Vers *vs)
{
	size_t i;

	for (i = 0; i < vs->n; i++) {
		free(vs->v[i].version);
		free(vs->v[i].type);
		free(vs->v[i].date);
	}
	free(vs->v);
	vs->v = NULL;
	vs->n = 0;
}

static Json *
loadindex(const char *id, char **dir)
{
	char *path;
	Json *root;

	if (!safepath(id)) {
		seterr("invalid asset index id");
		return NULL;
	}
	path = datapath("assets/indexes/%s.json", id);
	if (dir && !exists(path)) {
		free(path);
		*dir = datapath("assets");
		return NULL;
	}
	root = jparsefile(path);
	free(path);
	return root;
}

int
metaassets(Dls *d, const Profile *p)
{
	Json *root, *objs, *o;
	int rc = -1;

	if (!p->assetid || !*p->assetid)
		return 0;
	root = loadindex(p->assetid, NULL);
	if (!root)
		return -1;
	objs = jget(root, "objects");
	if (!objs || objs->type != JOBJ) {
		seterr("invalid asset index");
		goto out;
	}
	jforeach(o, objs)
	{
		const char *hash = jstr(o, "hash");
		char *dst, *url;

		if (!ishex40(hash)) {
			seterr("invalid asset hash");
			goto out;
		}
		dst = datapath("assets/objects/%c%c/%s", hash[0], hash[1], hash);
		url = strfmt("%s/%c%c/%s", resourceurl, hash[0], hash[1], hash);
		dladd(d, url, dst, hash, (long)jnum(o, "size", 0), 0);
		free(url);
		free(dst);
	}
	rc = 0;
out:
	jfree(root);
	return rc;
}

int
metavirtual(const Profile *p, const Inst *in, char **dir)
{
	Json *root, *objs, *o;
	char *target = NULL;
	int rc = -1;

	*dir = NULL;
	if (!p || !p->assetid || !*p->assetid) {
		*dir = datapath("assets");
		return 0;
	}
	root = loadindex(p->assetid, dir);
	if (!root)
		return *dir ? 0 : -1;
	if (jbool(root, "virtual", 0))
		target = datapath("assets/virtual/%s", p->assetid);
	else if (jbool(root, "map_to_resources", 0)) {
		if (!in || !in->gamedir) {
			seterr("no game directory for resources");
			goto out;
		}
		target = strfmt("%s/resources", in->gamedir);
	}
	if (!target) {
		*dir = datapath("assets");
		rc = 0;
		goto out;
	}
	if (mkdirp(target) < 0)
		goto out;
	objs = jget(root, "objects");
	if (objs && objs->type != JOBJ) {
		seterr("invalid asset index");
		goto out;
	}
	jforeach(o, objs)
	{
		const char *name = o->key;
		const char *hash = jstr(o, "hash");
		char *src, *dst;

		if (!name || !safepath(name) || !ishex40(hash)) {
			seterr("invalid asset index");
			goto out;
		}
		src = datapath("assets/objects/%c%c/%s", hash[0], hash[1], hash);
		if (!exists(src)) {
			free(src);
			continue;
		}
		dst = strfmt("%s/%s", target, name);
		if (mkparent(dst) < 0 || cprf(src, dst) < 0) {
			free(src);
			free(dst);
			goto out;
		}
		free(src);
		free(dst);
	}
	*dir = target;
	target = NULL;
	rc = 0;
out:
	jfree(root);
	free(target);
	return rc;
}
