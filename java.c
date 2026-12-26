/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <errno.h>
#include <glob.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "util.h"
#include "json.h"
#include "net.h"
#include "zip.h"
#include "inst.h"
#include "meta.h"
#include "java.h"
#include "config.h"

static int
majorof(const char *v)
{
	char *e;
	long n;

	if (!v || !*v)
		return 0;
	if (v[0] == '1' && v[1] == '.' && isdigit((unsigned char)v[2]))
		v += 2;
	if (!isdigit((unsigned char)*v))
		return 0;
	n = strtol(v, &e, 10);
	return e == v || n <= 0 || n > 1000000 ? 0 : (int)n;
}

static char *
propget(const char *line, const char *key)
{
	const char *p = line, *e;
	size_t n = strlen(key);

	p += strspn(p, " \t");
	if (strncmp(p, key, n))
		return NULL;
	p += n;
	p += strspn(p, " \t");
	if (*p++ != '=')
		return NULL;
	p += strspn(p, " \t");
	if (*p == '"' || *p == '\'') {
		e = strchr(p + 1, *p);
		p++;
	} else {
		e = p + strcspn(p, " \t\r\n");
	}
	return e && e > p ? strfmt("%.*s", (int)(e - p), p) : NULL;
}

static char *
readrelease(const char *home)
{
	char *path = strfmt("%s/release", home), *line = NULL, *ver = NULL;
	size_t cap = 0;
	FILE *fp = fopen(path, "r");

	free(path);
	if (!fp)
		return NULL;
	while (getline(&line, &cap, fp) > 0 &&
	       !(ver = propget(line, "JAVA_VERSION")))
		;
	free(line);
	fclose(fp);
	return ver;
}

int
javaprobe(Java *j, const char *path)
{
	char *real, *home, *qpath, *cmd, *ver = NULL, *qver = NULL, *line = NULL, *p, *e;
	size_t cap = 0, i;
	int major, rc = -1;
	FILE *fp;

	*j = (Java){ NULL, NULL, 0 };
	if (!path || !*path)
		return seterr("invalid java path");
	real = realpath(path, NULL);
	if (!real)
		return seterr("%s: %s", path, strerror(errno));
	home = xstrdup(real);
	for (i = 0; i < 2 && (p = strrchr(home, '/')); i++)
		*p = '\0';
	ver = readrelease(home);
	if (!ver && (p = strrchr(home, '/'))) {
		*p = '\0';
		ver = readrelease(home);
	}
	if (ver && majorof(ver) > 0)
		goto havever;
	free(ver);
	ver = NULL;
	errstr[0] = '\0';
	qpath = strrepl(real, "'", "'\\''");
	cmd = strfmt("'%s' -XshowSettings:properties -version 2>&1", qpath);
	free(qpath);
	fp = popen(cmd, "r");
	free(cmd);
	if (!fp) {
		seterr("popen: %s", strerror(errno));
		goto out;
	}
	while (getline(&line, &cap, fp) > 0) {
		if (!ver)
			ver = propget(line, "java.version");
		if (!ver && !qver && (p = strstr(line, "version \"")) &&
		    (e = strchr(p + 9, '"')) && e > p + 9)
			qver = strfmt("%.*s", (int)(e - p - 9), p + 9);
	}
	pclose(fp);
	if (!ver) {
		ver = qver;
		qver = NULL;
	}
	if (!ver) {
		seterr("cannot determine Java version from %s", path);
		goto out;
	}
havever:
	major = majorof(ver);
	if (major <= 0) {
		seterr("cannot parse Java version %s", ver);
		goto out;
	}
	*j = (Java){ xstrdup(path), ver, major };
	ver = NULL;
	errstr[0] = '\0';
	rc = 0;
out:
	free(ver);
	free(qver);
	free(line);
	free(real);
	free(home);
	return rc;
}

void
javasfree(Javas *js)
{
	size_t i;

	for (i = 0; i < js->n; i++) {
		free(js->v[i].path);
		free(js->v[i].version);
	}
	free(js->v);
	js->v = NULL;
	js->n = 0;
}

static void
tryjava(Javas *js, Strv *seen, const char *path)
{
	char *rp;
	Java j;

	if (!exists(path) || isdir(path))
		return;
	rp = realpath(path, NULL);
	if (!rp || strvhas(seen, rp)) {
		free(rp);
		return;
	}
	strvpush(seen, rp);
	if (javaprobe(&j, path) < 0)
		return;
	js->v = xrealloc(js->v, (js->n + 1) * sizeof *js->v);
	js->v[js->n++] = j;
}

static const struct {
	const char *pat;
	int root;
} jpats[] = {
	{ "%s/java/*/bin/java", 1 }, { "%s/java/*/jre/bin/java", 1 }, { "/usr/lib/jvm/*/bin/java", 0 }, { "/usr/lib/jvm/*/jre/bin/java", 0 }, { "%s/.jdks/*/bin/java", 2 }, { "%s/.jdks/*/jre/bin/java", 2 }, { "%s/.sdkman/candidates/java/*/bin/java", 2 }, { "%s/.sdkman/candidates/java/*/jre/bin/java", 2 }
};

