/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "util.h"
#include "zip.h"
#include "inst.h"
#include "content.h"
#include "modrinth.h"

static const char recidx[] =
	"{\"formatVersion\":1,\"game\":\"minecraft\",\"name\":\"r\","
	"\"dependencies\":{\"minecraft\":\"1.20.1\"},\"files\":["
	"{\"path\":\"mods/a.jar\",\"fileSize\":1,\"hashes\":{\"sha1\":"
	"\"0123456789012345678901234567890123456789\"},\"downloads\":"
	"[\"https://cdn.modrinth.com/data/AABB/versions/CCDD/a.jar\"]},"
	"{\"path\":\"../b.jar\",\"downloads\":[]}]}";

static char *
mkpack(const char *base, const char *tag, const char *index, int overrides)
{
	char *src, *arch, *path;

	src = strfmt("%s/src-%s", base, tag);
	arch = strfmt("%s/%s.mrpack", base, tag);
	assert(rmrf(src) == 0);
	assert(rmrf(arch) == 0);
	assert(mkdirp(src) == 0);
	path = strfmt("%s/modrinth.index.json", src);
	assert(writefile(path, index, strlen(index), 0644) == 0);
	free(path);
	if (overrides) {
		path = strfmt("%s/overrides/config/test.txt", src);
		assert(writefile(path, "override\n", 9, 0644) == 0);
		free(path);
		path = strfmt("%s/client-overrides/options.txt", src);
		assert(writefile(path, "client\n", 7, 0644) == 0);
		free(path);
	}
	assert(zipdir(arch, src, "", NULL) == 0);
	assert(rmrf(src) == 0);
	free(src);
	return arch;
}

static void
checkfile(const char *path, const char *want, size_t wantlen)
{
	char *got;
	size_t len;
	int ok;

	got = readfile(path, &len);
	assert(got);
	ok = len == wantlen && memcmp(got, want, len) == 0;
	free(got);
	assert(ok);
}

static void
checkrecord(const Inst *in, const char *project, const char *file,
	const char *version)
{
	char *path, *body, *tmp;

	path = strfmt("%s/mctui-mods.json", in->dir);
	body = readfile(path, NULL);
	assert(body);
	tmp = strfmt("\"%s\"", project);
	assert(strstr(body, tmp));
	free(tmp);
	tmp = strfmt("\"file\": \"%s\"", file);
	assert(strstr(body, tmp));
	free(tmp);
	tmp = strfmt("\"version\": \"%s\"", version);
	assert(strstr(body, tmp));
	free(tmp);
	free(body);
	free(path);
}

static void
testinstall(const Inst *in)
{
	Mver mv;
	char *p, *d, *plain, *mods;
	const char *sha1 = "0000000000000000000000000000000000000000";

	mods = strfmt("%s/mods", in->gamedir);
	assert(mkdirp(mods) == 0);
	free(mods);
	p = strfmt("%s/mods/sample.jar.disabled", in->gamedir);
	assert(writefile(p, "old", 3, 0644) == 0);
	memset(&mv, 0, sizeof mv);
	mv.id = (char *)"v1";
	mv.projectid = (char *)"proj1";
	mv.name = (char *)"Sample";
	mv.number = (char *)"1";
	mv.type = (char *)"release";
	mv.date = (char *)"2026-01-01";
	mv.url = (char *)"https://cdn.modrinth.com/data/proj1/versions/v1/sample.jar";
	mv.file = (char *)"sample.jar";
	mv.sha1 = (char *)sha1;
	mv.size = 3;
	assert(mrinstall(in, CMODS, &mv) == 0);
	plain = strfmt("%s/mods/sample.jar", in->gamedir);
	assert(!exists(plain));
	assert(exists(p));
	free(plain);
	free(p);
	checkrecord(in, "proj1", "sample.jar", "v1");

	d = strfmt("%s/mods/sample2.jar.disabled", in->gamedir);
	assert(writefile(d, "new", 3, 0644) == 0);
	mv.id = (char *)"v2";
	mv.url = (char *)"https://cdn.modrinth.com/data/proj1/versions/v2/sample2.jar";
	mv.file = (char *)"sample2.jar";
	assert(mrinstall(in, CMODS, &mv) == 0);
	p = strfmt("%s/mods/sample.jar.disabled", in->gamedir);
	assert(!exists(p));
	assert(exists(d));
	free(p);
	free(d);
	checkrecord(in, "proj1", "sample2.jar", "v2");

	/* a new version with the same file name must be fetched, not skipped */
	p = strfmt("%s/mods/replace.jar.disabled", in->gamedir);
	assert(writefile(p, "old", 3, 0644) == 0);
	free(p);
	mv.id = (char *)"r1";
	mv.projectid = (char *)"repl";
	mv.file = (char *)"replace.jar";
	mv.url = (char *)"https://cdn.modrinth.com/data/repl/versions/r1/replace.jar";
	assert(mrinstall(in, CMODS, &mv) == 0);
	checkrecord(in, "repl", "replace.jar", "r1");
	p = strfmt("%s/mods/replace.jar.disabled", in->gamedir);
	assert(rmrf(p) == 0);
	free(p);
	p = strfmt("%s/mods/replace.jar", in->gamedir);
	assert(writefile(p, "old", 3, 0644) == 0);
	mv.id = (char *)"r2";
	mv.url = (char *)"https://127.0.0.1:1/replace.jar";
	assert(mrinstall(in, CMODS, &mv) < 0);
	assert(exists(p));
	free(p);
	checkrecord(in, "repl", "replace.jar", "r1");
}

