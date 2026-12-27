/* See LICENSE file for copyright and license details. */
#include "test.h"
#include "../config.h"
static const Inst *tin, *tai, *badi;
static Profile *tp, badp;
static const Profile *ap;
static Vers *tv;
static const char *tu, *tm;
static char *ares, *tdir;
static void cleanup(void) { if (tdir) rmrf(tdir); }
static void dores(void *a) { (void)a; metaresolve(tp, tin); }
static void doverm(void *a) { (void)a; metaversions(tv, tu, tm); }
static void doass(void *a) { (void)a; ares = metaassets(ap, tai); }
static void dobad(void *a) { (void)a; metaresolve(&badp, badi); }
static int resolve(Profile *p, const Inst *in) { tp = p; tin = in; return try(dores, NULL); }
static int vers(Vers *v, const char *uid, const char *mc) { tv = v; tu = uid; tm = mc; return try(doverm, NULL); }
static int assets(const Profile *p, const Inst *in, char **out) { ap = p; tai = in; if (try(doass, NULL) < 0) return -1; *out = ares; return 0; }
static void
putf(const char *path, const char *s)
{
	writefile(path, s, strlen(s), 0644);
}
static void
cache(const char *uid, const char *ver, const char *json)
{
	putf(ver ? datapath("meta/%s/%s.json", uid, ver) : datapath("meta/%s/index.json", uid), json);
}
static Inst
newinst(const char *name)
{
	Inst in = { .id = name, .name = name, .dir = datapath("inst-%s", name) };
	in.gamedir = strfmt("%s/minecraft", in.dir);
	return in;
}
static Dl *
dlfind(const Dls *d, const char *path)
{
	size_t i = 0;
	while (i < d->n && strcmp(d->v[i].path, path))
		i++;
	return i < d->n ? &d->v[i] : NULL;
}
static int
haslib(const Profile *p, const char *rel, const char *url)
{
	char *path = datapath("libraries/%s", rel);
	Dl *d = dlfind(&p->dls, path);
	return url ? strvhas(&p->classpath, path) && d && !strcmp(d->url, url)
	           : strvhas(&p->classpath, path);
}
static void
main_test(void)
{
	Profile p;
	Inst in = newinst("main");
	char *s, *hash = "0123456789abcdef0123456789abcdef01234567", *virt, *buf, *obj;
	Dl *ai;
	size_t len;
	cache("net.minecraft", "1.20.1-test", "{\"type\":\"release\",\"order\":-2,\"mainClass\":\"mc.Main\","
	"\"minecraftArguments\":\"--gameDir ${game_directory}\",\"assetIndex\":{\"id\":\"5-test\",\"url\":"
	"\"https://x.invalid/5.json\",\"sha1\":\"0123456789abcdef0123456789abcdef01234567\",\"size\":123},"
	"\"mainJar\":{\"name\":\"com.mojang:minecraft:1.20.1-test:client\",\"downloads\":{\"artifact\":{\"u"
	"rl\":\"cu\"}}},\"compatibleJavaMajors\":[17],\"compatibleJavaName\":\"jrt\",\"+jvmArgs\":[\"-XX:T"
	"\"],\"+traits\":[\"tT\"],\"+tweakers\":[\"t.Tw\"],\"requires\":[{\"uid\":\"org.lwjgl3\",\"suggests"
	"\":\"3.3.1\"},{\"uid\":\"org.lwjgl\",\"suggests\":\"2.9.4\"},{\"uid\":\"test.fabric\",\"suggests\""
	":\"1\"}],\"libraries\":[{\"name\":\"t:d:1.9\",\"downloads\":{\"artifact\":{\"url\":\"u9\"}}},{\"na"
	"me\":\"t:o:1.0\",\"downloads\":{\"artifact\":{\"url\":\"uo\"}}},{\"name\":\"t:d:1.10\",\"downloads\""
	":{\"artifact\":{\"url\":\"u10\"}}},{\"name\":\"t:b:1.0:x\",\"downloads\":{\"artifact\":{\"url\":"
	"\"ux\"}}},{\"name\":\"t:b:1.0:y\",\"downloads\":{\"artifact\":{\"url\":\"uy\"}}},{\"name\":\"r:ok:"
	"1.0\",\"rules\":[{\"action\":\"allow\"},{\"action\":\"disallow\",\"os\":{\"name\":\"osx\"}}],"
	"\"downloads\":"
	"{\"artifact\":{\"url\":\"u\"}}},{\"name\":\"r:dd:1.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\""
	"name\":\"osx\"}}],\"downloads\":{\"artifact\":{\"url\":\"u\"}}},{\"name\":\"r:ld:1.0\",\"rules\":["
	"{\"action\":\"allow\"},{\"action\":\"disallow\",\"os\":{\"name\":\"linux\"}}],\"downloads\":{\"art"
	"ifact\":{\"url\":\"u\"}}},{\"name\":\"r:arm:1.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\"name"
	"\":\"linux-arm64\"}}],\"downloads\":{\"artifact\":{\"url\":\"u\"}}},{\"name\":\"r:x:1.0\",\"rules"
	"\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux-x86_64\"}}],\"downloads\":{\"artifact\":{\"url"
	"\":\"u\"}}},{\"name\":\"r:dr:1.0\",\"rules\":[{\"action\":\"allow\"}],\"downloads\":{\"artifact\":"
	"{\"url\":\"u\"}}},{\"name\":\"r:dr:2.0\",\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"osx\""
	"}}],\"downloads\":{\"artifact\":{\"url\":\"u2\"}}},{\"name\":\"n:np:1.0\",\"natives\":{\"linux\":"
	"\"natives-linux-${arch}\",\"solaris-x86_64\":\"natives-solaris-${arch}\"},\"downloads\":{\"artifact\":"
	"{\"url\":\"un\"},\"classifiers\":{\"natives-linux-64\":{\"url\":\"un2\"},\"natives-solaris-64\":"
	"{\"url\":\"un3\"}}}},{\"name\":\"p:px:1.0\",\"downloads\":{\"artifact\":{\"url\":\"up"
	"\",\"path\":\"custom/place/px.jar\"}}}]}");
	cache("org.lwjgl3", "3.4.0", "{\"order\":-1,\"libraries\":[{\"name\":\"e:wrong:3.4.0\",\"downloads\""
	":{\"artifact\":{\"url\":\"w\"}}}]}");
	cache("org.lwjgl3", "3.3.1", "{\"order\":-1,\"libraries\":[{\"name\":\"e:core:3.3.1\",\"downloads\":"
	"{\"artifact\":{\"url\":\"u3\"}}}]}");
	cache("org.lwjgl", "9.9.9", "{\"order\":-1,\"volatile\":true,\"libraries\":[{\"name\":\"e:w2:9.9.9\""
	",\"downloads\":{\"artifact\":{\"url\":\"w2\"}}}]}");
	cache("org.lwjgl", "2.9.4", "{\"order\":-1,\"libraries\":[{\"name\":\"e:l2:2.9.4\",\"downloads\":{\""
	"artifact\":{\"url\":\"u2\"}}}]}");
	cache("test.fabric", "1", "{\"order\":4,\"requires\":[{\"uid\":\"test.eq\",\"equals\":\"2.0\",\"sugg"
	"ests\":\"9.9\"},{\"uid\":\"net.fabricmc.intermediary\""
	"},{\"uid\":\"test.reco\"}]}");
	cache("test.eq", "2.0", "{\"order\":1,\"libraries\":[{\"name\":\"e:eq:2.0\",\"downloads\":{\"artifac"
	"t\":{\"url\":\"ue\"}}}]}");
	cache("test.eq", "9.9", "{\"order\":1,\"libraries\":[{\"name\":\"e:eqb:9.9\",\"downloads\":{\"artifa"
	"ct\":{\"url\":\"ueb\"}}}]}");
	cache("net.fabricmc.intermediary", "1.20.1-test", "{\"order\":11,\"volatile\":true,\"libraries\":[{"
	"\"name\":\"net.fabricmc:intermediary:1.20.1-test\",\"url\":\"https://m.invalid/\"}],\"requires\":["
	"{\"uid\":\"net.minecraft\",\"equals\":\"1.20.1-test\"}]}");
	cache("test.reco", NULL, "{\"versions\":[{\"version\":\"9.0\",\"recommended\":false,\"type\":\"relea"
	"se\"},{\"version\":\"2.5\",\"recommended\":true,\"type\":\"release\",\"releaseTime\":\"2021-01-02T"
	"03:04:05+00:00\"}]}");
	cache("test.reco", "2.5", "{\"order\":6,\"libraries\":[{\"name\":\"e:reco:2.5\",\"downloads\":{\"art"
	"ifact\":{\"url\":\"ur\"}}}]}");
	cache("test.reco", "9.0", "{\"order\":6,\"libraries\":[{\"name\":\"e:recob:9.0\",\"downloads\":{\"ar"
	"tifact\":{\"url\":\"urb\"}}}]}");
	cache("test.mod", "1.0", "{\"order\":5,\"mainClass\":\"m.Main\",\"+jvmArgs\":[\"-Dm\"],\"+traits\":["
	"\"mT\"],\"libraries\":[{\"name\":\"t:d:1.2\",\"downloads\":{\"artifact\":{\"url\":\"u12\"}}},{\"na"
	"me\":\"t:loc:1.0\",\"MMC-hint\":\"local\",\"downloads\":{\"artifact\":{\"url\":\"ig\"}}},{\"name\""
	":\"t:abs:1.0\",\"MMC-absoluteUrl\":\"https://x.invalid/a.jar\"},{\"name\":\"t:abs2:1.0\",\"MMC-abs"
	"ulute_url\":\"https://x.invalid/a2.jar\"}],\"mavenFiles\":[{\"name\":\"f:forge:1.0:installer\",\"d"
	"ownloads\":{\"artifact\":{\"url\":\"fi\"}}},{\"name\":\"f:forge:1.0:universal\",\"downloads\":{\"a"
	"rtifact\":{\"url\":\"fu\"}}}],\"jarMods\":[{\"name\":\"j:mod:1.0\",\"downloads\":{\"artifact\":{\""
	"url\":\"jm\"}}}],\"+agents\":[{\"name\":\"a:ag:1.0\",\"downloads\":{\"artifact\":{\"url\":\"ag\"}}"
	",\"argument\":\"f=b\"}]}");
	cache("test.lwjgl", "1", strfmt("{\"order\":7,\"libraries\":["
	    "{\"name\":\"org.lwjgl:lwjgl-freetype:3.4.3\",\"downloads\":{\"artifact\":{\"url\":\"uj\"}}},"
	    "{\"name\":\"org.lwjgl:lwjgl-freetype-natives-linux:3.4.3-mojang-2.15.0.3\","
	    "\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux\"}}],"
	    "\"downloads\":{\"artifact\":{\"url\":\"ulf\",\"sha1\":\"%s\",\"size\":42}}},"
	    "{\"name\":\"org.lwjgl:lwjgl-freetype-natives-linux:3.4.1\","
	    "\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux\"}}],"
	    "\"downloads\":{\"artifact\":{\"url\":\"ulf1\"}}},"
	    "{\"name\":\"org.lwjgl:lwjgl-natives-linux:3.4.1\","
	    "\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux\"}}],"
	    "\"downloads\":{\"artifact\":{\"url\":\"uln\"}}},"
	    "{\"name\":\"org.lwjgl:lwjgl-glfw-natives-linux:3.3.3\","
	    "\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux\"}}],"
	    "\"downloads\":{\"artifact\":{\"url\":\"ulg\"}}},"
	    "{\"name\":\"org.lwjgl:lwjgl-opengl-natives-linux-arm64:3.4.1\","
	    "\"rules\":[{\"action\":\"allow\",\"os\":{\"name\":\"linux-arm64\"}}],"
	    "\"downloads\":{\"artifact\":{\"url\":\"ula\"}}}]}", hash));
	putf(strfmt("%s/patches/test.patch.json", in.dir), "{\"order\":6,\"+traits\":[\"pT\"],"
	    "\"libraries\":[{\"name\":\"e:pat:9.9\",\"downloads\":{\"artifact\":{\"url\":\"up\"}}}]}");
	putf(strfmt("%s/mmc-pack.json", in.dir), "{\"formatVersion\":1,\"components\":["
	    "{\"uid\":\"net.minecraft\",\"version\":\"1.20.1-test\"},"
	    "{\"uid\":\"org.lwjgl3\",\"version\":\"3.4.0\",\"dependencyOnly\":true},"
	    "{\"uid\":\"org.lwjgl\",\"version\":\"9.9.9\"},{\"uid\":\"test.mod\",\"version\":\"1.0\"},"
	    "{\"uid\":\"test.lwjgl\",\"version\":\"1\"},{\"uid\":\"test.patch\",\"version\":\"9.9\"}]}");
	CHECK(resolve(&p, &in) == 0);
	CHECK(!strcmp(p.mcver, "1.20.1-test") && !strcmp(p.mctype, "release"));
	CHECK(!strcmp(p.mainclass, "m.Main") && !strcmp(p.mcargs, "--gameDir ${game_directory}"));
	CHECK(!strcmp(p.assetid, "5-test"));
	s = datapath("assets/indexes/5-test.json");
	CHECK((ai = dlfind(&p.dls, s)) && !strcmp(ai->url, "https://x.invalid/5.json") &&
	    !strcmp(ai->sum, hash) && ai->size == 123);
	CHECK(p.javamajors && p.javamajors->type == JARR && p.javamajors->child &&
	    p.javamajors->child->type == JLIT && !strcmp(p.javamajors->child->str, "17") &&
	    !p.javamajors->child->next);
	CHECK(strvhas(&p.traits, "tT") && strvhas(&p.traits, "mT") && strvhas(&p.traits, "pT"));
	CHECK(strvhas(&p.tweakers, "t.Tw") && strvhas(&p.jvmargs, "-XX:T") && strvhas(&p.jvmargs, "-Dm"));
	CHECK(haslib(&p, "t/d/1.10/d-1.10.jar", "u10") && !haslib(&p, "t/d/1.9/d-1.9.jar", NULL));
	CHECK(!haslib(&p, "t/d/1.2/d-1.2.jar", NULL) && haslib(&p, "t/o/1.0/o-1.0.jar", "uo"));
	s = datapath("libraries/t/d/1.10/d-1.10.jar");
	CHECK(strvhas(&p.classpath, s));
	CHECK(haslib(&p, "t/b/1.0/b-1.0-x.jar", "ux") && haslib(&p, "t/b/1.0/b-1.0-y.jar", "uy"));
	CHECK(haslib(&p, "r/ok/1.0/ok-1.0.jar", "u"));
	CHECK(!haslib(&p, "r/dd/1.0/dd-1.0.jar", NULL));
#if defined(__sun) || defined(__FreeBSD__)
	/* meta.c matches rules against the OS it was built for, not linux */
	CHECK(haslib(&p, "r/ld/1.0/ld-1.0.jar", "u"));
	CHECK(!haslib(&p, "r/x/1.0/x-1.0.jar", NULL) && !haslib(&p, "r/arm/1.0/arm-1.0.jar", NULL));
#else
	CHECK(!haslib(&p, "r/ld/1.0/ld-1.0.jar", NULL));
#if defined(__x86_64__) || defined(__amd64__)
	CHECK(haslib(&p, "r/x/1.0/x-1.0.jar", "u") && !haslib(&p, "r/arm/1.0/arm-1.0.jar", NULL));
#elif defined(__aarch64__) || defined(__arm64__)
	CHECK(haslib(&p, "r/arm/1.0/arm-1.0.jar", "u") && !haslib(&p, "r/x/1.0/x-1.0.jar", NULL));
#endif
#endif
	CHECK(haslib(&p, "r/dr/1.0/dr-1.0.jar", "u") && !haslib(&p, "r/dr/2.0/dr-2.0.jar", NULL));
	CHECK(haslib(&p, "n/np/1.0/np-1.0.jar", "un"));
	/* artifact.path is ignored, the path is derived from the coordinates */
	CHECK(haslib(&p, "p/px/1.0/px-1.0.jar", "up") &&
	    !strvhas(&p.classpath, datapath("libraries/custom/place/px.jar")));
#if defined(__sun)
	s = datapath("libraries/n/np/1.0/np-1.0-natives-solaris-64.jar");
	CHECK(strvhas(&p.natives, s) && dlfind(&p.dls, s) && !strcmp(dlfind(&p.dls, s)->url, "un3"));
#elif defined(__FreeBSD__)
	/* the test library has no freebsd natives */
	CHECK(p.natives.n == 0);
#else
	s = datapath("libraries/n/np/1.0/np-1.0-natives-linux-64.jar");
	CHECK(strvhas(&p.natives, s) && dlfind(&p.dls, s));
#endif
	CHECK(haslib(&p, "e/core/3.3.1/core-3.3.1.jar", "u3") &&
	    !haslib(&p, "e/wrong/3.4.0/wrong-3.4.0.jar", NULL));
	CHECK(haslib(&p, "e/l2/2.9.4/l2-2.9.4.jar", "u2") && !haslib(&p, "e/w2/9.9.9/w2-9.9.9.jar", NULL));
	CHECK(haslib(&p, "e/eq/2.0/eq-2.0.jar", "ue") && !haslib(&p, "e/eqb/9.9/eqb-9.9.jar", NULL));
	CHECK(haslib(&p, "e/reco/2.5/reco-2.5.jar", "ur"));
	CHECK(!haslib(&p, "e/recob/9.0/recob-9.0.jar", NULL) && haslib(&p, "e/pat/9.9/pat-9.9.jar", "up"));
	CHECK(haslib(&p, "net/fabricmc/intermediary/1.20.1-test/intermediary-1.20.1-test.jar",
	    "https://m.invalid/net/fabricmc/intermediary/1.20.1-test/intermediary-1.20.1-test.jar"));
	s = strfmt("%s/libraries/loc-1.0.jar", in.dir);
	CHECK(strvhas(&p.classpath, s) && !dlfind(&p.dls, s));
	CHECK(haslib(&p, "t/abs/1.0/abs-1.0.jar", "https://x.invalid/a.jar"));
	/* the old MMC-absulute_url typo is no longer special */
	CHECK(haslib(&p, "t/abs2/1.0/abs2-1.0.jar", strfmt("%s/t/abs2/1.0/abs2-1.0.jar", liburl)));
	s = datapath("libraries/f/forge/1.0/forge-1.0-installer.jar");
	CHECK(p.forgeinstaller && !strcmp(p.forgeinstaller, s) && dlfind(&p.dls, s));
	CHECK(dlfind(&p.dls, datapath("libraries/f/forge/1.0/forge-1.0-universal.jar")));
	CHECK(!strvhas(&p.classpath, s));
	s = datapath("libraries/j/mod/1.0/mod-1.0.jar");
	CHECK(strvhas(&p.jarmods, s) && dlfind(&p.dls, s));
	s = datapath("libraries/a/ag/1.0/ag-1.0.jar");
	CHECK(strvhas(&p.jvmargs, strfmt("-javaagent:%s=f=b", s)) && dlfind(&p.dls, s));
	s = datapath("libraries/com/mojang/minecraft/1.20.1-test/minecraft-1.20.1-test-client.jar");
	CHECK(p.mainjar && !strcmp(p.mainjar, s) && !strvhas(&p.classpath, s) && dlfind(&p.dls, s));
	CHECK(haslib(&p, "org/lwjgl/lwjgl-freetype/3.4.3/lwjgl-freetype-3.4.3.jar", "uj"));
#if defined(__FreeBSD__) && (defined(__x86_64__) || defined(__amd64__))
	s = datapath("libraries/org/lwjgl/lwjgl-freetype/3.4.3/lwjgl-freetype-3.4.3-natives-freebsd.jar");
	CHECK(haslib(&p, "org/lwjgl/lwjgl-freetype/3.4.3/lwjgl-freetype-3.4.3-natives-freebsd.jar",
	    "https://repo1.maven.org/maven2/org/lwjgl/lwjgl-freetype/3.4.3/lwjgl-freetype-3.4.3-natives-freebsd.jar") &&
	    (ai = dlfind(&p.dls, s)) && !ai->sum && ai->size == 0);
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-freetype/3.4.1/lwjgl-freetype-3.4.1-natives-freebsd.jar", NULL));
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-freetype-natives-linux/3.4.3-mojang-2.15.0.3/"
	    "lwjgl-freetype-natives-linux-3.4.3-mojang-2.15.0.3.jar", NULL));
	s = datapath("libraries/org/lwjgl/lwjgl/3.4.1/lwjgl-3.4.1-natives-freebsd.jar");
	CHECK(haslib(&p, "org/lwjgl/lwjgl/3.4.1/lwjgl-3.4.1-natives-freebsd.jar",
	    "https://repo1.maven.org/maven2/org/lwjgl/lwjgl/3.4.1/lwjgl-3.4.1-natives-freebsd.jar") &&
	    (ai = dlfind(&p.dls, s)) && !ai->sum && ai->size == 0);
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-natives-linux/3.4.1/lwjgl-natives-linux-3.4.1.jar", NULL));
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-glfw/3.3.3/lwjgl-glfw-3.3.3-natives-freebsd.jar", NULL) &&
	    !haslib(&p, "org/lwjgl/lwjgl-glfw-natives-linux/3.3.3/lwjgl-glfw-natives-linux-3.3.3.jar", NULL));
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-opengl/3.4.1/lwjgl-opengl-3.4.1-natives-freebsd.jar", NULL) &&
	    !haslib(&p, "org/lwjgl/lwjgl-opengl-natives-linux-arm64/3.4.1/"
	    "lwjgl-opengl-natives-linux-arm64-3.4.1.jar", NULL));
