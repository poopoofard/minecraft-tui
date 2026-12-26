/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "util.h"
#include "json.h"
#include "net.h"
#include "inst.h"
#include "meta.h"
#include "java.h"
#include "config.h"

static void
putfile(const char *path, const char *s)
{
	if (writefile(path, s, strlen(s), 0644) < 0)
		die("writefile %s: %s", path, errstr);
}

static void
cache(const char *uid, const char *ver, const char *json)
{
	char *p;

	if (ver)
		p = datapath("meta/%s/%s.json", uid, ver);
	else
		p = datapath("meta/%s/index.json", uid);
	putfile(p, json);
	free(p);
}

static Inst
newinst(const char *name)
{
	Inst in;

	memset(&in, 0, sizeof in);
	in.dir = datapath("inst-%s", name);
	in.gamedir = strfmt("%s/minecraft", in.dir);
	return in;
}

static void
freeinst(Inst *in)
{
	free(in->dir);
	free(in->gamedir);
	in->dir = NULL;
	in->gamedir = NULL;
}

static void
putpack(const Inst *in, const char *json)
{
	char *p = strfmt("%s/mmc-pack.json", in->dir);

	putfile(p, json);
	free(p);
}

static int
strvindex(const Strv *sv, const char *s)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (!strcmp(sv->v[i], s))
			return (int)i;
	return -1;
}

static int
strvcountsuffix(const Strv *sv, const char *suf)
{
	size_t i, n = strlen(suf);
	int c = 0;

	for (i = 0; i < sv->n; i++)
		if (strlen(sv->v[i]) >= n &&
		    !strcmp(sv->v[i] + strlen(sv->v[i]) - n, suf))
			c++;
	return c;
}

static Dl *
dlsfind(const Dls *d, const char *path)
{
	size_t i;

	for (i = 0; i < d->n; i++)
		if (!strcmp(d->v[i].path, path))
			return &d->v[i];
	return NULL;
}

static Dl *
dlsurl(const Dls *d, const char *url)
{
	size_t i;

	for (i = 0; i < d->n; i++)
		if (d->v[i].url && !strcmp(d->v[i].url, url))
			return &d->v[i];
	return NULL;
}

static void
assertlib(const Profile *p, const char *rel)
{
	char *path = datapath("libraries/%s", rel);

	assert(strvhas(&p->classpath, path));
	free(path);
}

static void
assertnolib(const Profile *p, const char *rel)
{
	char *path = datapath("libraries/%s", rel);

	assert(!strvhas(&p->classpath, path));
	free(path);
}

static void
assertdls(const Profile *p, const char *path)
{
	assert(dlsfind(&p->dls, path) != NULL);
}