int
javalist(Javas *js)
{
	Strv seen = { NULL, 0 };
	const char *env, *home;
	char *copy, *tok, *save, *pat;

	glob_t g;
	size_t i, k;

	js->v = NULL;
	js->n = 0;
	home = getenv("HOME");
	for (i = 0; i < LEN(jpats); i++) {
		const char *b = jpats[i].root == 1 ? datadir : jpats[i].root == 2 ? home
										  : NULL;

		if (jpats[i].root && (!b || !*b))
			continue;
		pat = jpats[i].root ? strfmt(jpats[i].pat, b) : xstrdup(jpats[i].pat);
		if (glob(pat, 0, NULL, &g) == 0) {
			for (k = 0; k < g.gl_pathc; k++)
				tryjava(js, &seen, g.gl_pathv[k]);
			globfree(&g);
		}
		free(pat);
	}
	env = getenv("JAVA_HOME");
	if (env && *env) {
		pat = strfmt("%s/bin/java", env);
		tryjava(js, &seen, pat);
		free(pat);
		pat = strfmt("%s/jre/bin/java", env);
		tryjava(js, &seen, pat);
		free(pat);
	}
	env = getenv("PATH");
	if (env) {
		copy = xstrdup(env);
		save = NULL;
		for (tok = strtok_r(copy, ":", &save); tok;
		     tok = strtok_r(NULL, ":", &save)) {
			pat = strfmt("%s/java", tok);
			tryjava(js, &seen, pat);
			free(pat);
		}
		free(copy);
	}
	strvfree(&seen);
	errstr[0] = '\0';
	return 0;
}

static Java *
pick(const Javas *js, int major)
{
	size_t i, best = js->n;

	for (i = 0; i < js->n; i++) {
		if (major && js->v[i].major != major)
			continue;
		if (best == js->n || js->v[i].major > js->v[best].major)
			best = i;
	}
	return best < js->n ? &js->v[best] : NULL;
}

char *
javafind(const Profile *p)
{
	Javas js = { NULL, 0 };
	Java *j = NULL;
	char *ret = NULL;
	size_t k;
	int major;

	javalist(&js);
	if (p->javamajors[0] == 0) {
		j = pick(&js, 0);
		if (!j)
			seterr("no Java runtime found");
	} else {
		for (k = 0; k < 16 && p->javamajors[k] && !j; k++)
			j = pick(&js, p->javamajors[k]);
	}
	if (j)
		ret = xstrdup(j->path);
	javasfree(&js);
	if (ret)
		return ret;
	if (p->javamajors[0] == 0)
		return NULL;
	major = p->javamajors[0];
	if (autojava)
		return javainstall(major);
	if (p->javaname && *p->javaname)
		seterr("no Java %d runtime found; install %s", major, p->javaname);
	else
		seterr("no Java %d runtime found; install Java %d", major, major);
	return NULL;
}

static const char *
jmostarget(void)
{
	static const struct {
		const char *m, *t;
	} map[] = {
		{ "aarch64", "linux-arm64" }, { "arm64", "linux-arm64" }, { "armv7l", "linux-arm32" }, { "armv8l", "linux-arm32" }, { "i386", "linux-x86" }, { "i686", "linux-x86" }
	};
	struct utsname u;
	size_t i;

	if (uname(&u) != 0)
		return "linux-x64";
	for (i = 0; i < LEN(map); i++)
		if (!strcmp(u.machine, map[i].m))
			return map[i].t;
	return "linux-x64";
}

static int
linkinside(const char *name, const char *target)
{
	char *s, *p, *save;
	size_t depth = 0;

	if (!target || !*target || target[0] == '/')
		return 0;
	s = strfmt("%s/../%s", name, target);
	for (p = s; *p; p++)
		if (*p == '\\' || (unsigned char)*p < 0x20 ||
		    (unsigned char)*p == 0x7f)
			goto bad;
	save = NULL;
	for (p = strtok_r(s, "/", &save); p;
	     p = strtok_r(NULL, "/", &save)) {
		if (!strcmp(p, "."))
			continue;
		if (!strcmp(p, "..")) {
			if (!depth)
				goto bad;
			depth--;
		} else {
			depth++;
		}
	}
	free(s);
	return 1;
bad:
	free(s);
	return 0;
}

