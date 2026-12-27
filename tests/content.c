/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <utime.h>
#define MKJAR(d, f, m, c) mkjar(d, f, m, c, NULL, NULL)
#define mkfile(path, data) writefile(path, data, strlen(data), 0644)
#define setmtime(path, t) CHECK(utime(path, &(struct utimbuf){ t, t }) == 0)
static void
mkjar(const char *dir, const char *f, const char *m1, const char *c1,
      const char *m2, const char *c2)
{
	char *path = strfmt("%s/%s", dir, f), *stage = strfmt("%s.s", path);
	mkdirs(stage);
	mkfile(strfmt("%s/%s", stage, m1), c1);
	if (m2)
		mkfile(strfmt("%s/%s", stage, m2), c2);
	zipdir(path, stage, NULL);
}
static void
corrupt(const char *path, const char *member)
{
	size_t n, ml = strlen(member), i, d;
	unsigned char *b = (unsigned char *)readfile(path, &n);
	int fnlen, exlen;

	for (i = 0; i + 30 + ml < n; i++)
		if (!memcmp(b + i, "PK\003\004", 4) && !memcmp(b + i + 30, member, ml))
			break;
	CHECK(i + 30 + ml < n);
	fnlen = b[i + 26] | b[i + 27] << 8;
	exlen = b[i + 28] | b[i + 29] << 8;
	d = i + 30 + (size_t)fnlen + (size_t)exlen;
	CHECK(d + 4 < n);
	for (i = 0; i < 4; i++)
		b[d + i] ^= 0xff;
	writefile(path, b, n, 0644);
}

