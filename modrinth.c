/* See LICENSE file for copyright and license details. */
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "util.h"
#include "json.h"
#include "net.h"
#include "zip.h"
#include "inst.h"
#include "content.h"
#include "modrinth.h"
#include "config.h"

static int
validfile(const char *s)
{
	return s && safepath(s) && !strchr(s, '/') && s[0] != '.';
}

static int
httpsurl(const char *s)
{
	const unsigned char *p;

	if (!s || strncasecmp(s, "https://", 8) != 0 || !s[8] || s[8] == '/')
		return 0;
	for (p = (const unsigned char *)s; *p; p++)
		if (*p <= ' ' || *p == 0x7f || *p == '\\')
			return 0;
	return 1;
}

static int
allowedpackurl(const char *url)
{
	static const char *const hosts[] = {
		"cdn.modrinth.com", "github.com",
		"raw.githubusercontent.com", "gitlab.com"
	};
	const char *h;
	size_t n, i;

	if (!httpsurl(url))
		return 0;
	h = url + 8;
	n = strcspn(h, "/?#");
	for (i = 0; i < LEN(hosts); i++)
		if (strlen(hosts[i]) == n && strncasecmp(h, hosts[i], n) == 0)
			return 1;
	return 0;
}

static const char *
jstrdef(const Json *j, const char *key, const char *def)
{
	const char *s = jstr(j, key);

	return s && *s ? s : def ? def : "";
}

static void
addfacet(Json *facets, char *a, const char *b)
{
	Json *g = jnew(JARR);

	jadd(g, jnewstr(a));
	if (b)
		jadd(g, jnewstr(b));
	jadd(facets, g);
	free(a);
}

static void
mverclear(Mver *m)
{
	free(m->id);
	free(m->projectid);
	free(m->name);
	free(m->number);
	free(m->type);
	free(m->date);
	free(m->url);
	free(m->file);
	free(m->sha1);
	strvfree(&m->deps);
	memset(m, 0, sizeof *m);
}

static int
parsemver(Mver *m, const Json *v)
{
	Json *files, *it, *sel, *d;
	const char *s, *id, *pid, *url, *vid, *dep, *name, *num, *type;
	char *res;
	double size;

	id = jstr(v, "id");
	pid = jstr(v, "project_id");
	if (!v || v->type != JOBJ || !id || !*id || !pid || !*pid ||
	    !(files = jget(v, "files")) || files->type != JARR)
		return 0;
	sel = NULL;
	jforeach(it, files) {
		if (it->type != JOBJ)
			continue;
		if (!sel || jbool(it, "primary", 0))
			sel = it;
	}
	dep = jstr(sel, "filename");
	url = jstr(sel, "url");
	if (!validfile(dep) || !httpsurl(url))
		return 0;
	s = jstr(jget(sel, "hashes"), "sha1");
	size = jnum(sel, "size", 0);
	if (size < 0 || size > (double)LONG_MAX)
		size = 0;
	name = jstrdef(v, "name", jstr(v, "version_number"));
	num = jstrdef(v, "version_number", name);
	type = jstrdef(v, "version_type", "release");
	res = xstrdup(jstrdef(v, "date_published", ""));
	if (strlen(res) > 10)
		res[10] = '\0';
	*m = (Mver){ xstrdup(id), xstrdup(pid), xstrdup(name),
		xstrdup(num), xstrdup(type), res, xstrdup(url),
		xstrdup(dep), s && *s ? xstrdup(s) : NULL, (long)size, {0} };
	jforeach(d, jget(v, "dependencies")) {
		if (d->type != JOBJ)
			continue;
		if (!(s = jstr(d, "dependency_type")) || strcmp(s, "required") != 0)
			continue;
		dep = jstr(d, "project_id");
		if (dep && *dep) {
			if (!strvhas(&m->deps, dep))
				strvpush(&m->deps, xstrdup(dep));
		} else if ((vid = jstr(d, "version_id")) && *vid) {
			strvpush(&m->deps, strfmt("version:%s", vid));
		}
	}
	return 1;
}

