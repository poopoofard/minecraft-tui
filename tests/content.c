/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <utime.h>
#ifdef __SANITIZE_ADDRESS__
extern int __asan_option_detect_stack_use_after_return;
__attribute__((constructor)) static void nofake(void) { __asan_option_detect_stack_use_after_return = 0; }
#endif
#define MKJAR(d, f, m, c) mkjar(d, f, m, c, NULL, NULL)
#define mkfile(path, data) writefile(path, data, strlen(data), 0644)
#define setmtime(path, t) CHECK(utime(path, &(struct utimbuf){ t, t }) == 0)
static void
mkjar(const char *dir, const char *f, const char *m1, const char *c1,
      const char *m2, const char *c2)
{
	char *path = strfmt("%s/%s", dir, f), *stage = strfmt("%s.s", path);
	mkdirp(stage);
	mkfile(strfmt("%s/%s", stage, m1), c1);
	if (m2)
		mkfile(strfmt("%s/%s", stage, m2), c2);
	zipdir(path, stage, NULL);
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
		{ "mcarr.jar", "Aa", "0.1", 1 }, { "badfab.jar", "badfab.jar", NULL, 1 },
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
	mkdirp(strfmt("%s/dir.jar", mods));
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
	CHECK(FAILS(contentadd(in, CMODS, p)) && strstr(errstr, "already exists"));
	CHECK(streq(readfile(strfmt("%s/localmod.jar", mods), NULL), "local"));
	mkdirp(strfmt("%s/moddir", dir));
	CHECK(FAILS(contentadd(in, CMODS, strfmt("%s/moddir", dir))));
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
	CHECK(FAILS(contentadd(in, CWORLD, strfmt("%s/BadWorld", dir))));
	CHECK(!exists(strfmt("%s/BadWorld", saves)));
	mkfile(strfmt("%s/WorldOld/level.dat", dir), "new");
	CHECK(FAILS(contentadd(in, CWORLD, strfmt("%s/WorldOld", dir))));
	CHECK(streq(readfile(strfmt("%s/WorldOld/level.dat", saves), NULL), "lvl"));
	mkfile(strfmt("%s/zipover/level.dat", dir), "zip");
	zipdir(p = strfmt("%s/WorldOld.zip", dir), strfmt("%s/zipover", dir), NULL);
	CHECK(FAILS(contentadd(in, CWORLD, p)));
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
int
main(void)
{
	char dir[] = "tmp/content.XXXXXX";
	Inst in = { .id = "test", .name = "test" };
	Contents cs = { 0 };
	char *game;
	mkdirp("tmp"); CHECK(mkdtemp(dir));
	mkdirp(game = strfmt("%s/game", dir));
	in.dir = in.gamedir = game;
	clist(&cs, &in, CMODS); CHECK(cs.n == 0);
	testmods(dir, &in, strfmt("%s/mods", game));
	testpacks(dir, &in, game);
	testworlds(dir, &in, game);
	game = strfmt("%s/none", dir); in.dir = in.gamedir = game;
	clist(&cs, &in, CMODS); CHECK(cs.n == 0);
	clist(&cs, &in, CWORLD); CHECK(cs.n == 0);
	rmrf(dir); CHECK(!exists(dir));
	return 0;
}