static Content *
findc(Contents *cs, const char *file)
{
	size_t i;
	for (i = 0; i < cs->n; i++)
		if (streq(cs->v[i].file, file))
			return &cs->v[i];
	return NULL;
}
static void
clist(Contents *cs, const Inst *in, int kind)
{
	*cs = (Contents){ 0 };
	contentlist(cs, in, kind);
}
static void
testmods(const char *dir, const Inst *in, const char *mods)
{
	static const struct { const char *f, *n, *v; int en; } t[] = {
		{ "mcarr.jar", "Aa", "0.1", 1 }, { "badfab.jar", "Bad Mod", NULL, 1 },
		{ "broken.jar", "broken.jar", NULL, 1 }, { "fabric.jar", "Fa", "1.2", 1 },
		{ "forge.jar", "Fo", "1", 1 }, { "jarmiss.jar", "Ja", NULL, 1 },
		{ "jarver.jar", "Jv", "4.5.6", 1 }, { "neo.jar", "Ne", "3.0", 1 },
		{ "mcobj.jar", "Ob", "0.2", 1 }, { "plain.zip", "plain.zip", NULL, 1 },
		{ "quilt.jar", "Qu", "2.0", 1 }, { "fabver.jar", "Te", NULL, 1 },
		{ "upper.JAR", "upper.JAR", NULL, 1 }
	};
	Contents cs = { 0 };
	Content *c;
	char *p;
	size_t i;
	MKJAR(mods, "fabric.jar", "fabric.mod.json", "{\"name\":\"Fa\",\"version\":\"1.2\"}");
	MKJAR(mods, "badfab.jar", "fabric.mod.json", "{\"name\":\"Bad\nMod\"}");
	MKJAR(mods, "fabver.jar", "fabric.mod.json", "{\"name\":\"Te\",\"version\":\"${version}\"}");
	MKJAR(mods, "quilt.jar", "quilt.mod.json",
	      "{\"quilt_loader\":{\"version\":\"2.0\",\"metadata\":{\"name\":\"Qu\"}}}");
	MKJAR(mods, "forge.jar", "META-INF/mods.toml",
	      "# c\nmodLoader=\"javafml\"\n[[mods]]\nmodId=\"x\"\n"
	      "displayName=\"Fo\" # c\nversion=\"1\"\n[[mods]]\ndisplayName=\"S\"\n");
	MKJAR(mods, "neo.jar", "META-INF/neoforge.mods.toml",
	      "[[mods]]\ndisplayName = \"Ne\"\nversion = '3.0'\n");
	mkjar(mods, "jarver.jar", "META-INF/mods.toml",
	      "[[mods]]\ndisplayName=\"Jv\"\nversion=\"${file.jarVersion}\"\n",
	      "META-INF/MANIFEST.MF", "Implementation-Version: 4.5.6\r\n");
	MKJAR(mods, "jarmiss.jar", "META-INF/mods.toml",
	      "[[mods]]\ndisplayName=\"Ja\"\nversion=\"${file.jarVersion}\"\n");
	MKJAR(mods, "mcarr.jar", "mcmod.info", "[{\"name\":\"Aa\",\"version\":\"0.1\"},{\"name\":\"X\"}]");
	MKJAR(mods, "mcobj.jar", "mcmod.info",
	      "{\"modListVersion\":2,\"modList\":[{\"name\":\"Ob\",\"version\":\"0.2\"}]}");
	mkfile(strfmt("%s/broken.jar", mods), "not a zip");
	mkfile(strfmt("%s/plain.zip", mods), "plain"); mkfile(strfmt("%s/upper.JAR", mods), "u");
	mkdirs(strfmt("%s/dir.jar", mods));
	clist(&cs, in, CMODS);
	CHECK(cs.n == LEN(t));
	for (i = 0; i < cs.n; i++)
		CHECK(streq(cs.v[i].file, t[i].f) && streq(cs.v[i].name, t[i].n) &&
		      (t[i].v ? streq(cs.v[i].version, t[i].v) : !cs.v[i].version) &&
		      cs.v[i].enabled == t[i].en && cs.v[i].mtime > 0);
	c = findc(&cs, "fabric.jar"); CHECK(c);
	contenttoggle(in, CMODS, c->file); clist(&cs, in, CMODS);
	c = findc(&cs, "fabric.jar.disabled");
	CHECK(c && !c->enabled && streq(c->name, "Fa") && streq(c->version, "1.2"));
	contenttoggle(in, CMODS, c->file); clist(&cs, in, CMODS);
	CHECK((c = findc(&cs, "fabric.jar")) && c->enabled);
	mkfile(p = strfmt("%s/localmod.jar", dir), "local");
	contentadd(in, CMODS, p);
	mkfile(p, "other");
	TRY(contentadd(in, CMODS, p)); CHECK(failed && strstr(errstr, "already exists"));
	CHECK(streq(readfile(strfmt("%s/localmod.jar", mods), NULL), "local"));
	mkdirs(strfmt("%s/moddir", dir));
	TRY(contentadd(in, CMODS, strfmt("%s/moddir", dir))); CHECK(failed);
	clist(&cs, in, CMODS);
	CHECK((c = findc(&cs, "localmod.jar")) && streq(c->name, "localmod.jar") && !c->version);
}
static void
testpacks(const char *dir, const Inst *in, const char *game)
{
	Contents cs = { 0 };
	Content *c;
	char *rp = strfmt("%s/resourcepacks", game), *sh = strfmt("%s/shaderpacks", game);
	mkfile(strfmt("%s/PackDir/pack.mcmeta", rp), "{}");
	mkfile(strfmt("%s/pack.zip", rp), "zip");
	mkfile(strfmt("%s/old.disabled/pack.mcmeta", rp), "{}");
	clist(&cs, in, CRESOURCE);
	CHECK(cs.n == 3 && streq(cs.v[0].file, "old.disabled") && streq(cs.v[0].name, "old") &&
	      !cs.v[0].enabled && streq(cs.v[1].file, "pack.zip") && cs.v[1].enabled &&
	      streq(cs.v[2].file, "PackDir") && streq(cs.v[2].name, "PackDir"));
	c = findc(&cs, "pack.zip"); CHECK(c);
	contenttoggle(in, CRESOURCE, c->file); clist(&cs, in, CRESOURCE);
	c = findc(&cs, "pack.zip.disabled");
	CHECK(c && !c->enabled && streq(c->name, "pack.zip"));
	contenttoggle(in, CRESOURCE, c->file);
	mkfile(strfmt("%s/LocalPack/pack.mcmeta", dir), "{}");
	contentadd(in, CRESOURCE, strfmt("%s/LocalPack", dir));
	mkfile(strfmt("%s/s.zip", sh), "zip");
	mkfile(strfmt("%s/shaderDir/main.frag", sh), "void main(){}");
	clist(&cs, in, CSHADER);
	CHECK(cs.n == 2 && streq(cs.v[0].file, "s.zip") && streq(cs.v[1].file, "shaderDir"));
}
static void
testworlds(const char *dir, const Inst *in, const char *game)
{
	Contents cs = { 0 };
	Content *c;
	char *p, *saves = strfmt("%s/saves", game), *shots = strfmt("%s/screenshots", game);
	mkfile(strfmt("%s/WorldOld/level.dat", saves), "lvl");
	mkfile(strfmt("%s/WorldNew/level.dat", saves), "lvl");
	setmtime(strfmt("%s/WorldOld", saves), 1000); setmtime(strfmt("%s/WorldNew", saves), 2000);
	mkfile(strfmt("%s/NotWorld/file", saves), "x");
	clist(&cs, in, CWORLD);
	CHECK(cs.n == 2 && streq(cs.v[0].file, "WorldNew") && cs.v[0].mtime == 2000 &&
	      streq(cs.v[1].file, "WorldOld") && cs.v[1].mtime == 1000);
	c = findc(&cs, "WorldOld"); CHECK(c);
	contenttoggle(in, CWORLD, c->file); clist(&cs, in, CWORLD);
	c = findc(&cs, "WorldOld.disabled");
	CHECK(c && !c->enabled && streq(c->name, "WorldOld"));
	contenttoggle(in, CWORLD, c->file);
	mkfile(strfmt("%s/MyWorld/level.dat", dir), "lvl");
	contentadd(in, CWORLD, strfmt("%s/MyWorld", dir));
	mkfile(strfmt("%s/BadWorld/file", dir), "x");
	TRY(contentadd(in, CWORLD, strfmt("%s/BadWorld", dir))); CHECK(failed);
	CHECK(!exists(strfmt("%s/BadWorld", saves)));
	mkfile(strfmt("%s/WorldOld/level.dat", dir), "new");
	TRY(contentadd(in, CWORLD, strfmt("%s/WorldOld", dir))); CHECK(failed);
	CHECK(streq(readfile(strfmt("%s/WorldOld/level.dat", saves), NULL), "lvl"));
	mkfile(strfmt("%s/zipover/level.dat", dir), "zip");
	zipdir(p = strfmt("%s/WorldOld.zip", dir), strfmt("%s/zipover", dir), NULL);
	TRY(contentadd(in, CWORLD, p)); CHECK(failed);
	CHECK(streq(readfile(strfmt("%s/WorldOld/level.dat", saves), NULL), "lvl"));
	mkfile(strfmt("%s/wzstage/level.dat", dir), "lvl");
	zipdir(p = strfmt("%s/WorldZip.zip", dir), strfmt("%s/wzstage", dir), NULL);
	contentadd(in, CWORLD, p);
	CHECK(exists(strfmt("%s/WorldZip/level.dat", saves)));
	mkfile(strfmt("%s/tzstage/TopWorld/level.dat", dir), "lvl");
	zipdir(p = strfmt("%s/Top.zip", dir), strfmt("%s/tzstage", dir), NULL);
	contentadd(in, CWORLD, p);
	CHECK(exists(strfmt("%s/Top/level.dat", saves)));
	clist(&cs, in, CWORLD);
	CHECK(cs.n == 5 && findc(&cs, "MyWorld") && findc(&cs, "WorldNew") && findc(&cs, "WorldOld") &&
	      findc(&cs, "WorldZip") && findc(&cs, "Top"));
	mkfile(strfmt("%s/a.png", shots), "png"); setmtime(strfmt("%s/a.png", shots), 1000);
	mkfile(strfmt("%s/b.png", shots), "png"); setmtime(strfmt("%s/b.png", shots), 3000);
	clist(&cs, in, CSCREEN);
	CHECK(cs.n == 2 && streq(cs.v[0].file, "b.png") && cs.v[0].mtime == 3000 &&
	      cs.v[1].mtime == 1000);
	mkfile(strfmt("%s/shot.png", dir), "png");
	contentadd(in, CSCREEN, strfmt("%s/shot.png", dir));
	CHECK(exists(strfmt("%s/shot.png", shots)));
}
static void
testmeta(const char *game)
{
	Inst in = { .id = "test", .name = "test", .dir = game, .gamedir = game };
	Contents cs = { 0 };
	Content *c;
	char *mods = strfmt("%s/mods", game), *stage, *p;

	mkdirs(mods);
	mkjar(mods, "both.jar", "fabric.mod.json", "{\"name\":\"Fa\",\"version\":\"1\"}",
	      "quilt.mod.json", "{\"quilt_loader\":{\"version\":\"9\",\"metadata\":{\"name\":\"Qu\"}}}");
	mkjar(mods, "latebroken.jar", "fabric.mod.json", "{\"name\":\"Fb\",\"version\":\"2\"}",
	      "META-INF/MANIFEST.MF", "Implementation-Version: 9\r\n");
	corrupt(strfmt("%s/latebroken.jar", mods), "META-INF/MANIFEST.MF");
	mkjar(mods, "earlybroken.jar", "quilt.mod.json",
	      "{\"quilt_loader\":{\"version\":\"2.0\",\"metadata\":{\"name\":\"Qu\"}}}",
	      "META-INF/mods.toml", "[[mods]]\ndisplayName=\"Bad\"\nversion=\"9\"\n");
	corrupt(strfmt("%s/earlybroken.jar", mods), "META-INF/mods.toml");
	MKJAR(mods, "badfabric.jar", "fabric.mod.json", "{\"name\":\"Bad\"}");
	corrupt(strfmt("%s/badfabric.jar", mods), "fabric.mod.json");
	stage = strfmt("%s/big.jar.s", mods);
	mkfile(strfmt("%s/fabric.mod.json", stage), "{\"name\":\"Big\",\"version\":\"3\"}");
	p = strfmt("%s/META-INF/MANIFEST.MF", stage);
	mkfile(p, "");
	CHECK(truncate(p, 64 * 1024 * 1024 + 1) == 0);
	zipdir(strfmt("%s/big.jar", mods), stage, NULL);
	clist(&cs, &in, CMODS);
	CHECK(cs.n == 5);
	c = findc(&cs, "both.jar");
	CHECK(c && streq(c->name, "Fa") && streq(c->version, "1"));
	c = findc(&cs, "latebroken.jar");
	CHECK(c && streq(c->name, "Fb") && streq(c->version, "2"));
	c = findc(&cs, "earlybroken.jar");
	CHECK(c && streq(c->name, "Qu") && streq(c->version, "2.0"));
	c = findc(&cs, "badfabric.jar");
	CHECK(c && streq(c->name, "badfabric.jar") && !c->version);
	c = findc(&cs, "big.jar");
	CHECK(c && streq(c->name, "Big") && streq(c->version, "3"));
}