int
mrsearch(Hits *hs, const char *type, const char *query, const char *mcver,
	const char *loader, int offset)
{
	Json *facets, *root, *arr, *it;
	char *enc, *fjson, *q, *url;
	const char *id, *slug, *title;
	int r;

	if (!type || !*type)
		return seterr("invalid search");
	*hs = (Hits){0};
	if (offset < 0)
		offset = 0;
	facets = jnew(JARR);
	addfacet(facets, strfmt("project_type:%s", type), NULL);
	if (mcver && *mcver)
		addfacet(facets, strfmt("versions:%s", mcver), NULL);
	if (loader && *loader && (!strcmp(type, "mod") || !strcmp(type, "modpack")))
		addfacet(facets, strfmt("categories:%s", loader),
			!strcmp(loader, "quilt") ? "categories:fabric" : NULL);
	enc = urlencode(fjson = jdump(facets));
	jfree(facets);
	free(fjson);
	q = urlencode(query ? query : "");
	url = strfmt("%s/search?query=%s&limit=50&offset=%d&index=%s&facets=%s",
		modrinthurl, q, offset, query && *query ? "relevance" : "downloads", enc);
	free(q);
	free(enc);
	fjson = httpget(url, NULL, NULL);
	free(url);
	root = fjson ? jparse(fjson) : NULL;
	free(fjson);
	arr = root ? jget(root, "hits") : NULL;
	if (!root || root->type != JOBJ || !arr || arr->type != JARR) {
		r = root ? seterr("invalid search response") : -1;
		jfree(root);
		return r;
	}
	hs->total = (long)jnum(root, "total_hits", 0);
	jforeach(it, arr) {
		if (it->type != JOBJ)
			continue;
		slug = jstr(it, "slug");
		id = jstrdef(it, "project_id", slug ? slug : "");
		slug = jstrdef(it, "slug", id);
		if (!*id)
			continue;
		title = jstrdef(it, "title", slug);
		hs->v = xrealloc(hs->v, (hs->n + 1) * sizeof *hs->v);
		hs->v[hs->n++] = (Hit){ xstrdup(id), xstrdup(slug),
			xstrdup(title), xstrdup(jstrdef(it, "description", "")),
			xstrdup(jstrdef(it, "author", "")), (long)jnum(it, "downloads", 0) };
	}
	jfree(root);
	return 0;
}

void
hitsfree(Hits *hs)
{
	size_t i;

	for (i = 0; i < hs->n; i++) {
		free(hs->v[i].id);
		free(hs->v[i].slug);
		free(hs->v[i].title);
		free(hs->v[i].desc);
		free(hs->v[i].author);
	}
	free(hs->v);
	*hs = (Hits){0};
}

static void
addparam(char **url, const char *key, const char *a, const char *b)
{
	Json *j = jnew(JARR);
	char *dump, *enc, *n;

	jadd(j, jnewstr(a));
	if (b)
		jadd(j, jnewstr(b));
	dump = jdump(j);
	jfree(j);
	n = strfmt("%s%c%s=%s", *url, strchr(*url, '?') ? '&' : '?', key,
		enc = urlencode(dump));
	free(dump);
	free(enc);
	free(*url);
	*url = n;
}

int
mrversions(Mvers *ms, const char *project, const char *mcver, const char *loader)
{
	Json *root, *it;
	char *enc, *url;
	int r;

	memset(ms, 0, sizeof *ms);
	if (!project || !*project)
		return seterr("invalid project");
	url = strfmt("%s/project/%s/version", modrinthurl, enc = urlencode(project));
	free(enc);
	if (loader && *loader)
		addparam(&url, "loaders", loader, !strcmp(loader, "quilt") ? "fabric" : NULL);
	if (mcver && *mcver)
		addparam(&url, "game_versions", mcver, NULL);
	enc = httpget(url, NULL, NULL);
	free(url);
	root = enc ? jparse(enc) : NULL;
	free(enc);
	if (!root || root->type != JARR) {
		r = root ? seterr("invalid version list response") : -1;
		jfree(root);
		return r;
	}
	jforeach(it, root) {
		ms->v = xrealloc(ms->v, (ms->n + 1) * sizeof *ms->v);
		if (parsemver(&ms->v[ms->n], it))
			ms->n++;
	}
	jfree(root);
	return 0;
}

void
mversfree(Mvers *ms)
{
	while (ms->n) mverclear(&ms->v[--ms->n]);
	free(ms->v);
	*ms = (Mvers){0};
}

static Json *
recload(const Inst *in)
{
	char *p = strfmt("%s/mctui-mods.json", in->dir);
	Json *j = exists(p) ? jparsefile(p) : jnew(JOBJ);

	free(p);
	if (j && j->type != JOBJ) {
		jfree(j);
		seterr("invalid mctui-mods.json");
		return NULL;
	}
	return j;
}

static int
recinstalled(const Inst *in, int kind, const Json *rec, const char *project)
{
	const Json *e = jget(rec, project);
	const char *f = jstr(e, "file");
	char *path, *d;
	int r;

	if (!validfile(f) || (int)jnum(e, "kind", kind) != kind)
		return 0;
	path = strfmt("%s/%s/%s", in->gamedir, contentdir[kind], f);
	d = strfmt("%s.disabled", path);
	r = exists(path) || exists(d);
	free(d);
	free(path);
	return r;
}

