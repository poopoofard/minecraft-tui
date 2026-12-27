/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include <unistd.h>
#include "mctui.h"
#include "config.h"

typedef struct {
	const char *path;
	const Json *index;
	Inst in;
} Pack;

typedef struct {
	const Inst *in;
	int kind, n;     /* n: updated so far */
	const Json *rec; /* the one to update */
} Update;

static const char *const types[] = {
	[CMODS] = "mod", [CRESOURCE] = "resourcepack", [CSHADER] = "shader", [CLAST] = "modpack"
};

static const char *
gamever(const Inst *in)
{
	if (!in->mcver)
		err("%s has no Minecraft version, choose one in the settings", in->name);
	return in->mcver;
}

/* the loaders whose mods an instance can use as list items: prefix and name in quotes */
static char *
loaderlist(const Inst *in, const char *prefix)
{
	const char *slug = in->loader->slug;

	return strfmt(strcmp(slug, "quilt") ? "\"%s%s\"" : "\"%s%s\",\"%sfabric\"", prefix, slug, prefix);
}

Json *
mrsearch(int kind, const Inst *in, const char *query, int offset)
{
	char *facets = strfmt("[\"project_type:%s\"]", types[kind]);

	if (in)
		facets = strfmt("%s,[\"versions:%s\"]", facets, gamever(in));
	if (in && in->loader && kind == CMODS)
		facets = strfmt("%s,[%s]", facets, loaderlist(in, "categories:"));
	return jget(fetch(strfmt("%s/search?query=%s&limit=50&offset=%d&index=%s&facets=%s", modrinthurl,
	                         urlencode(query), offset, *query ? "relevance" : "downloads",
	                         urlencode(strfmt("[%s]", facets))), NULL, 0), "hits");
}

Json *
mrversions(int kind, const Inst *in, const char *project)
{
	char *url = strfmt("%s/project/%s/version?", modrinthurl, urlencode(project));

	if (in)
		url = strfmt("%sgame_versions=%s", url, urlencode(strfmt("[\"%s\"]", gamever(in))));
	if (in && in->loader && kind == CMODS)
		url = strfmt("%s&loaders=%s", url, urlencode(strfmt("[%s]", loaderlist(in, ""))));
	return fetch(url, NULL, 0);
}

/* the newest release, or whatever is newest if there is none or prerelease is set */
static const Json *
newest(const Json *versions, int prerelease)
{
	const Json *v;

	jforeach(v, versions)
		if (prerelease || streq(jstr(v, "version_type"), "release"))
			return v;
	return versions->child;
}

/* the checksum is required, so the size does not matter */
static void
addfile(Dls *d, const char *url, const char *path, const Json *file)
{
	const char *sum = jstr(jget(file, "hashes"), "sha1");

	if (!url || strncmp(url, "https://", 8) || !ishex(sum, 40))
		err("%s: no usable download", path);
	dladd(d, url, path, sum, 0, 0);
}

/* download the main file of a version */
static const char *
getfile(const Json *version, const char *dir)
{
	const Json *f, *file = NULL;
	const char *name;
	Dls d = { 0 };

	jforeach(f, jget(version, "files"))
		if (!file || jbool(f, "primary"))
			file = f;
	if (!safename(name = jstr(file, "filename")))
		err("this version has no file");
	addfile(&d, jstr(file, "url"), strfmt("%s/%s", dir, name), file);
	dlrun(&d, name);
	return name;
}

/* the file of an installed project, or NULL if it is gone */
static char *
installed(const Json *rec, const Inst *in, const char *project)
{
	const Json *e = jget(rec, project);
	const char *file = jstr(e, "file");
	double kind = jnum(e, "kind");
	char *path = safename(file) && kind >= 0 && kind < CLAST ? contentpath(in, (int)kind, file) : NULL;

	if (path && !exists(path) && !exists(path = strfmt("%s.disabled", path)))
		return NULL;
	return path;
}

static void
record(Json *rec, const char *project, const char *file, const char *version, int kind)
{
	Json *e = jset(rec, project, jnew(JOBJ, NULL));

	jsets(e, "file", file);
	jsets(e, "version", version);
	jset(e, "kind", jnew(JLIT, strfmt("%d", kind)));
}

static char *
recpath(const Inst *in)
{
	return strfmt("%s/mctui-mods.json", in->dir);
}

const char *
mrinstall(const Inst *in, int kind, const Json *version)
{
	const Json *d, *dep;
	const char *name, *id = jstr(version, "project_id");
	char *old;
	Json *rec = jloadobj(recpath(in));

	if (!id || !jstr(version, "id"))
		err("invalid version");
	name = getfile(version, contentpath(in, kind, ""));
	unlink(contentpath(in, kind, strfmt("%s.disabled", name)));
	if ((old = installed(rec, in, id)) && strcmp(old, contentpath(in, kind, name)))
		unlink(old);
	record(rec, id, name, jstr(version, "id"), kind);
	jsave(recpath(in), rec, 0644);
	jforeach(d, kind == CMODS ? jget(version, "dependencies") : NULL) {
		if (!streq(jstr(d, "dependency_type"), "required"))
			continue;
		if (!(id = jstr(d, "project_id")) && jstr(d, "version_id"))
			id = jstr(fetch(strfmt("%s/version/%s", modrinthurl, jstr(d, "version_id")), NULL, 0), "project_id");
		if (!id || installed(jloadobj(recpath(in)), in, id))
			continue;
		if (!(dep = newest(mrversions(kind, in, id), 0)))
			err("%s needs %s, which has no version for this instance", name, id);
		mrinstall(in, kind, dep);
	}
	return name;
}