int
main(void)
{
	static const char valididx[] =
	    "{\"formatVersion\":1,\"game\":\"minecraft\","
	    "\"name\":\"Test Pack\",\"versionId\":\"1.0\","
	    "\"files\":[],"
	    "\"dependencies\":{\"minecraft\":\"1.20.1\","
	    "\"fabric-loader\":\"0.15.11\"}}";
	static const char pathidx[] =
	    "{\"formatVersion\":1,\"game\":\"minecraft\","
	    "\"name\":\"Bad Path\",\"versionId\":\"1\","
	    "\"files\":[{\"path\":\"../escape.txt\","
	    "\"hashes\":{\"sha1\":\"0000000000000000000000000000000000000000\","
	    "\"sha512\":\"\"},"
	    "\"env\":{\"client\":\"required\",\"server\":\"required\"},"
	    "\"downloads\":[\"https://cdn.modrinth.com/data/a/versions/b/x.jar\"],"
	    "\"fileSize\":1}],"
	    "\"dependencies\":{\"minecraft\":\"1.20.1\"}}";
	static const char hostidx[] =
	    "{\"formatVersion\":1,\"game\":\"minecraft\","
	    "\"name\":\"Bad Host\",\"versionId\":\"1\","
	    "\"files\":[{\"path\":\"mods/evil.jar\","
	    "\"hashes\":{\"sha1\":\"0000000000000000000000000000000000000000\","
	    "\"sha512\":\"\"},"
	    "\"env\":{\"client\":\"required\",\"server\":\"required\"},"
	    "\"downloads\":[\"https://evil.example.com/evil.jar\"],"
	    "\"fileSize\":1}],"
	    "\"dependencies\":{\"minecraft\":\"1.20.1\"}}";
	char tpl[] = "tmp/modrinthXXXXXX";
	char *base, *data, *arch, *path;
	const Loader *fabric;
	Insts is;
	size_t len;

	assert(mkdirp("tmp") == 0);
	base = mkdtemp(tpl);
	assert(base);
	data = strfmt("%s/data", base);
	assert(mkdirp(data) == 0);
	assert(initdirs(data) == 0);

	arch = mkpack(base, "path", pathidx, 0);
	assert(mrpackimport(arch, "Bad Path") < 0);
	free(arch);
	memset(&is, 0, sizeof is);
	assert(instlist(&is) == 0);
	len = is.n;
	instsfree(&is);
	assert(len == 0);

	arch = mkpack(base, "host", hostidx, 0);
	assert(mrpackimport(arch, "Bad Host") < 0);
	free(arch);
	memset(&is, 0, sizeof is);
	assert(instlist(&is) == 0);
	len = is.n;
	instsfree(&is);
	assert(len == 0);

	/* the first file gets recorded, the second one is refused */
	arch = mkpack(base, "record", recidx, 0);
	assert(mrpackimport(arch, "Record") < 0);
	free(arch);

	arch = mkpack(base, "valid", valididx, 1);
	assert(mrpackimport(arch, NULL) == 0);
	free(arch);
	memset(&is, 0, sizeof is);
	assert(instlist(&is) == 0);
	assert(is.n == 1);
	assert(strcmp(is.v[0].name, "Test Pack") == 0);
	assert(is.v[0].mcver && strcmp(is.v[0].mcver, "1.20.1") == 0);
	fabric = loaderbyslug("fabric");
	assert(fabric);
	assert(is.v[0].loader && strcmp(is.v[0].loader, fabric->uid) == 0);
	assert(is.v[0].loaderver && strcmp(is.v[0].loaderver, "0.15.11") == 0);
	path = strfmt("%s/config/test.txt", is.v[0].gamedir);
	checkfile(path, "override\n", 9);
	free(path);
	path = strfmt("%s/options.txt", is.v[0].gamedir);
	checkfile(path, "client\n", 7);
	free(path);
	testinstall(&is.v[0]);
	instsfree(&is);

	assert(rmrf(base) == 0);
	free(data);
	return 0;
}