typedef struct {
	const Inst *in;
	int kind;
	Json *rec;
	Strv seen;
	char *missing;
} MrInstall;

static int
pickversion(const Mvers *ms, const char *curid, const char *curfile)
{
	size_t i = 0, cur = ms->n;
	int pick = 0;

	if (!ms->n)
		return -1;
	if (curid)
		for (i = 0; i < ms->n; i++)
			if (ms->v[i].id && !strcmp(ms->v[i].id, curid))
				cur = i;
	if (cur == ms->n || !strcmp(ms->v[cur].type, "release"))
		for (i = 0; i < ms->n; i++)
			if (!strcmp(ms->v[i].type, "release"))
				break;
	if (i < ms->n)
		pick = (int)i;
	if (cur < ms->n && (pick > (int)cur || (pick == (int)cur &&
	    curfile && !strcmp(curfile, ms->v[pick].file))))
		return -1;
	return pick;
}

static int
downloadone(const MrInstall *c, const Mver *mv)
{
	const char *f = jstr(jget(c->rec, mv->projectid), "file");
	const char *v = jstr(jget(c->rec, mv->projectid), "version");
	char *path, *dis, *tmp;
	Dls d = {0};
	int r = 0, replace;

	if (!validfile(mv->file) || !httpsurl(mv->url))
		return seterr("invalid modrinth file");
	path = strfmt("%s/%s/%s", c->in->gamedir, contentdir[c->kind], mv->file);
	dis = strfmt("%s.disabled", path);
	replace = (exists(path) || exists(dis)) && f && v && !strcmp(f, mv->file) &&
		(!mv->id || strcmp(v, mv->id));
	if (replace || (!exists(path) && !exists(dis))) {
		tmp = strfmt("%s.new", path);
		rmrf(tmp);
		if (netinit() < 0 || mkparent(tmp) < 0)
			r = -1;
		else {
			dladd(&d, mv->url, tmp, mv->sha1, mv->size, 0);
			r = dlrun(&d, contentdir[c->kind]);
			dlfree(&d);
			if (r == 0 && rename(tmp, path) < 0)
				r = seterr("rename %s: %s", tmp, strerror(errno));
			if (r == 0)
				rmrf(dis);
			if (r < 0)
				rmrf(tmp);
		}
		free(tmp);
	}
	free(dis);
	free(path);
	return r;
}

/* project id of a dependency, asking for it if only the version is known */
static char *
depproject(const char *dep)
{
	Json *j;
	char *url, *body, *id;

	if (strncmp(dep, "version:", 8) != 0)
		return xstrdup(dep);
	body = urlencode(dep + 8);
	url = strfmt("%s/version/%s", modrinthurl, body);
	free(body);
	body = httpget(url, NULL, NULL);
	free(url);
	j = body ? jparse(body) : NULL;
	free(body);
	id = xstrdup(jstr(j, "project_id"));
	jfree(j);
	return id;
}

static int
installversion(MrInstall *c, const Mver *mv)
{
	Json *e;
	const Loader *ld = loaderbyuid(c->in->loader);
	const char *of;
	char *oldf, *path, *dep;
	size_t i;
	int r, k;

	if (downloadone(c, mv) < 0)
		return -1;
	of = jstr(jget(c->rec, mv->projectid), "file");
	oldf = of && strcmp(of, mv->file) != 0 ? xstrdup(of) : NULL;
	e = jnew(JOBJ);
	jset(e, "file", jnewstr(mv->file));
	jset(e, "version", jnewstr(mv->id ? mv->id : ""));
	jset(e, "kind", jnewnum(c->kind));
	jset(c->rec, mv->projectid, e);
	path = strfmt("%s/mctui-mods.json", c->in->dir);
	r = jwritefile(path, c->rec, 0644);
	free(path);
	if (r < 0) {
		free(oldf);
		return -1;
	}
	for (i = 0; oldf && i < 2; i++) {
		path = strfmt("%s/%s/%s%s", c->in->gamedir,
			contentdir[c->kind], oldf, i ? ".disabled" : "");
		if (rmrf(path) < 0)
			r = -1;
		free(path);
	}
	free(oldf);
	if (r < 0)
		return -1;
	if (c->kind != CMODS)
		return 0;
	for (i = 0; i < mv->deps.n; i++) {
		Mvers ms = {0};

		if (!(dep = depproject(mv->deps.v[i]))) {
			if (!c->missing)
				c->missing = xstrdup(mv->deps.v[i]);
			continue;
		}
		if (strvhas(&c->seen, dep)) {
			free(dep);
			continue;
		}
		strvpush(&c->seen, dep);
		if (recinstalled(c->in, c->kind, c->rec, dep))
			continue;
		r = mrversions(&ms, dep, c->in->mcver, ld ? ld->slug : NULL);
		k = r < 0 ? -1 : pickversion(&ms, NULL, NULL);
		if (k < 0 && !c->missing)
			c->missing = xstrdup(dep);
		if (k < 0)
			r = 0;
		else
			r = installversion(c, &ms.v[k]);
		mversfree(&ms);
		if (r < 0)
			return -1;
	}
	return 0;
}