static int
installrt(const Json *rt, const char *name, const char *temp, const char *dt)
{
	const Json *ck = jget(rt, "checksum");
	const char *url = jstr(rt, "url"), *type = jstr(ck, "type");
	const char *hash = jstr(ck, "hash"), *sha1 = NULL;
	Json *root = NULL, *files, *f;
	Dls d = { NULL, 0 };
	char *body, *arch, *path = NULL, hex[41];
	int rc = -1;

	if (!url || !*url)
		return seterr("runtime without url");
	if (type && !strcmp(type, "sha1") && hash && *hash)
		sha1 = hash;
	if (!dt || !strcmp(dt, "manifest")) {
		body = httpget(url, NULL, NULL);
		if (!body)
			return -1;
		if (sha1) {
			sha1buf(body, strlen(body), hex);
			if (strcmp(hex, sha1)) {
				free(body);
				return seterr("runtime manifest checksum mismatch");
			}
		}
		root = jparse(body);
		free(body);
		if (!root)
			return -1;
		files = jget(root, "files");
		if (!files || files->type != JOBJ) {
			seterr("manifest without files");
			goto out;
		}
		jforeach(f, files)
		{
			const char *fn = f->key;
			const char *kind = jstr(f, "type");
			const char *u, *sha, *target;
			const Json *raw;

			if (!fn || !*fn || fn[strlen(fn) - 1] == '/' || !safepath(fn)) {
				seterr("unsafe manifest path");
				goto out;
			}
			path = strfmt("%s/%s", temp, fn);
			if (!kind || !strcmp(kind, "file")) {
				raw = jpath(f, "downloads.raw");
				if (raw && raw->type == JOBJ) {
					u = jstr(raw, "url");
					if (!u || !*u) {
						seterr("manifest file without url");
						goto out;
					}
					sha = jstr(raw, "sha1");
					if (sha && !*sha)
						sha = NULL;
					dladd(&d, u, path, sha, (long)jnum(raw, "size", 0),
					      jbool(f, "executable", 0));
				}
			} else if (!strcmp(kind, "directory")) {
				if (mkdirp(path) < 0)
					goto out;
			} else if (!strcmp(kind, "link")) {
				target = jstr(f, "target");
				if (!linkinside(fn, target)) {
					seterr("unsafe manifest link %s", fn);
					goto out;
				}
				if (mkparent(path) < 0)
					goto out;
				if (symlink(target, path) < 0) {
					seterr("symlink %s: %s", path, strerror(errno));
					goto out;
				}
			}
			free(path);
			path = NULL;
		}
		rc = dlrun(&d, "java");
out:
		free(path);
		dlfree(&d);
		jfree(root);
		return rc;
	}
	if (strcmp(dt, "archive"))
		return seterr("invalid runtime download type");
	arch = datapath("java/.%s.archive", name);
	unlink(arch);
	dladd(&d, url, arch, sha1, 0, 0);
	rc = dlrun(&d, "java") < 0 || unzip(arch, temp, "", NULL, 1) < 0 ? -1 : 0;
	path = strfmt("%s/bin/java", temp);
	if (rc == 0 && exists(path))
		chmod(path, 0755);
	free(path);
	unlink(arch);
	dlfree(&d);
	free(arch);
	return rc;
}

char *
javainstall(int major)
{
	static const char *const uids[] = { "net.minecraft.java", "net.adoptium.java" };
	const char *ro = jmostarget(), *name, *dt;
	const Json *rt, *man, *arc;
	char *fin = NULL, *temp = NULL, *path = NULL, *url, *body;
	Json *root = NULL;
	size_t ui;
	int rc = -1;

	if (major <= 0) {
		seterr("invalid Java major");
		return NULL;
	}
	errstr[0] = '\0';
	for (ui = 0; ui < LEN(uids); ui++) {
		path = datapath("meta/%s/java%d.json", uids[ui], major);
		url = strfmt("%s/%s/java%d.json", metaurl, uids[ui], major);
		body = mkparent(path) < 0 ? NULL : httpcached(url, path, 86400);
		free(url);
		free(path);
		path = NULL;
		root = body ? jparse(body) : NULL;
		free(body);
		if (!root)
			continue;
		man = arc = NULL;
		jforeach(rt, jget(root, "runtimes"))
		{
			const char *os = jstr(rt, "runtimeOS");
			const char *dt2 = jstr(rt, "downloadType");

			if (!os || strcmp(os, ro) || !dt2)
				continue;
			if (!strcmp(dt2, "manifest") && !man)
				man = rt;
			else if (!strcmp(dt2, "archive") && !arc)
				arc = rt;
		}
		rt = man ? man : arc;
		if (!rt) {
			jfree(root);
			root = NULL;
			continue;
		}
		name = jstr(rt, "name");
		dt = jstr(rt, "downloadType");
		if (!name || name[0] == '.' || !safepath(name) || strchr(name, '/')) {
			seterr("invalid runtime name");
			goto out;
		}
		fin = datapath("java/%s", name);
		path = strfmt("%s/bin/java", fin);
		if (exists(path) && !isdir(path)) {
			rc = 0;
			goto out;
		}
		temp = strfmt("%s/java/.%s", datadir, name);
		if (rmrf(temp) < 0 || mkdirp(temp) < 0)
			goto out;
		if (installrt(rt, name, temp, dt) < 0)
			goto out;
		rmrf(fin);
		if (rename(temp, fin) < 0) {
			seterr("rename %s: %s", fin, strerror(errno));
			goto out;
		}
		rc = 0;
		goto out;
	}
	if (!*errstr)
		seterr("no Java %d runtime for %s", major, ro);
out:
	if (rc < 0) {
		if (temp)
			rmrf(temp);
		free(path);
		path = NULL;
	}
	free(fin);
	free(temp);
	jfree(root);
	return path;
}