#elif defined(__linux__) && (defined(__x86_64__) || defined(__amd64__))
	s = datapath("libraries/org/lwjgl/lwjgl-freetype-natives-linux/3.4.3-mojang-2.15.0.3/"
	    "lwjgl-freetype-natives-linux-3.4.3-mojang-2.15.0.3.jar");
	CHECK(haslib(&p, "org/lwjgl/lwjgl-freetype-natives-linux/3.4.3-mojang-2.15.0.3/"
	    "lwjgl-freetype-natives-linux-3.4.3-mojang-2.15.0.3.jar", "ulf") &&
	    (ai = dlfind(&p.dls, s)) && !strcmp(ai->sum, hash) && ai->size == 42);
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-freetype-natives-linux/3.4.1/"
	    "lwjgl-freetype-natives-linux-3.4.1.jar", NULL));
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-freetype/3.4.3/lwjgl-freetype-3.4.3-natives-freebsd.jar", NULL));
	CHECK(haslib(&p, "org/lwjgl/lwjgl-natives-linux/3.4.1/lwjgl-natives-linux-3.4.1.jar", "uln"));
	CHECK(haslib(&p, "org/lwjgl/lwjgl-glfw-natives-linux/3.3.3/lwjgl-glfw-natives-linux-3.3.3.jar",
	    "ulg"));
	CHECK(!haslib(&p, "org/lwjgl/lwjgl-opengl-natives-linux-arm64/3.4.1/"
	    "lwjgl-opengl-natives-linux-arm64-3.4.1.jar", NULL));
