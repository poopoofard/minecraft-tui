/* See LICENSE file for copyright and license details. */
#include <glob.h>
#include <libgen.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#include "mctui.h"
#include "config.h"

Java
javaprobe(const char *path)
{
	char *real = abspath(path), *home, *s, *p;
	struct stat st;
	Java j = { .path = path };

	if (stat(real, &st) < 0 || !S_ISREG(st.st_mode))
		return j;
	home = dirname(dirname(real));
	/* starting java takes long, so look into the file most come with first */
	if (!(s = readfile(strfmt("%s/release", home), NULL)) && !(s = readfile(strfmt("%s/../release", home), NULL)))
		s = NULL;
	if (s && (p = strstr(s, "JAVA_VERSION=\""))) {
		p = strchr(p, '"') + 1;
		if (*p != '"')
			j.version = substrdup(p, strcspn(p, "\""));
	}
	if (!j.version) {
		run((char *[]){ (char *)path, "-version", NULL }, &s);
		if (s && (p = strstr(s, "version \""))) {
			p = strchr(p, '"') + 1;
			if (*p != '"')
				j.version = substrdup(p, strcspn(p, "\""));
		}
	}
	if (j.version)
		j.major = atoi(j.version + (strncmp(j.version, "1.", 2) ? 0 : 2));
	return j;
}

void
javalist(Javas *js)
{
	static const char *const dirs[] = {
#ifdef __FreeBSD__
		"/usr/local/openjdk*",
#endif
		"/usr/lib/jvm/*", "/usr/jdk/instances/*", "%s/.jdks/*", "%s/.sdkman/candidates/java/*"
	};
	const char *home = getenv("HOME"), *path = getenv("PATH"), *dir, *real;
	char *s = xstrdup(path ? path : "");
	Strv cand = { 0 }, seen = { 0 };
	glob_t g = { 0 };
	Java j;
	size_t i;

	glob(datapath("java/*/bin/java"), 0, NULL, &g);
	for (i = 0; i < LEN(dirs); i++) {
		if ((!home || !*home) && strstr(dirs[i], "%s"))
			continue;
		dir = strfmt(dirs[i], home ? home : "");
		glob(strfmt("%s/bin/java", dir), GLOB_APPEND, NULL, &g);
		glob(strfmt("%s/jre/bin/java", dir), GLOB_APPEND, NULL, &g);
	}
	for (i = 0; i < g.gl_pathc; i++)
		strvpush(&cand, xstrdup(g.gl_pathv[i]));
	globfree(&g);
	if ((dir = getenv("JAVA_HOME")) && *dir)
		strvpush(&cand, strfmt("%s/bin/java", dir));
	if (path)
		while ((dir = strtoken(&s, ":")))
			strvpush(&cand, strfmt("%s/java", *dir ? dir : "."));
	for (i = 0; i < cand.n; i++) {
		if (access(cand.v[i], X_OK) < 0 || strvhas(&seen, real = abspath(cand.v[i])))
			continue;
		strvpush(&seen, real);
		if ((j = javaprobe(cand.v[i])).version)
			PUSH(js, j);
	}
}

Java
javafind(const Json *majors)
{
	const Json *m;
	Javas js = { 0 };
	Vers vs = { 0 };
	size_t i;

	javalist(&js);
	jforeach(m, majors)
		for (i = 0; i < js.n; i++)
			if (js.v[i].major == atoi(m->str))
				return js.v[i];
	if (!majors && js.n)
		return js.v[0];
	if (autojava)
		metaversions(&vs, "net.adoptium.java", NULL);
	jforeach(m, majors)
		for (i = 0; i < vs.n; i++)
			if (!strcmp(vs.v[i].version, strfmt("java%s", m->str)))
				return javaprobe(javainstall(atoi(m->str)));
	err("Java %s is not installed", majors && majors->child ? majors->child->str : "");
}

static void
unzipjava(void *a)
{
	char *const *v = a;

	unzip(v[0], v[1], "", NULL, 1);
}

char *
javainstall(int major)
{
	const Json *rt;
	const char *os;
	char *tmp = datapath("java/.new"), *file = datapath("java/.download"), *dir, *old;
	char *uv[2] = { file, tmp }, errbuf[sizeof errstr];
	struct stat st;
	struct utsname u;
	Dls d = { 0 };

	uname(&u);
	os = strcmp(u.sysname, "Linux") ? "" : !strcmp(u.machine, "x86_64") ? "linux-x64" :
	     !strcmp(u.machine, "aarch64") ? "linux-arm64" : !strcmp(u.machine, "riscv64") ? "linux-riscv64" :
	     !strncmp(u.machine, "arm", 3) ? "linux-arm32" : "";
	jforeach(rt, jget(fetch(strfmt("%s/net.adoptium.java/java%d.json", metaurl, major),
	                        datapath("meta/net.adoptium.java/java%d.json", major), 86400), "runtimes"))
		if (streq(jstr(rt, "runtimeOS"), os) && jstr(rt, "url") && safename(jstr(rt, "name")))
			break;
	if (!rt)
		err("no Java %d runtime for %s %s, install one yourself", major, u.sysname, u.machine);
	dir = datapath("java/%s", jstr(rt, "name"));
	rmrf(tmp);
	unlink(file);
	dladd(&d, jstr(rt, "url"), file, jstr(jget(rt, "checksum"), "hash"), 0, 0);
	dlrun(&d, "java");
	if (try(unzipjava, uv) < 0) {
		strcpy(errbuf, errstr);
		rmrf(tmp);
		unlink(file);
		err("%s", errbuf);
	}
	unlink(file);
	if (stat(strfmt("%s/bin/java", tmp), &st) < 0 || !S_ISREG(st.st_mode)) {
		rmrf(tmp);
		err("Java %d runtime has no bin/java", major);
	}
	old = datapath("java/.old");
	if (exists(old))
		rmrf(old);
	if (exists(dir) && rename(dir, old) < 0)
		syserr(dir);
	if (rename(tmp, dir) < 0) {
		int e = errno;

		if (exists(old))
			rename(old, dir);
		rmrf(tmp);
		errno = e;
		syserr(dir);
	}
	if (exists(old))
		rmrf(old);
	return strfmt("%s/bin/java", dir);
}