int
mrinstall(const Inst *in, int kind, const Mver *mv)
{
	MrInstall c = {0};
	int r;

	if (!mv->projectid || !*mv->projectid)
		return seterr("version has no project id");
	c = (MrInstall){ in, kind, recload(in), {0}, NULL };
	if (!c.rec)
		return -1;
	strvpush(&c.seen, xstrdup(mv->projectid));
	r = installversion(&c, mv);
	if (r == 0 && c.missing)
		r = seterr("no compatible version for dependency %s", c.missing);
	jfree(c.rec);
	strvfree(&c.seen);
	free(c.missing);
	return r;
}

int
mrupdate(const Inst *in, int kind, int *n)
{
	MrInstall c = {0};
	Json *rec, *it;
	Strv ids = {0};
	const Loader *ld = loaderbyuid(in->loader);
	const char *f, *loader;
	char *path;
	size_t i;
	int r = 0, updated = 0, pick;

	if (n)
		*n = 0;
	if (!(rec = recload(in)))
		return -1;
	jforeach(it, rec) {
		if (it->type != JOBJ || (int)jnum(it, "kind", -1) != kind)
			continue;
		f = jstr(it, "file");
		if (!validfile(f) || hassuffix(f, ".disabled"))
			continue;
		path = strfmt("%s/%s/%s", in->gamedir, contentdir[kind], f);
		if (exists(path))
			strvpush(&ids, xstrdup(it->key));
		free(path);
	}
	c = (MrInstall){ in, kind, rec, {0}, NULL };
	loader = kind == CMODS && ld ? ld->slug : NULL;
	for (i = 0; i < ids.n; i++) {
		Mvers ms = {0};
		const char *v = jstr(jget(rec, ids.v[i]), "version");
		const char *oldf = jstr(jget(rec, ids.v[i]), "file");
		if ((r = mrversions(&ms, ids.v[i], in->mcver, loader)) < 0) {
			mversfree(&ms);
			break;
		}
		pick = pickversion(&ms, v, oldf);
		if (pick >= 0) {
			strvfree(&c.seen);
			strvpush(&c.seen, xstrdup(ids.v[i]));
			r = installversion(&c, &ms.v[pick]);
			if (r == 0)
				updated++;
		}
		mversfree(&ms);
		if (r < 0)
			break;
	}
	if (r == 0 && c.missing)
		r = seterr("no compatible version for dependency %s", c.missing);
	strvfree(&ids);
	strvfree(&c.seen);
	free(c.missing);
	jfree(rec);
	if (n)
		*n = updated;
	return r;
}

static void
addrecord(Json *rec, const char *url, const char *path)
{
	static const char prefix[] = "https://cdn.modrinth.com/data/";
	const char *file;
	Json *e;
	char *s, *p, *slash, *buf;
	size_t n = sizeof prefix - 1;
	int k;

	if (!url || strncasecmp(url, prefix, n) != 0)
		return;
	s = buf = xstrdup(url + n);
	p = strsep(&s, "/");
	if (!p || !*p || !s)
		goto done;
	if (strncmp(s, "versions/", 9) != 0)
		goto done;
	s += 9;
	slash = strsep(&s, "/");
	if (!slash || !*slash || !s)
		goto done;
	for (k = 0; k < CLAST; k++) {
		n = strlen(contentdir[k]);
		if (strncmp(path, contentdir[k], n) != 0 || path[n] != '/')
			continue;
		file = path + n + 1;
		if (validfile(file)) {
			e = jnew(JOBJ);
			jset(e, "file", jnewstr(file));
			jset(e, "version", jnewstr(slash));
			jset(e, "kind", jnewnum(k));
			jset(rec, p, e);
		}
		break;
	}
done:
	free(buf);
}