#endif
	obj = datapath("assets/objects/01/%s", hash);
	putf(datapath("assets/indexes/5-test.json"), "{\"virtual\":true,\"objects\":{\"sounds/a.ogg\":"
	    "{\"hash\":\"0123456789abcdef0123456789abcdef01234567\",\"size\":3}}}");
	putf(obj, "abc");
	virt = NULL;
	CHECK(assets(&p, &in, &virt) == 0 && virt && !strcmp(virt, datapath("assets/virtual/5-test")));
	buf = readfile(strfmt("%s/sounds/a.ogg", virt), &len);
	CHECK(buf && len == 3 && !memcmp(buf, "abc", 3));
	in = newinst("legacy");
	putf(strfmt("%s/mmc-pack.json", in.dir),
	    "{\"components\":[{\"uid\":\"net.minecraft\",\"version\":\"1.5.2\"}]}");
	cache("net.minecraft", "1.5.2", "{\"order\":-2,\"type\":\"release\",\"+traits\":[\"legacyLaunch\",\""
	"texturepacks\"],\"mainJar\":{\"name\":\"com.mojang:minecraft:1.5.2:client\",\"downloads\":{\"artif"
	"act\":{\"url\":\"old\"}}},\"libraries\":[{\"name\":\"net.sf.jopt-simple:jopt-simple:4.5\",\"url\":"
	"\"https://l.invalid/\"}],\"requires\":[{\"uid\":\"org.lwjgl\",\"suggests\":\"2.9.4\"}]}");
	cache("org.lwjgl", "2.9.4", "{\"order\":-1,\"libraries\":[{\"name\":\"e:l2:2.9.4\",\"url\":\"https:/"
	"/l.invalid/\"}]}");
	CHECK(resolve(&p, &in) == 0);
	CHECK(!strcmp(p.mainclass, "net.minecraft.launchwrapper.Launch") && p.tweakers.n == 0);
	s = "net/minecraft/launchwrapper/1.5/launchwrapper-1.5.jar";
	CHECK(haslib(&p, s, strfmt("%s/%s", liburl, s)));
	s = "org/ow2/asm/asm-all/4.1/asm-all-4.1.jar";
	CHECK(haslib(&p, s, strfmt("%s/%s", liburl, s)));
	CHECK(haslib(&p, "net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar",
	    "https://l.invalid/net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar"));
	putf(strfmt("%s/mmc-pack.json", in.dir),
	    "{\"components\":[{\"uid\":\"net.minecraft\",\"version\":\"a1.0.4\"}]}");
	cache("net.minecraft", "a1.0.4", "{\"order\":-2,\"type\":\"old_alpha\",\"mainClass\":\"com.mojang.mi"
	"necraft.Minecraft\",\"mainJar\":{\"name\":\"com.mojang:minecraft:a1.0.4:client\"},\"+traits\":[\"l"
	"egacyLaunch\"]}");
	CHECK(resolve(&p, &in) == 0);
	CHECK(!strcmp(p.mainclass, "com.mojang.minecraft.Minecraft"));
	CHECK(p.tweakers.n == 0 && p.classpath.n == 0);
}
/* metadata with mainClass/mainJar so only the tested field can fail */
static int
badmeta(const Inst *in, const char *ver, const char *fields)
{
	cache("test.bad", ver, strfmt("{\"mainClass\":\"m\",\"mainJar\":{\"name\":\"m:m:1\"},%s}", fields));
	putf(strfmt("%s/mmc-pack.json", in->dir), strfmt(
	    "{\"components\":[{\"uid\":\"test.bad\",\"version\":\"%s\"}]}", ver));
	badi = in;
	return try(dobad, NULL);
}
static void
misc_test(void)
{
	Inst in = newinst("bad");
	Profile q = { 0 };
	Vers v1 = { 0 }, v2 = { 0 }, v3 = { 0 }, vb = { 0 };
	char *hash = "0123456789abcdef0123456789abcdef01234567", *s;
	size_t i, cnt;
	cache("test.vers", NULL, "{\"versions\":[{\"version\":\"v-good\",\"type\":\"release\",\"releaseTime"
	"\":\"2020-01-02T03:04:05+00:00\",\"recommended\":true,\"requires\":[{\"uid\":\"net.minecraft\",\"e"
	"quals\":\"1.20.1\"}]},{\"version\":\"v-other\",\"type\":\"snapshot\",\"releaseTime\":\"2021-05-06T"
	"00:00:00+00:00\",\"requires\":[{\"uid\":\"net.minecraft\",\"equals\":\"1.19\"}]},{\"version\":\"ba"
	"d/version\",\"type\":\"release\"},{\"version\":\"v-free\",\"type\":\"old_beta\",\"releaseTime\":\""
	"2010-01-01T00:00:00+00:00\"}]}");
	CHECK(vers(&v1, "test.vers", "1.20.1") == 0 && v1.n == 2);
	CHECK(!strcmp(v1.v[0].version, "v-good") && !strcmp(v1.v[0].type, "release"));
	CHECK(!strcmp(v1.v[0].date, "2020-01-02") && v1.v[0].recommended == 1);
	CHECK(!strcmp(v1.v[1].version, "v-free"));
	CHECK(vers(&v2, "test.vers", "1.19") == 0 && v2.n == 2 &&
	    !strcmp(v2.v[0].version, "v-other"));
	CHECK(vers(&v3, "test.vers", NULL) == 0 && v3.n == 3);
	for (i = 0; i < v3.n; i++)
		CHECK(strcmp(v3.v[i].version, "bad/version"));
	CHECK(vers(&vb, "../bad", NULL) < 0);
	CHECK(badmeta(&in, "2", "\"libraries\":[{\"name\":\"g:art:..\"}]") < 0);
	CHECK(badmeta(&in, "5", "\"libraries\":[{\"downloads\":{\"artifact\":{\"url\":\"u\"}}}]") < 0);
	CHECK(badmeta(&in, "6", "\"assetIndex\":{\"id\":\"../x\",\"url\":\"u\"}") < 0);
	CHECK(badmeta(&in, "7", "\"requires\":[{\"uid\":\"../x\"}]") < 0);
	CHECK(badmeta(&in, "8", "\"requires\":[{\"uid\":\"x\",\"equals\":\"../y\"}]") < 0);
	/* a library and its natives entry do not put the jar on the classpath twice */
	CHECK(badmeta(&in, "9", "\"libraries\":[{\"name\":\"t:d:1.0\",\"downloads\":{\"artifact\":"
	    "{\"url\":\"u1\"}}},{\"name\":\"t:d:1.0\",\"natives\":{\"linux\":\"natives-linux\"},"
	    "\"downloads\":{\"artifact\":{\"url\":\"u1\"},\"classifiers\":{\"natives-linux\":"
	    "{\"url\":\"u2\"}}}}]") == 0);
	for (i = cnt = 0; i < badp.classpath.n; i++)
		cnt += streq(badp.classpath.v[i], datapath("libraries/t/d/1.0/d-1.0.jar"));
	CHECK(cnt == 1);
	/* slashes in coordinates and artifact.path are accepted, but stay inside libraries/ */
	CHECK(badmeta(&in, "1", "\"libraries\":[{\"name\":\"bad/group:art:1.0\"}]") == 0);
	CHECK(badmeta(&in, "3", "\"libraries\":[{\"name\":\"g:art:1.0:../x\"}]") == 0);
	CHECK(badmeta(&in, "4", "\"libraries\":[{\"name\":\"g:art:1.0\",\"downloads\":{\"artifact\":"
	    "{\"url\":\"u\",\"path\":\"../evil.jar\"}}}]") == 0);
	putf(strfmt("%s/mmc-pack.json", in.dir), "{\"components\":[{\"uid\":\"../x\",\"version\":\"1\"}]}");
	CHECK(resolve(&q, &in) < 0);
	putf(strfmt("%s/mmc-pack.json", in.dir), "{\"components\":[]}");
	CHECK(resolve(&q, &in) < 0);
	q.assetid = "bad-hash";
	putf(datapath("assets/indexes/bad-hash.json"), "{\"objects\":{\"a\":{\"hash\":\"zz\"}}}");
	CHECK(assets(&q, &in, &s) < 0);
	q.assetid = "bad-name";
	putf(datapath("assets/indexes/bad-name.json"),
	    strfmt("{\"virtual\":true,\"objects\":{\"../x\":{\"hash\":\"%s\"}}}", hash));
	CHECK(assets(&q, &in, &s) < 0);
	q.assetid = "missing";
	s = NULL;
	CHECK(assets(&q, &in, &s) == 0 && s && !strcmp(s, datapath("assets")));
	q.assetid = "map";
	putf(datapath("assets/indexes/map.json"), "{\"map_to_resources\":true,\"objects\":{\"x/y.txt\":"
	    "{\"hash\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"size\":3}}}");
	putf(datapath("assets/objects/aa/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"), "xyz");
	s = NULL;
	CHECK(assets(&q, &in, &s) == 0 && s && !strcmp(s, strfmt("%s/resources", in.gamedir)));
	CHECK(!strcmp(readfile(strfmt("%s/resources/x/y.txt", in.gamedir), NULL), "xyz"));
}
int
main(void)
{
	char tmpl[] = "./tmp/meta-XXXXXX";
	char *dir;
	mkdirs("./tmp");
	CHECK((dir = tempdir(tmpl)));
	setenv("HOME", dir, 1);
	setenv("XDG_DATA_HOME", dir, 1);
	setenv("MCTUI_DIR", dir, 1);
	initdirs(dir);
	tdir = datadir; atexit(cleanup);
	main_test();
	misc_test();
	return 0;
}