static void
test_resolve(void)
{
	Inst in = newinst("main");
	Profile p;

	cache("net.minecraft", "1.20.1-test",
	    "{"
	    "\"uid\":\"net.minecraft\",\"version\":\"1.20.1-test\","
	    "\"type\":\"release\",\"order\":-2,"
	    "\"releaseTime\":\"2023-06-12T13:25:51+00:00\","
	    "\"mainClass\":\"mc.Main\","
	    "\"minecraftArguments\":\"--gameDir ${game_directory}\","
	    "\"assetIndex\":{\"id\":\"5-test\","
	    "\"url\":\"https://example.invalid/5.json\","
	    "\"sha1\":\"0123456789abcdef0123456789abcdef01234567\","
	    "\"size\":123},"
	    "\"mainJar\":{\"name\":\"com.mojang:minecraft:1.20.1-test:client\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/client.jar\","
	    "\"sha1\":\"aaaa\",\"size\":42}}},"
	    "\"logging\":{\"argument\":\"-Dlog4j.configurationFile=${path}\","
	    "\"file\":{\"id\":\"client-test.xml\","
	    "\"url\":\"https://example.invalid/log.xml\","
	    "\"sha1\":\"bbbb\",\"size\":7}},"
	    "\"compatibleJavaMajors\":[17],"
	    "\"compatibleJavaName\":\"java-runtime-test\","
	    "\"+jvmArgs\":[\"-XX:TestOption\"],"
	    "\"+traits\":[\"testTrait\"],"
	    "\"+tweakers\":[\"test.Tweaker\"],"
	    "\"requires\":["
	    "{\"uid\":\"org.lwjgl3\",\"suggests\":\"3.3.1-test\"},"
	    "{\"uid\":\"org.lwjgl\",\"suggests\":\"2.9.4-test\"},"
	    "{\"uid\":\"test.fabric\",\"suggests\":\"1.0\"}],"
	    "\"libraries\":["
	    "{\"name\":\"test.lib:dedup:1.9\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/d9.jar\",\"sha1\":\"s9\",\"size\":9}}},"
	    "{\"name\":\"test.lib:other:1.0\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/o.jar\",\"sha1\":\"so\",\"size\":10}}},"
	    "{\"name\":\"test.lib:dedup:1.10\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/d10.jar\",\"sha1\":\"s10\",\"size\":10}}},"
	    "{\"name\":\"test.lib:classboth:1.0:x\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/cx.jar\",\"sha1\":\"cx\",\"size\":1}}},"
	    "{\"name\":\"test.lib:classboth:1.0:y\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/cy.jar\",\"sha1\":\"cy\",\"size\":1}}},"
	    "{\"name\":\"test.rules:ok:1.0\",\"rules\":[{\"action\":\"allow\"},{\"action\":\"disallow\",\"os\":{\"name\":\"osx\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/r1.jar\",\"sha1\":\"r1\",\"size\":1}}},"
	    "{\"name\":\"test.rules:lastallow:1.0\",\"rules\":[{\"action\":\"disallow\",\"os\":{\"name\":\"linux\"}},{\"action\":\"allow\",\"os\":{\"name\":\"linux\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/r2.jar\",\"sha1\":\"r2\",\"size\":1}}},"
	    "{\"name\":\"test.rules:defaultdeny:1.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"osx\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/r3.jar\",\"sha1\":\"r3\",\"size\":1}}},"
	    "{\"name\":\"test.rules:lastdeny:1.0\",\"rules\":[{\"action\":\"allow\"},{\"action\":\"disallow\",\"os\":{\"name\":\"linux\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/r4.jar\",\"sha1\":\"r4\",\"size\":1}}},"
	    "{\"name\":\"test.rules:arm64:1.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux-arm64\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/r5.jar\",\"sha1\":\"r5\",\"size\":1}}},"
	    "{\"name\":\"test.rules:x8664:1.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux-x86_64\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/r6.jar\",\"sha1\":\"r6\",\"size\":1}}},"
	    "{\"name\":\"test.rules:duprule:1.0\",\"rules\":[{\"action\":\"allow\"}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/rd1.jar\",\"sha1\":\"rd1\",\"size\":1}}},"
	    "{\"name\":\"test.rules:duprule:2.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"osx\"}}],\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/rd2.jar\",\"sha1\":\"rd2\",\"size\":1}}},"
	    "{\"name\":\"test.native:plat:1.0\",\"natives\":{\"linux\":\"natives-linux-${arch}\"},"
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/plat.jar\",\"sha1\":\"pa\",\"size\":3},"
	    "\"classifiers\":{\"natives-linux-64\":{\"url\":\"https://example.invalid/plat-natives.jar\",\"sha1\":\"pn\",\"size\":4}}}},"
	    "{\"name\":\"test.pathex:path:1.0\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/pathex.jar\",\"sha1\":\"pe\",\"size\":5,\"path\":\"custom/place/pathex.jar\"}}}"
	    "]}");

	cache("org.lwjgl3", "3.4.0-test",
	    "{\"uid\":\"org.lwjgl3\",\"version\":\"3.4.0-test\",\"order\":-1,"
	    "\"libraries\":[{\"name\":\"test.lwjgl:wrong:3.4.0\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/wrong.jar\",\"sha1\":\"w\",\"size\":1}}}]}");
	cache("org.lwjgl3", "3.3.1-test",
	    "{\"uid\":\"org.lwjgl3\",\"version\":\"3.3.1-test\",\"order\":-1,"
	    "\"libraries\":[{\"name\":\"test.lwjgl:core:3.3.1\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/lwjgl3.jar\",\"sha1\":\"l3\",\"size\":2}}}]}");

	cache("org.lwjgl", "9.9.9-test",
	    "{\"uid\":\"org.lwjgl\",\"version\":\"9.9.9-test\",\"order\":-1,\"volatile\":true,"
	    "\"libraries\":[{\"name\":\"test.lwjgl:wrong2:9.9.9\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/wrong2.jar\",\"sha1\":\"w2\",\"size\":1}}}]}");
	cache("org.lwjgl", "2.9.4-test",
	    "{\"uid\":\"org.lwjgl\",\"version\":\"2.9.4-test\",\"order\":-1,"
	    "\"libraries\":[{\"name\":\"test.lwjgl:lwjgl2:2.9.4\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/lwjgl2.jar\",\"sha1\":\"l2\",\"size\":3}}}]}");

	cache("test.fabric", "1.0",
	    "{\"uid\":\"test.fabric\",\"version\":\"1.0\",\"order\":4,"
	    "\"requires\":["
	    "{\"uid\":\"test.eq\",\"equals\":\"2.0\",\"suggests\":\"9.9\"},"
	    "{\"uid\":\"test.sug\",\"suggests\":\"3.0\"},"
	    "{\"uid\":\"net.fabricmc.intermediary\"},"
	    "{\"uid\":\"test.reco\"}]}");
	cache("test.eq", "2.0",
	    "{\"uid\":\"test.eq\",\"version\":\"2.0\",\"order\":1,"
	    "\"libraries\":[{\"name\":\"test.eq:lib:2.0\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/eq2.jar\",\"sha1\":\"e2\",\"size\":1}}}]}");
	cache("test.eq", "9.9",
	    "{\"uid\":\"test.eq\",\"version\":\"9.9\",\"order\":1,"
	    "\"libraries\":[{\"name\":\"test.eq:bad:9.9\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/eq9.jar\",\"sha1\":\"e9\",\"size\":1}}}]}");
	cache("test.sug", "3.0",
	    "{\"uid\":\"test.sug\",\"version\":\"3.0\",\"order\":2,"
	    "\"libraries\":[{\"name\":\"test.sug:lib:3.0\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/sug.jar\",\"sha1\":\"sg\",\"size\":1}}}]}");
	cache("net.fabricmc.intermediary", "1.20.1-test",
	    "{\"uid\":\"net.fabricmc.intermediary\",\"version\":\"1.20.1-test\","
	    "\"order\":11,\"volatile\":true,"
	    "\"libraries\":[{\"name\":\"net.fabricmc:intermediary:1.20.1-test\","
	    "\"url\":\"https://maven.example.invalid/\"}],"
	    "\"requires\":[{\"uid\":\"net.minecraft\",\"equals\":\"1.20.1-test\"}]}");
	cache("test.reco", NULL,
	    "{\"versions\":["
	    "{\"version\":\"9.0\",\"recommended\":false,\"type\":\"release\"},"
	    "{\"version\":\"2.5\",\"recommended\":true,\"type\":\"release\","
	    "\"releaseTime\":\"2021-01-02T03:04:05+00:00\"}]}");
	cache("test.reco", "2.5",
	    "{\"uid\":\"test.reco\",\"version\":\"2.5\",\"order\":6,"
	    "\"libraries\":[{\"name\":\"test.reco:lib:2.5\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/reco25.jar\",\"sha1\":\"r25\",\"size\":1}}}]}");
	cache("test.reco", "9.0",
	    "{\"uid\":\"test.reco\",\"version\":\"9.0\",\"order\":6,"
	    "\"libraries\":[{\"name\":\"test.reco:bad:9.0\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/reco90.jar\",\"sha1\":\"r90\",\"size\":1}}}]}");

	cache("test.mod", "1.0",
	    "{\"uid\":\"test.mod\",\"version\":\"1.0\",\"order\":5,"
	    "\"mainClass\":\"test.mod.Main\","
	    "\"+jvmArgs\":[\"-Dmod=1\"],"
	    "\"+traits\":[\"modTrait\"],"
	    "\"libraries\":["
	    "{\"name\":\"test.lib:dedup:1.2\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/d12.jar\",\"sha1\":\"d12\",\"size\":1}}},"
	    "{\"name\":\"test.local:loc:1.0\",\"MMC-hint\":\"local\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/ignored.jar\",\"sha1\":\"ig\",\"size\":1}}},"
	    "{\"name\":\"test.abs:abs:1.0\",\"MMC-absoluteUrl\":\"https://example.invalid/absolute.jar\"}],"
	    "\"mavenFiles\":["
	    "{\"name\":\"net.example:forge:1.0:installer\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/forge-installer.jar\",\"sha1\":\"fi\",\"size\":100}}},"
	    "{\"name\":\"net.example:forge:1.0:universal\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/forge-univ.jar\",\"sha1\":\"fu\",\"size\":200}}}],"
	    "\"jarMods\":[{\"name\":\"test.jarmod:mod:1.0\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/jarmod.jar\",\"sha1\":\"jm\",\"size\":50}}}],"
	    "\"+agents\":["
	    "{\"name\":\"test.agent:agent:1.0\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/agent.jar\",\"sha1\":\"ag\",\"size\":20}},"
	    "\"argument\":\"foo=bar\"},"
	    "{\"library\":{\"name\":\"test.agent2:agent:2.0\",\"url\":\"https://repo.example.invalid/\"},"
	    "\"argument\":\"\"}]}");

	{
		char *pp = strfmt("%s/patches/test.patch.json", in.dir);

		putfile(pp,
		    "{\"uid\":\"test.patch\",\"version\":\"9.9\",\"order\":6,"
		    "\"+traits\":[\"patched\"],"
		    "\"libraries\":[{\"name\":\"test.patch:lib:9.9\","
		    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/patch.jar\",\"sha1\":\"p\",\"size\":1}}}]}");
		free(pp);
	}

	putpack(&in,
	    "{\"formatVersion\":1,\"components\":["
	    "{\"uid\":\"net.minecraft\",\"version\":\"1.20.1-test\"},"
	    "{\"uid\":\"org.lwjgl3\",\"version\":\"3.4.0-test\",\"dependencyOnly\":true},"
	    "{\"uid\":\"org.lwjgl\",\"version\":\"9.9.9-test\"},"
	    "{\"uid\":\"test.mod\",\"version\":\"1.0\"},"
	    "{\"uid\":\"test.patch\",\"version\":\"9.9\"}]}");

	assert(metaresolve(&p, &in) == 0);

	assert(p.mcver && !strcmp(p.mcver, "1.20.1-test"));
	assert(p.mctype && !strcmp(p.mctype, "release"));
	assert(p.mainclass && !strcmp(p.mainclass, "test.mod.Main"));
	assert(p.mcargs && !strcmp(p.mcargs, "--gameDir ${game_directory}"));
	assert(p.assetid && !strcmp(p.assetid, "5-test"));
	assert(p.asseturl && !strcmp(p.asseturl, "https://example.invalid/5.json"));
	assert(p.assetsha1 &&
	       !strcmp(p.assetsha1, "0123456789abcdef0123456789abcdef01234567"));
	assert(p.assetsize == 123);
	assert(p.javamajors[0] == 17 && p.javamajors[1] == 0);
	assert(p.javaname && !strcmp(p.javaname, "java-runtime-test"));
	assert(strvhas(&p.traits, "testTrait"));
	assert(strvhas(&p.traits, "modTrait"));
	assert(strvhas(&p.traits, "patched"));
	assert(strvhas(&p.tweakers, "test.Tweaker"));
	assert(strvhas(&p.jvmargs, "-XX:TestOption"));
	assert(strvhas(&p.jvmargs, "-Dmod=1"));

	/* numeric aware dedup, first position, and classifiers */
	assertlib(&p, "test/lib/dedup/1.10/dedup-1.10.jar");
	assertnolib(&p, "test/lib/dedup/1.9/dedup-1.9.jar");
	assertnolib(&p, "test/lib/dedup/1.2/dedup-1.2.jar");
	{
		char *d10 = datapath("libraries/test/lib/dedup/1.10/dedup-1.10.jar");
		char *oth = datapath("libraries/test/lib/other/1.0/other-1.0.jar");

		assert(strvindex(&p.classpath, d10) < strvindex(&p.classpath, oth));
		free(d10);
		free(oth);
	}
	assertlib(&p, "test/lib/other/1.0/other-1.0.jar");
	assertlib(&p, "test/lib/classboth/1.0/classboth-1.0-x.jar");
	assertlib(&p, "test/lib/classboth/1.0/classboth-1.0-y.jar");
	assertlib(&p, "test/rules/ok/1.0/ok-1.0.jar");
	assertlib(&p, "test/rules/lastallow/1.0/lastallow-1.0.jar");
	assertnolib(&p, "test/rules/defaultdeny/1.0/defaultdeny-1.0.jar");
	assertnolib(&p, "test/rules/lastdeny/1.0/lastdeny-1.0.jar");
#if defined(__x86_64__) || defined(__amd64__)
	assertlib(&p, "test/rules/x8664/1.0/x8664-1.0.jar");
	assertnolib(&p, "test/rules/arm64/1.0/arm64-1.0.jar");
#elif defined(__aarch64__) || defined(__arm64__)
	assertlib(&p, "test/rules/arm64/1.0/arm64-1.0.jar");
	assertnolib(&p, "test/rules/x8664/1.0/x8664-1.0.jar");
#endif
	assertlib(&p, "test/rules/duprule/1.0/duprule-1.0.jar");
	assertnolib(&p, "test/rules/duprule/2.0/duprule-2.0.jar");
	assertlib(&p, "test/native/plat/1.0/plat-1.0.jar");
	{
		char *xp = datapath("libraries/custom/place/pathex.jar");
		assert(strvhas(&p.classpath, xp));
		free(xp);
	}

	/* natives */
	{
		char *np = datapath(
		    "libraries/test/native/plat/1.0/plat-1.0-natives-linux-64.jar");
		assert(strvhas(&p.natives, np));
		assert(dlsurl(&p.dls, "https://example.invalid/plat-natives.jar"));
		free(np);
	}

	/* dependency resolution */
	assertlib(&p, "test/lwjgl/core/3.3.1/core-3.3.1.jar");
	assertnolib(&p, "test/lwjgl/wrong/3.4.0/wrong-3.4.0.jar");
	assertlib(&p, "test/lwjgl/lwjgl2/2.9.4/lwjgl2-2.9.4.jar");
	assertnolib(&p, "test/lwjgl/wrong2/9.9.9/wrong2-9.9.9.jar");
	assertlib(&p, "test/eq/lib/2.0/lib-2.0.jar");
	assertnolib(&p, "test/eq/bad/9.9/bad-9.9.jar");
	assertlib(&p, "test/sug/lib/3.0/lib-3.0.jar");
	assertlib(&p, "net/fabricmc/intermediary/1.20.1-test/intermediary-1.20.1-test.jar");
	assertlib(&p, "test/reco/lib/2.5/lib-2.5.jar");
	assertnolib(&p, "test/reco/bad/9.0/bad-9.0.jar");
	assertlib(&p, "test/patch/lib/9.9/lib-9.9.jar");
	{
		char *ip = datapath(
		    "libraries/net/fabricmc/intermediary/1.20.1-test/intermediary-1.20.1-test.jar");
		Dl *d = dlsfind(&p.dls, ip);
		assert(d && d->url && !strcmp(d->url,
		    "https://maven.example.invalid/net/fabricmc/intermediary/1.20.1-test/intermediary-1.20.1-test.jar"));
		free(ip);
	}

	/* local, absolute url, maven fallback */
	{
		char *lp = strfmt("%s/libraries/loc-1.0.jar", in.dir);
		char *ap = datapath("libraries/test/abs/abs/1.0/abs-1.0.jar");
		Dl *d;

		assert(strvhas(&p.classpath, lp));
		assert(dlsfind(&p.dls, lp) == NULL);
		assert(strvhas(&p.classpath, ap));
		d = dlsfind(&p.dls, ap);
		assert(d && d->url && !strcmp(d->url, "https://example.invalid/absolute.jar"));
		free(lp);
		free(ap);
	}

	/* main jar, logging, assets in dls */
	{
		char *mp = datapath(
		    "libraries/com/mojang/minecraft/1.20.1-test/minecraft-1.20.1-test-client.jar");
		char *ap = datapath("assets/indexes/5-test.json");

		assert(p.mainjar && !strcmp(p.mainjar, mp));
		assert(!strvhas(&p.classpath, mp));
		assertdls(&p, mp);
		assertdls(&p, ap);
		free(mp);
		free(ap);
	}

	/* mavenFiles, jarMods, agents */
	{
		char *ip = datapath(
		    "libraries/net/example/forge/1.0/forge-1.0-installer.jar");
		char *up = datapath(
		    "libraries/net/example/forge/1.0/forge-1.0-universal.jar");
		char *jp = datapath(
		    "libraries/test/jarmod/mod/1.0/mod-1.0.jar");
		char *ag = datapath(
		    "libraries/test/agent/agent/1.0/agent-1.0.jar");
		char *ag2 = datapath(
		    "libraries/test/agent2/agent/2.0/agent-2.0.jar");
		char *ex;

		assert(p.forgeinstaller && !strcmp(p.forgeinstaller, ip));
		assert(dlsfind(&p.dls, ip) && dlsfind(&p.dls, up));
		assert(!strvhas(&p.classpath, ip));
		assert(!strvhas(&p.classpath, up));
		assert(strvhas(&p.jarmods, jp));
		assertdls(&p, jp);
		ex = strfmt("-javaagent:%s=foo=bar", ag);
		assert(strvhas(&p.jvmargs, ex));
		free(ex);
		ex = strfmt("-javaagent:%s", ag2);
		assert(strvhas(&p.jvmargs, ex));
		free(ex);
		assertdls(&p, ag);
		assertdls(&p, ag2);
		free(ip);
		free(up);
		free(jp);
		free(ag);
		free(ag2);
	}

	/* metaassets and metavirtual */
	{
		char *idx = datapath("assets/indexes/5-test.json");
		char *hash = "0123456789abcdef0123456789abcdef01234567";
		char *obj = datapath("assets/objects/01/%s", hash);
		char *rel = strfmt("01/%s", hash);
		char *url = strfmt("%s/%s", resourceurl, rel);
		Dls d = { NULL, 0 };
		char *vdir = NULL, *vpath;
		char data[8];
		size_t len = 0;
		char *buf;

		putfile(idx,
		    "{\"virtual\":true,\"objects\":{\"sounds/a.ogg\":"
		    "{\"hash\":\"0123456789abcdef0123456789abcdef01234567\",\"size\":3}}}");
		putfile(obj, "abc");
		assert(metaassets(&d, &p) == 0);
		assert(d.n == 1);
		assert(!strcmp(d.v[0].path, obj));
		assert(!strcmp(d.v[0].url, url));
		assert(!strcmp(d.v[0].sha1, hash));
		assert(d.v[0].size == 3);
		assert(metavirtual(&p, &in, &vdir) == 0);
		assert(vdir);
		vpath = strfmt("%s/sounds/a.ogg", vdir);
		buf = readfile(vpath, &len);
		assert(buf && len == 3 && !memcmp(buf, "abc", 3));
		free(buf);
		free(vpath);
		free(vdir);
		dlfree(&d);
		free(idx);
		free(obj);
		free(rel);
		free(url);
	}
	{
		Profile q;
		char *dir = NULL, *pth, *idx, *obj, *buf, *exp;
		size_t len;
		Inst in2 = newinst("map");

		memset(&q, 0, sizeof q);
		q.assetid = xstrdup("assets-map");
		idx = datapath("assets/indexes/assets-map.json");
		obj = datapath("assets/objects/aa/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
		putfile(idx,
		    "{\"map_to_resources\":true,\"objects\":{\"x/y.txt\":"
		    "{\"hash\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"size\":3}}}");
		putfile(obj, "xyz");
		assert(metavirtual(&q, &in2, &dir) == 0);
		pth = strfmt("%s/resources/x/y.txt", in2.gamedir);
		exp = strfmt("%s/resources", in2.gamedir);
		assert(dir && !strcmp(dir, exp));
		free(exp);
		buf = readfile(pth, &len);
		assert(buf && len == 3 && !memcmp(buf, "xyz", 3));
		free(buf);
		free(pth);
		free(dir);
		free(idx);
		free(obj);
		profilefree(&q);
		freeinst(&in2);
	}
	{
		Profile q;
		char *dir = NULL, *idx, *exp;

		memset(&q, 0, sizeof q);
		q.assetid = xstrdup("assets-normal");
		idx = datapath("assets/indexes/assets-normal.json");
		putfile(idx, "{\"objects\":{}}");
		assert(metavirtual(&q, &in, &dir) == 0);
		exp = datapath("assets");
		assert(dir && !strcmp(dir, exp));
		free(exp);
		free(dir);
		free(idx);
		profilefree(&q);
	}

	profilefree(&p);
	freeinst(&in);
}

static void
test_legacy(void)
{
	Inst in = newinst("legacy");
	Profile p;
	char *path, *exp;

	cache("net.minecraft", "1.5.2-test",
	    "{\"uid\":\"net.minecraft\",\"version\":\"1.5.2-test\","
	    "\"type\":\"release\",\"order\":-2,"
	    "\"minecraftArguments\":\"${auth_player_name} --gameDir ${game_directory}\","
	    "\"+traits\":[\"legacyLaunch\",\"texturepacks\"],"
	    "\"assetIndex\":{\"id\":\"pre-1.6-test\","
	    "\"url\":\"https://example.invalid/pre.json\","
	    "\"sha1\":\"0000000000000000000000000000000000000000\",\"size\":10},"
	    "\"mainJar\":{\"name\":\"com.mojang:minecraft:1.5.2-test:client\","
	    "\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/oldclient.jar\","
	    "\"sha1\":\"old\",\"size\":100}}},"
	    "\"libraries\":[{\"name\":\"net.sf.jopt-simple:jopt-simple:4.5\","
	    "\"url\":\"https://libraries.example.invalid/\"}],"
	    "\"requires\":[{\"uid\":\"org.lwjgl\",\"suggests\":\"2.9.4-test\"}]}");
	cache("org.lwjgl", "2.9.4-test",
	    "{\"uid\":\"org.lwjgl\",\"version\":\"2.9.4-test\",\"order\":-1,"
	    "\"libraries\":[{\"name\":\"org.lwjgl.lwjgl:lwjgl:2.9.4-test\","
	    "\"url\":\"https://libraries.example.invalid/\"}]}");
	putpack(&in,
	    "{\"formatVersion\":1,\"components\":["
	    "{\"uid\":\"net.minecraft\",\"version\":\"1.5.2-test\"}]}");

	assert(metaresolve(&p, &in) == 0);
	assert(p.mainclass &&
	       !strcmp(p.mainclass, "net.minecraft.launchwrapper.Launch"));
	assert(p.tweakers.n == 0); /* only alphas need a tweaker */
	assertlib(&p, "net/minecraft/launchwrapper/1.5/launchwrapper-1.5.jar");
	assertlib(&p, "org/ow2/asm/asm-all/4.1/asm-all-4.1.jar");
	assertlib(&p, "net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar");
	path = datapath("libraries/net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar");
	assert(strvcountsuffix(&p.classpath, "jopt-simple-4.5.jar") == 1);
	exp = strfmt("https://libraries.example.invalid/net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar");
	assert(dlsurl(&p.dls, exp));
	free(exp);
	exp = strfmt("%s/net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar",
	             liburl);
	assert(!dlsurl(&p.dls, exp));
	free(exp);
	free(path);
	exp = strfmt("%s/net/minecraft/launchwrapper/1.5/launchwrapper-1.5.jar",
	             liburl);
	assert(dlsurl(&p.dls, exp));
	free(exp);
	exp = strfmt("%s/org/ow2/asm/asm-all/4.1/asm-all-4.1.jar", liburl);
	assert(dlsurl(&p.dls, exp));
	free(exp);
	exp = datapath("libraries/com/mojang/minecraft/1.5.2-test/minecraft-1.5.2-test-client.jar");
	assert(p.mainjar && !strcmp(p.mainjar, exp));
	free(exp);
	profilefree(&p);
	freeinst(&in);

	/* legacy trait with a main class must be left alone */
	in = newinst("legacy2");
	cache("net.minecraft", "a1.0.4-test",
	    "{\"uid\":\"net.minecraft\",\"version\":\"a1.0.4-test\","
	    "\"type\":\"old_alpha\",\"order\":-2,"
	    "\"mainClass\":\"com.mojang.minecraft.Minecraft\","
	    "\"minecraftArguments\":\"--tweakClass net.minecraft.launchwrapper.AlphaVanillaTweaker\","
	    "\"+traits\":[\"legacyLaunch\"]}");
	putpack(&in,
	    "{\"formatVersion\":1,\"components\":["
	    "{\"uid\":\"net.minecraft\",\"version\":\"a1.0.4-test\"}]}");
	assert(metaresolve(&p, &in) == 0);
	assert(!strcmp(p.mainclass, "com.mojang.minecraft.Minecraft"));
	assert(p.tweakers.n == 0);
	assert(p.classpath.n == 0);
	profilefree(&p);
	freeinst(&in);
}

static void
test_versions(void)
{
	Vers vs;
	size_t i;

	cache("test.vers", NULL,
	    "{\"versions\":["
	    "{\"version\":\"v-good\",\"type\":\"release\","
	    "\"releaseTime\":\"2020-01-02T03:04:05+00:00\",\"recommended\":true,"
	    "\"requires\":[{\"uid\":\"net.minecraft\",\"equals\":\"1.20.1\"}]},"
	    "{\"version\":\"v-other\",\"type\":\"snapshot\","
	    "\"releaseTime\":\"2021-05-06T00:00:00+00:00\","
	    "\"requires\":[{\"uid\":\"net.minecraft\",\"equals\":\"1.19\"}]},"
	    "{\"version\":\"bad/version\",\"type\":\"release\"},"
	    "{\"version\":\"v-free\",\"type\":\"old_beta\","
	    "\"releaseTime\":\"2010-01-01T00:00:00+00:00\"}]}");

	assert(metaversions(&vs, "test.vers", "1.20.1") == 0);
	assert(vs.n == 2);
	assert(!strcmp(vs.v[0].version, "v-good"));
	assert(!strcmp(vs.v[0].type, "release"));
	assert(!strcmp(vs.v[0].date, "2020-01-02"));
	assert(vs.v[0].recommended == 1);
	assert(!strcmp(vs.v[1].version, "v-free"));
	versfree(&vs);

	assert(metaversions(&vs, "test.vers", "1.19") == 0);
	assert(vs.n == 2);
	assert(!strcmp(vs.v[0].version, "v-other"));
	assert(!strcmp(vs.v[1].version, "v-free"));
	versfree(&vs);

	assert(metaversions(&vs, "test.vers", NULL) == 0);
	assert(vs.n == 3);
	for (i = 0; i < vs.n; i++)
		assert(strcmp(vs.v[i].version, "bad/version") != 0);
	versfree(&vs);
}

static void
freeprobe(Java *j)
{
	free(j->path);
	free(j->version);
	memset(j, 0, sizeof *j);
}

static void
test_java(const char *root)
{
	Java j;
	char *p, *p2, *oldhome, *oldpath, *oldjh;
	char *home, *d17, *d21, *expected, *rp;
	Javas js;
	Profile pr;
	size_t i;
	int found;

	/* release file fast path and symlink resolution */
	d17 = strfmt("%s/jdk17", root);
	p = strfmt("%s/bin", d17);
	mkdirp(p);
	free(p);
	p = strfmt("%s/bin/java", d17);
	putfile(p, "#!/bin/sh\n");
	free(p);
	p = strfmt("%s/release", d17);
	putfile(p, "IMPLEMENTOR=\"Test\"\nJAVA_VERSION=\"17.0.9\"\n");
	free(p);
	p = strfmt("%s/bin/java", d17);
	assert(javaprobe(&j, p) == 0);
	assert(j.major == 17 && !strcmp(j.version, "17.0.9"));
	freeprobe(&j);
	p2 = strfmt("%s/linkjava", root);
	assert(symlink(p, p2) == 0);
	assert(javaprobe(&j, p2) == 0);
	assert(j.major == 17 && !strcmp(j.version, "17.0.9"));
	freeprobe(&j);
	free(p);
	free(p2);
	p = strfmt("%s/bin/missing", d17);
	assert(javaprobe(&j, p) < 0);
	free(p);
	free(d17);

	/* jre inside jdk: release is ../.. from bin */
	p = strfmt("%s/jdk8", root);
	mkdirp(p);
	free(p);
	p = strfmt("%s/jdk8/jre/bin", root);
	mkdirp(p);
	free(p);
	p = strfmt("%s/jdk8/jre/bin/java", root);
	putfile(p, "#!/bin/sh\n");
	free(p);
	p = strfmt("%s/jdk8/release", root);
	putfile(p, "JAVA_VERSION=\"1.8.0_402\"\n");
	free(p);
	p = strfmt("%s/jdk8/jre/bin/java", root);
	assert(javaprobe(&j, p) == 0);
	assert(j.major == 8 && !strcmp(j.version, "1.8.0_402"));
	freeprobe(&j);
	free(p);

	/* fork/exec fallback, no release file */
	p = strfmt("%s/script/bin", root);
	mkdirp(p);
	free(p);
	p = strfmt("%s/script/bin/java", root);
	putfile(p, "#!/bin/sh\nprintf '    java.version = 21.0.5\\n' >&2\n");
	if (chmod(p, 0755) < 0)
		die("chmod %s", p);
	assert(javaprobe(&j, p) == 0);
	assert(j.major == 21 && !strcmp(j.version, "21.0.5"));
	freeprobe(&j);
	free(p);

	/* datadir/java scan and javafind */
	d17 = strfmt("%s/java/testjre17", datadir);
	p = strfmt("%s/bin", d17);
	mkdirp(p);
	free(p);
	p = strfmt("%s/bin/java", d17);
	putfile(p, "#!/bin/sh\n");
	free(p);
	p = strfmt("%s/release", d17);
	putfile(p, "JAVA_VERSION=\"17.0.7\"\n");
	free(p);
	d21 = strfmt("%s/java/testjre21", datadir);
	p = strfmt("%s/bin", d21);
	mkdirp(p);
	free(p);
	p = strfmt("%s/bin/java", d21);
	putfile(p, "#!/bin/sh\n");
	free(p);
	p = strfmt("%s/release", d21);
	putfile(p, "JAVA_VERSION=\"21.0.1\"\n");
	free(p);

	oldhome = getenv("HOME") ? xstrdup(getenv("HOME")) : NULL;
	oldpath = getenv("PATH") ? xstrdup(getenv("PATH")) : NULL;
	oldjh = getenv("JAVA_HOME") ? xstrdup(getenv("JAVA_HOME")) : NULL;
	home = strfmt("%s/fakehome", root);
	mkdirp(home);
	setenv("HOME", home, 1);
	setenv("PATH", "", 1);
	unsetenv("JAVA_HOME");

	memset(&js, 0, sizeof js);
	assert(javalist(&js) == 0);
	expected = strfmt("%s/bin/java", d17);
	rp = realpath(expected, NULL);
	assert(rp);
	found = 0;
	for (i = 0; i < js.n; i++)
		if (!strcmp(js.v[i].path, rp))
			found++;
	assert(found == 1);
	javasfree(&js);
	free(expected);
	free(rp);

	memset(&pr, 0, sizeof pr);
	pr.javamajors[0] = 17;
	p2 = javafind(&pr);
	expected = strfmt("%s/bin/java", d17);
	rp = realpath(expected, NULL);
	assert(rp);
	assert(p2 && !strcmp(p2, rp));
	free(p2);
	free(rp);
	free(expected);

	/* first listed major preferred */
	memset(&pr, 0, sizeof pr);
	pr.javamajors[0] = 21;
	pr.javamajors[1] = 17;
	p2 = javafind(&pr);
	expected = strfmt("%s/bin/java", d21);
	rp = realpath(expected, NULL);
	assert(rp);
	assert(p2 && !strcmp(p2, rp));
	free(p2);
	free(rp);
	free(expected);
	memset(&pr, 0, sizeof pr);
	pr.javamajors[0] = 17;
	pr.javamajors[1] = 21;
	p2 = javafind(&pr);
	expected = strfmt("%s/bin/java", d17);
	rp = realpath(expected, NULL);
	assert(rp);
	assert(p2 && !strcmp(p2, rp));
	free(p2);
	free(rp);
	free(expected);

	/* empty majors: newest (fake majors are 17 and 21 here) */
	memset(&pr, 0, sizeof pr);
	pr.javamajors[0] = 0;
	p2 = javafind(&pr);
	if (p2) {
		/* system java may be newer than 21; just ensure it is a java */
		assert(strstr(p2, "/java") != NULL);
		free(p2);
	}

	if (oldhome) {
		setenv("HOME", oldhome, 1);
		free(oldhome);
	} else {
		unsetenv("HOME");
	}
	if (oldpath) {
		setenv("PATH", oldpath, 1);
		free(oldpath);
	} else {
		unsetenv("PATH");
	}
	if (oldjh) {
		setenv("JAVA_HOME", oldjh, 1);
		free(oldjh);
	} else {
		unsetenv("JAVA_HOME");
	}
	free(home);
	free(d17);
	free(d21);
}

int
main(void)
{
	char tmpl[] = "./tmp/meta-XXXXXX";
	char *root, *absroot;

	if (mkdirp("./tmp") < 0)
		die("mkdirp ./tmp: %s", errstr);
	root = mkdtemp(tmpl);
	if (!root)
		die("mkdtemp:");
	absroot = realpath(root, NULL);
	if (!absroot)
		die("realpath:");
	if (initdirs(absroot) < 0)
		die("initdirs: %s", errstr);

	test_resolve();
	test_legacy();
	test_versions();
	test_java(absroot);

	rmrf(absroot);
	free(absroot);
	free(datadir);
	datadir = NULL;
	return 0;
}