static void
updateone(void *arg)
{
	Update *u = arg;
	const Json *v, *new, *versions = mrversions(u->kind, u->in, u->rec->key);

	jforeach(v, versions)
		if (streq(jstr(v, "id"), jstr(u->rec, "version")))
			break;
	new = newest(versions, v && !streq(jstr(v, "version_type"), "release"));
	/* they are sorted by date, never go back */
	for (; v && v != new; v = v->next)
		;
	if (new && !v) {
		mrinstall(u->in, u->kind, new);
		u->n++;
	}
}

int
mrupdate(const Inst *in, int kind)
{
	const Json *j, *rec = jloadobj(recpath(in));
	Update u = { .in = in, .kind = kind };
	const char *path, *failed = NULL;
	int bad = 0, row = 0; /* failures, and those without a success in between */

	jforeach(j, rec) {
		path = installed(rec, in, j->key);
		if (!path || (int)jnum(j, "kind") != kind || hassuffix(path, ".disabled"))
			continue;
		u.rec = j;
		if (try(updateone, &u) == 0) {
			row = 0;
			continue;
		}
		if (streq(errstr, "cancelled"))
			err("%s", errstr);
		bad++;
		failed = failed ? failed : strfmt("%s: %s", jstr(j, "file"), errstr);
		if (++row == 3) /* it is not about single projects */
			break;
	}
	if (bad)
		err("%d updated, %d failed%s: %s", u.n, bad, row == 3 ? ", gave up" : "", failed);
	return u.n;
}

/* recognise files of a pack that come from modrinth, so they can be updated */
static void
recordurl(Json *rec, const char *url, const char *path)
{
	char project[64], version[64];
	const char *file = strchr(path, '/');
	int kind;

	if (!file || !safename(file + 1) ||
	    sscanf(url, "https://cdn.modrinth.com/data/%63[^/]/versions/%63[^/]/", project, version) != 2)
		return;
	for (kind = 0; kind < CLAST; kind++)
		if (!strcmp(path, strfmt("%s%s", contentdir[kind], file)))
			record(rec, project, file + 1, version, kind);
}

static void
fillpack(void *arg)
{
	/* the only ones the format allows */
	static const char *const hosts[] = {
		"https://cdn.modrinth.com/", "https://github.com/", "https://raw.githubusercontent.com/",
		"https://gitlab.com/"
	};
	Pack *p = arg;
	const Json *f, *u;
	const char *path;
	Json *rec = jnew(JOBJ, NULL);
	Dls dls = { 0 };
	size_t i;

	jforeach(f, jget(p->index, "files")) {
		if (streq(jstr(jget(f, "env"), "client"), "unsupported"))
			continue;
		u = jget(f, "downloads") ? jget(f, "downloads")->child : NULL;
		for (i = 0; i < LEN(hosts); i++)
			if (u && u->str && !strncmp(u->str, hosts[i], strlen(hosts[i])))
				break;
		if (i == LEN(hosts) || !safepath(path = jstr(f, "path")))
			err("the modpack has an invalid file");
		addfile(&dls, u->str, strfmt("%s/%s", p->in.gamedir, path), f);
		recordurl(rec, u->str, path);
	}
	dlrun(&dls, "modpack");
	unzip(p->path, p->in.gamedir, "overrides/", NULL, 0);
	unzip(p->path, p->in.gamedir, "client-overrides/", NULL, 0);
	if (rec->child)
		jsave(recpath(&p->in), rec, 0644);
}

void
mrpackimport(const char *path)
{
	Pack p = { .path = path };
	const Loader *l, *loader = NULL;
	const Json *deps;
	const char *lver = NULL, *v;
	char *s = zipread(path, "modrinth.index.json");

	if (!s)
		err("%s: not a Modrinth modpack", path);
	p.index = jparse(s);
	deps = jget(p.index, "dependencies");
	if (jnum(p.index, "formatVersion") != 1 || !jget(p.index, "files") || !jstr(deps, "minecraft") ||
	    !jstr(p.index, "name"))
		err("%s: invalid modpack", path);
	for (l = loaders; l->uid; l++)
		if ((v = jstr(deps, l->slug)) || (v = jstr(deps, strfmt("%s-loader", l->slug)))) {
			loader = l;
			lver = v;
		}
	instcreate(&p.in, jstr(p.index, "name"), jstr(deps, "minecraft"), loader, lver);
	if (try(fillpack, &p) < 0) {
		rmrf(p.in.dir);
		err("%s", errstr);
	}
}

static void
mrpackunpack(void *arg)
{
	const Json *version = arg;
	char *tmp = datapath("tmp");

	mrpackimport(strfmt("%s/%s", tmp, getfile(version, tmp)));
}

void
mrpackinstall(const Json *version)
{
	char *tmp = datapath("tmp"), e[sizeof errstr];

	rmrf(tmp);
	if (try(mrpackunpack, (void *)version) < 0) {
		strcpy(e, errstr);
		rmrf(tmp);
		err("%s", e);
	}
	rmrf(tmp);
}