static void
testrealmeta(const char *game)
{
	static const struct { const char *f, *n, *v; } t[] = {
		{ "depver.jar", "DepVer", "4.2" },
		{ "descver.jar", "DescVer", "5.2" },
		{ "escquote.jar", "A \"B\" C", "6.2" },
		{ "legacyboth.jar", "NewForge", "2.0" },
		{ "lit.jar", "Lit Mod", "2.3" },
		{ "manlow.jar", "ManLow", "7.7" },
		{ "manspace.jar", "ManSpc", "8.8" },
		{ "mixmods.jar", "One", NULL },
		{ "triple.jar", "Triple Mod", "1.2" }
	};
	Inst in = { .id = "test", .name = "test", .dir = game, .gamedir = game };
	Contents cs = { 0 };
	Content *c;
	char *mods = strfmt("%s/mods", game);
	size_t i;

	mkdirs(mods);
	MKJAR(mods, "triple.jar", "META-INF/mods.toml",
	      "[[mods]]\nmodId=\"x\"\ndisplayName = \"\"\"Triple Mod\"\"\"\n"
	      "version = \"\"\"1.2\"\"\"\n");
	MKJAR(mods, "lit.jar", "META-INF/mods.toml",
	      "[[mods]]\ndisplayName = '''Lit Mod'''\nversion = '''2.3'''\n");
	MKJAR(mods, "descver.jar", "META-INF/mods.toml",
	      "[[mods]]\nmodId=\"x\"\ndescription='''\nversion = \"fake\"\n'''\n"
	      "displayName=\"DescVer\"\nversion=\"5.2\"\n");
	MKJAR(mods, "escquote.jar", "META-INF/mods.toml",
	      "[[mods]]\ndisplayName = \"A \\\"B\\\" C\"\nversion=\"6.2\"\n");
	MKJAR(mods, "depver.jar", "META-INF/mods.toml",
	      "modLoader=\"javafml\"\n[[dependencies.x]]\nmodId=\"forge\"\nversion=\"9.9\"\n"
	      "[[mods]]\nmodId=\"x\"\ndisplayName=\"DepVer\"\nversion=\"4.2\"\n");
	MKJAR(mods, "mixmods.jar", "META-INF/mods.toml",
	      "[[mods]]\nmodId=\"a\"\ndisplayName=\"One\"\n"
	      "[[mods]]\nmodId=\"b\"\ndisplayName=\"Two\"\nversion=\"2\"\n");
	mkjar(mods, "manlow.jar", "META-INF/mods.toml",
	      "[[mods]]\ndisplayName=\"ManLow\"\nversion=\"${file.jarVersion}\"\n",
	      "META-INF/MANIFEST.MF", "Manifest-Version: 1.0\nimplementation-version: 7.7\n\n");
	mkjar(mods, "manspace.jar", "META-INF/mods.toml",
	      "[[mods]]\ndisplayName=\"ManSpc\"\nversion=\"${file.jarVersion}\"\n",
	      "META-INF/MANIFEST.MF", "Implementation-Version:   8.8\r\n");
	mkjar(mods, "legacyboth.jar", "mcmod.info",
	      "[{\"name\":\"OldLegacy\",\"version\":\"0.1\"}]",
	      "META-INF/mods.toml", "[[mods]]\ndisplayName=\"NewForge\"\nversion=\"2.0\"\n");
	clist(&cs, &in, CMODS);
	CHECK(cs.n == LEN(t));
	for (i = 0; i < LEN(t); i++) {
		c = findc(&cs, t[i].f);
		CHECK(c && streq(c->name, t[i].n) &&
		      (t[i].v ? streq(c->version, t[i].v) : !c->version));
	}
}

int
main(void)
{
	char dir[] = "tmp/content.XXXXXX";
	Inst in = { .id = "test", .name = "test" };
	Contents cs = { 0 };
	char *game;
	mkdirs("tmp"); CHECK(tempdir(dir));
	mkdirs(game = strfmt("%s/game", dir));
	in.dir = in.gamedir = game;
	clist(&cs, &in, CMODS); CHECK(cs.n == 0);
	testmods(dir, &in, strfmt("%s/mods", game));
	testpacks(dir, &in, game);
	testworlds(dir, &in, game);
	game = strfmt("%s/meta", dir);
	mkdirs(game);
	testmeta(game);
	game = strfmt("%s/meta2", dir);
	mkdirs(game);
	testrealmeta(game);
	game = strfmt("%s/none", dir); in.dir = in.gamedir = game;
	clist(&cs, &in, CMODS); CHECK(cs.n == 0);
	clist(&cs, &in, CWORLD); CHECK(cs.n == 0);
	rmrf(dir); CHECK(!exists(dir));
	return 0;
}