int
mrpackimport(const char *path, const char *name)
{
	char *idx, *pid;
	Json *root = NULL, *files, *deps, *it, *urls, *urlit, *rec = jnew(JOBJ);
	Inst in = {0};
	Dls dls = {0};
	const Loader *ld = NULL;
	const char *idxname, *usename, *mcver, *lver = NULL, *game, *s, *flpath, *sha1;
	size_t len, i;
	double d;
	int r = -1;

	if (!(idx = zipread(path, "modrinth.index.json", &len)))
		goto out;
	root = jparse(idx);
	free(idx);
	if (!root)
		goto out;
	if (root->type != JOBJ || jnum(root, "formatVersion", 0) != 1 ||
	    !(game = jstr(root, "game")) || strcmp(game, "minecraft") != 0 ||
	    !(deps = jget(root, "dependencies")) || deps->type != JOBJ ||
	    !(mcver = jstr(deps, "minecraft")) || !*mcver)
		goto invalid;
	if ((s = jstr(deps, "fabric-loader")) && *s)
		ld = loaderbyslug("fabric");
	else if ((s = jstr(deps, "quilt-loader")) && *s)
		ld = loaderbyslug("quilt");
	else if ((s = jstr(deps, "forge")) && *s)
		ld = loaderbyslug("forge");
	else if ((s = jstr(deps, "neoforge")) && *s)
		ld = loaderbyslug("neoforge");
	else
		s = NULL;
	lver = s;
	idxname = jstr(root, "name");
	if (!(usename = name && *name ? name : idxname) || !*usename)
		goto invalid;
	if (!(files = jget(root, "files")) || files->type != JARR)
		goto invalid;
	jforeach(it, files) {
		if (it->type != JOBJ || !safepath(flpath = jstr(it, "path")))
			goto invalid;
		if ((s = jstr(jget(it, "env"), "client")) && !strcmp(s, "unsupported"))
			continue;
		urls = jget(it, "downloads");
		if (!urls || urls->type != JARR || !urls->child)
			goto invalid;
		jforeach(urlit, urls)
			if (urlit->type != JSTR || !urlit->str ||
			    !allowedpackurl(urlit->str))
				goto invalid;
		sha1 = jstr(jget(it, "hashes"), "sha1");
		d = jnum(it, "fileSize", -1);
		if (!sha1 || strlen(sha1) != 40 ||
		    strspn(sha1, "0123456789abcdefABCDEF") != 40 ||
		    d < 0 || d > (double)LONG_MAX)
			goto invalid;
		dladd(&dls, urls->child->str, flpath, sha1, (long)d, 0);
		addrecord(rec, urls->child->str, flpath);
	}
	if (instcreate(&in, usename, NULL, mcver, ld ? ld->uid : NULL, lver) < 0)
		goto out;
	for (i = 0; i < dls.n; i++) {
		pid = strfmt("%s/%s", in.gamedir, dls.v[i].path);
		free(dls.v[i].path);
		dls.v[i].path = pid;
	}
	if (dls.n > 0 && (netinit() < 0 || dlrun(&dls, "modpack") < 0))
		goto out;
	if (unzip(path, in.gamedir, "overrides/", NULL, 0) < 0 ||
	    unzip(path, in.gamedir, "client-overrides/", NULL, 0) < 0)
		goto out;
	r = 0;
	if (rec->child) {
		pid = strfmt("%s/mctui-mods.json", in.dir);
		r = jwritefile(pid, rec, 0644);
		free(pid);
	}
out:
	if (r < 0 && in.dir)
		instdelete(&in);
	dlfree(&dls);
	jfree(rec);
	jfree(root);
	instfree(&in);
	return r;
invalid:
	seterr("invalid modpack");
	goto out;
}

int
mrpackinstall(const Mver *mv, const char *name)
{
	char *tpl;
	Dls d = {0};
	int fd, r = -1;

	if (!mv || !validfile(mv->file) || !httpsurl(mv->url))
		return seterr("invalid modpack");
	tpl = strfmt("%s/mrpack-XXXXXX", datadir);
	fd = mkstemp(tpl);
	if (fd < 0) {
		r = seterr("mkstemp %s: %s", tpl, strerror(errno));
		goto out;
	}
	close(fd);
	if (unlink(tpl) < 0) {
		r = seterr("unlink %s: %s", tpl, strerror(errno));
		goto out;
	}
	dladd(&d, mv->url, tpl, mv->sha1, mv->size, 0);
	r = dlrun(&d, "modpack");
	if (r == 0)
		r = mrpackimport(tpl, name);
out:
	dlfree(&d);
	rmrf(tpl);
	free(tpl);
	return r;
}
