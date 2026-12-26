/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include "util.h"
#include "json.h"
#include "zip.h"
#include "inst.h"
#include "content.h"

static void
setmtime(const char *path, long t)
{
	struct utimbuf ub;

	ub.actime = t;
	ub.modtime = t;
	assert(utime(path, &ub) == 0);
}

static void
mkmod(const char *path, const char *m1, const char *c1,
      const char *m2, const char *c2)
{
	char *stage, *p;

	stage = strfmt("%s.stage", path);
	rmrf(stage);
	assert(mkdirp(stage) == 0);
	if (m1) {
		p = strfmt("%s/%s", stage, m1);
		assert(writefile(p, c1, strlen(c1), 0644) == 0);
		free(p);
	}
	if (m2) {
		p = strfmt("%s/%s", stage, m2);
		assert(writefile(p, c2, strlen(c2), 0644) == 0);
		free(p);
	}
	assert(zipdir(path, stage, "", NULL) == 0);
	rmrf(stage);
	free(stage);
}

static Content *
findc(Contents *cs, const char *file)
{
	size_t i;

	for (i = 0; i < cs->n; i++)
		if (!strcmp(cs->v[i].file, file))
			return &cs->v[i];
	return NULL;
}

static void
testmods(char *dir, const Inst *in, const char *mods)
{
	Contents cs = { NULL, 0 };
	Content *c;
	char *p, *stage;
	struct {
		const char *file, *name, *ver;
		int enabled;
	} exp[] = {
		{ "mcarr.jar", "Array Mod", "0.1", 1 },
		{ "badfab.jar", "badfab.jar", NULL, 1 },
		{ "broken.jar", "broken.jar", NULL, 1 },
		{ "pad.jar.disabled", "Disabled Mod", "1.0", 0 },
		{ "fabric.jar", "FabricMod", "1.2.3", 1 },
		{ "forge.jar", "ForgeMod", "1.5", 1 },
		{ "jarmiss.jar", "Jar Missing", NULL, 1 },
		{ "jarver.jar", "Jar Ver", "4.5.6", 1 },
		{ "neo.jar", "Neo Mod", "3.0", 1 },
		{ "mcobj.jar", "Obj Mod", "0.2", 1 },
		{ "plain.zip", "plain.zip", NULL, 1 },
		{ "quilt.jar", "QuiltMod", "2.0", 1 },
		{ "fabver.jar", "Template", NULL, 1 }
	};
	size_t i;

	p = strfmt("%s/fabric.jar", mods);
	mkmod(p,
	      "fabric.mod.json",
	      "{\"schemaVersion\":1,\"id\":\"f\",\"version\":\"1.2.3\","
	      "\"name\":\"Fabric\\u0007Mod\"}",
	      NULL, NULL);
	free(p);
	p = strfmt("%s/badfab.jar", mods);
	mkmod(p, "fabric.mod.json",
	      "{\"name\":\"Bad\nMod\",\"version\":\"9\"}", NULL, NULL);
	free(p);
	p = strfmt("%s/fabver.jar", mods);
	mkmod(p, "fabric.mod.json",
	      "{\"name\":\"Template\",\"version\":\"${version}\"}", NULL, NULL);
	free(p);
	p = strfmt("%s/quilt.jar", mods);
	mkmod(p, "quilt.mod.json",
	      "{\"quilt_loader\":{\"version\":\"2.0\","
	      "\"metadata\":{\"name\":\"Quilt\\u0001Mod\"}}}", NULL, NULL);
	free(p);
	p = strfmt("%s/forge.jar", mods);
	mkmod(p, "META-INF/mods.toml",
	      "# comment\n"
	      "modLoader=\"javafml\"\n"
	      "[[mods]]\n"
	      "modId=\"x\"\n"
	      "displayName=\"Forge\\tMod\" # comment\n"
	      "version=\"1.5\"\n"
	      "[[mods]]\n"
	      "displayName=\"Second\"\n"
	      "version=\"2\"\n", NULL, NULL);
	free(p);
	p = strfmt("%s/neo.jar", mods);
	mkmod(p, "META-INF/neoforge.mods.toml",
	      "[[mods]]\n"
	      "displayName = \"Neo Mod\"\n"
	      "version = '3.0'\n", NULL, NULL);
	free(p);
	p = strfmt("%s/jarver.jar", mods);
	mkmod(p, "META-INF/mods.toml",
	      "[[mods]]\ndisplayName=\"Jar Ver\"\n"
	      "version=\"${file.jarVersion}\"\n",
	      "META-INF/MANIFEST.MF",
	      "Manifest-Version: 1.0\r\n"
	      "Implementation-Version: 4.5.6\r\n\r\n");
	free(p);
	p = strfmt("%s/jarmiss.jar", mods);
	mkmod(p, "META-INF/mods.toml",
	      "[[mods]]\ndisplayName=\"Jar Missing\"\n"
	      "version=\"${file.jarVersion}\"\n", NULL, NULL);
	free(p);
	p = strfmt("%s/mcarr.jar", mods);
	mkmod(p, "mcmod.info",
	      "[{\"modid\":\"a\",\"name\":\"Array Mod\",\"version\":\"0.1\"},"
	      "{\"name\":\"Other\"}]", NULL, NULL);
	free(p);
	p = strfmt("%s/mcobj.jar", mods);
	mkmod(p, "mcmod.info",
	      "{\"modListVersion\":2,\"modList\":["
	      "{\"name\":\"Obj Mod\",\"version\":\"0.2\"}]}", NULL, NULL);
	free(p);
	p = strfmt("%s/broken.jar", mods);
	assert(writefile(p, "not a zip", 9, 0644) == 0);
	free(p);
	p = strfmt("%s/pad.jar.disabled", mods);
	mkmod(p, "fabric.mod.json",
	      "{\"name\":\"Disabled Mod\",\"version\":\"1.0\"}", NULL, NULL);
	free(p);
	p = strfmt("%s/plain.zip", mods);
	assert(writefile(p, "plain", 5, 0644) == 0);
	free(p);
	p = strfmt("%s/skip.txt", mods);
	assert(writefile(p, "x", 1, 0644) == 0);
	free(p);
	p = strfmt("%s/skip.jar.bak", mods);
	assert(writefile(p, "x", 1, 0644) == 0);
	free(p);
	p = strfmt("%s/dir.jar", mods);
	assert(mkdirp(p) == 0);
	free(p);

	assert(contentlist(&cs, in, CMODS) == 0);
	assert(cs.n == LEN(exp));
	for (i = 0; i < cs.n; i++) {
		assert(!strcmp(cs.v[i].file, exp[i].file));
		assert(!strcmp(cs.v[i].name, exp[i].name));
		if (exp[i].ver)
			assert(cs.v[i].version && !strcmp(cs.v[i].version,
			                                  exp[i].ver));
		else
			assert(cs.v[i].version == NULL);
		assert(cs.v[i].enabled == exp[i].enabled);
		assert(cs.v[i].size > 0);
		assert(cs.v[i].mtime > 0);
	}

	c = findc(&cs, "fabric.jar");
	assert(c);
	assert(contenttoggle(in, CMODS, c) == 0);
	p = strfmt("%s/fabric.jar", mods);
	assert(!exists(p));
	free(p);
	p = strfmt("%s/fabric.jar.disabled", mods);
	assert(exists(p));
	free(p);
	contentsfree(&cs);
	assert(contentlist(&cs, in, CMODS) == 0);
	c = findc(&cs, "fabric.jar.disabled");
	assert(c && c->enabled == 0 && !strcmp(c->name, "FabricMod") &&
	       c->version && !strcmp(c->version, "1.2.3"));
	assert(contenttoggle(in, CMODS, c) == 0);
	contentsfree(&cs);
	p = strfmt("%s/fabric.jar", mods);
	assert(exists(p));
	free(p);
	p = strfmt("%s/fabric.jar.disabled", mods);
	assert(!exists(p));
	free(p);

	assert(contentlist(&cs, in, CMODS) == 0);
	c = findc(&cs, "plain.zip");
	assert(c);
	assert(contentdelete(in, CMODS, c) == 0);
	assert(contentdelete(in, CMODS, c) == 0);
	contentsfree(&cs);
	assert(contentlist(&cs, in, CMODS) == 0);
	assert(cs.n == LEN(exp) - 1);
	assert(findc(&cs, "plain.zip") == NULL);
	contentsfree(&cs);

	/* contentadd: files, dirs rejected for mods */
	p = strfmt("%s/localmod.jar", dir);
	assert(writefile(p, "local", 5, 0644) == 0);
	assert(contentadd(in, CMODS, p) == 0);
	free(p);
	p = strfmt("%s/localmod.jar", mods);
	assert(exists(p));
	free(p);
	stage = strfmt("%s/moddir", dir);
	mkdirp(stage);
	assert(contentadd(in, CMODS, stage) == -1);
	free(stage);
	assert(contentadd(in, CMODS, "/nonexistent/x.jar") == -1);
	assert(contentlist(&cs, in, CMODS) == 0);
	c = findc(&cs, "localmod.jar");
	assert(c && !strcmp(c->name, "localmod.jar"));
	contentsfree(&cs);
}

static void
testpacks(char *dir, const Inst *in, const char *game)
{
	Contents cs = { NULL, 0 };
	Content *c;
	char *p, *rp, *shaders, *stage;

	rp = strfmt("%s/resourcepacks", game);
	p = strfmt("%s/PackDir/pack.mcmeta", rp);
	assert(writefile(p, "{}", 2, 0644) == 0);
	free(p);
	p = strfmt("%s/pack.zip", rp);
	assert(writefile(p, "zip", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/old.disabled/pack.mcmeta", rp);
	assert(writefile(p, "{}", 2, 0644) == 0);
	free(p);
	p = strfmt("%s/ignore.txt", rp);
	assert(writefile(p, "x", 1, 0644) == 0);
	free(p);

	assert(contentlist(&cs, in, CRESOURCE) == 0);
	assert(cs.n == 3);
	assert(!strcmp(cs.v[0].file, "old.disabled") &&
	       !strcmp(cs.v[0].name, "old") && cs.v[0].enabled == 0);
	assert(!strcmp(cs.v[1].file, "pack.zip") &&
	       !strcmp(cs.v[1].name, "pack.zip") && cs.v[1].enabled == 1);
	assert(!strcmp(cs.v[2].file, "PackDir") &&
	       !strcmp(cs.v[2].name, "PackDir") && cs.v[2].enabled == 1);
	c = findc(&cs, "pack.zip");
	assert(contenttoggle(in, CRESOURCE, c) == 0);
	contentsfree(&cs);
	assert(contentlist(&cs, in, CRESOURCE) == 0);
	c = findc(&cs, "pack.zip.disabled");
	assert(c && c->enabled == 0 && !strcmp(c->name, "pack.zip"));
	assert(contenttoggle(in, CRESOURCE, c) == 0);
	contentsfree(&cs);

	p = strfmt("%s/delpack/pack.mcmeta", rp);
	assert(writefile(p, "{}", 2, 0644) == 0);
	free(p);
	assert(contentlist(&cs, in, CRESOURCE) == 0);
	c = findc(&cs, "delpack");
	assert(c);
	assert(contentdelete(in, CRESOURCE, c) == 0);
	p = strfmt("%s/delpack", rp);
	assert(!exists(p));
	free(p);
	contentsfree(&cs);

	/* add resourcepack directory */
	stage = strfmt("%s/LocalPack/pack.mcmeta", dir);
	assert(writefile(stage, "{}", 2, 0644) == 0);
	free(stage);
	stage = strfmt("%s/LocalPack", dir);
	assert(contentadd(in, CRESOURCE, stage) == 0);
	free(stage);
	p = strfmt("%s/LocalPack/pack.mcmeta", rp);
	assert(exists(p));
	free(p);
	free(rp);

	shaders = strfmt("%s/shaderpacks", game);
	p = strfmt("%s/s.zip", shaders);
	assert(writefile(p, "zip", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/shaderDir/main.frag", shaders);
	assert(writefile(p, "void main(){}", 13, 0644) == 0);
	free(p);
	assert(contentlist(&cs, in, CSHADER) == 0);
	assert(cs.n == 2);
	assert(!strcmp(cs.v[0].file, "s.zip") &&
	       !strcmp(cs.v[0].name, "s.zip"));
	assert(!strcmp(cs.v[1].file, "shaderDir") &&
	       !strcmp(cs.v[1].name, "shaderDir"));
	contentsfree(&cs);
	free(shaders);
}

static void
testworlds(char *dir, const Inst *in, const char *game)
{
	Contents cs = { NULL, 0 };
	Content *c;
	char *p, *saves, *shots, *stage, *zip, *v;
	struct stat st;

	saves = strfmt("%s/saves", game);
	p = strfmt("%s/WorldOld/level.dat", saves);
	assert(writefile(p, "lvl", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/WorldNew/level.dat", saves);
	assert(writefile(p, "lvl", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/WorldOld", saves);
	setmtime(p, 1000);
	free(p);
	p = strfmt("%s/WorldNew", saves);
	setmtime(p, 2000);
	free(p);
	p = strfmt("%s/NotWorld/file", saves);
	assert(writefile(p, "x", 1, 0644) == 0);
	free(p);
	p = strfmt("%s/loosefile", saves);
	assert(writefile(p, "x", 1, 0644) == 0);
	free(p);

	assert(contentlist(&cs, in, CWORLD) == 0);
	assert(cs.n == 2);
	assert(!strcmp(cs.v[0].file, "WorldNew"));
	assert(!strcmp(cs.v[0].name, "WorldNew"));
	assert(cs.v[0].mtime == 2000);
	assert(!strcmp(cs.v[1].file, "WorldOld"));
	assert(cs.v[1].mtime == 1000);
	c = findc(&cs, "WorldOld");
	assert(c && contenttoggle(in, CWORLD, c) == 0);
	contentsfree(&cs);
	assert(contentlist(&cs, in, CWORLD) == 0);
	c = findc(&cs, "WorldOld.disabled");
	assert(c && c->enabled == 0 && !strcmp(c->name, "WorldOld"));
	assert(contenttoggle(in, CWORLD, c) == 0);
	contentsfree(&cs);

	/* add world directory */
	stage = strfmt("%s/MyWorld/level.dat", dir);
	assert(writefile(stage, "lvl", 3, 0644) == 0);
	free(stage);
	stage = strfmt("%s/MyWorld", dir);
	assert(contentadd(in, CWORLD, stage) == 0);
	free(stage);
	p = strfmt("%s/MyWorld/level.dat", saves);
	assert(exists(p));
	free(p);

	stage = strfmt("%s/BadWorld/file", dir);
	assert(writefile(stage, "x", 1, 0644) == 0);
	p = strfmt("%s/BadWorld", dir);
	assert(contentadd(in, CWORLD, p) == -1);
	zip = strfmt("%s/BadWorld", saves);
	assert(!exists(zip));
	free(zip);
	free(p);
	free(stage);

	/* an existing world must survive contentadd of a directory */
	stage = strfmt("%s/WorldOld/level.dat", dir);
	assert(writefile(stage, "new", 3, 0644) == 0);
	free(stage);
	stage = strfmt("%s/WorldOld", dir);
	assert(contentadd(in, CWORLD, stage) == -1);
	free(stage);
	p = strfmt("%s/WorldOld/level.dat", saves);
	v = readfile(p, NULL);
	assert(v && !strcmp(v, "lvl"));
	free(v);
	free(p);

	/* ... and of a zip with the same name */
	stage = strfmt("%s/zipover/level.dat", dir);
	assert(writefile(stage, "zip", 3, 0644) == 0);
	free(stage);
	stage = strfmt("%s/zipover", dir);
	zip = strfmt("%s/WorldOld.zip", dir);
	assert(zipdir(zip, stage, "", NULL) == 0);
	free(stage);
	assert(contentadd(in, CWORLD, zip) == -1);
	free(zip);
	p = strfmt("%s/WorldOld/level.dat", saves);
	v = readfile(p, NULL);
	assert(v && !strcmp(v, "lvl"));
	free(v);
	free(p);
	p = strfmt("%s/WorldOld.zip", saves);
	assert(!exists(p));
	free(p);

	/* add root-layout world zip */
	stage = strfmt("%s/wzstage/level.dat", dir);
	assert(writefile(stage, "lvl", 3, 0644) == 0);
	p = strfmt("%s/wzstage", dir);
	zip = strfmt("%s/WorldZip.zip", dir);
	assert(zipdir(zip, p, "", NULL) == 0);
	free(p);
	free(stage);
	assert(contentadd(in, CWORLD, zip) == 0);
	free(zip);
	p = strfmt("%s/WorldZip/level.dat", saves);
	assert(exists(p));
	free(p);

	/* add world zip with a top-level folder */
	stage = strfmt("%s/tzstage/TopWorld/level.dat", dir);
	assert(writefile(stage, "lvl", 3, 0644) == 0);
	p = strfmt("%s/tzstage", dir);
	zip = strfmt("%s/Top.zip", dir);
	assert(zipdir(zip, p, "", NULL) == 0);
	free(p);
	free(stage);
	assert(contentadd(in, CWORLD, zip) == 0);
	free(zip);
	p = strfmt("%s/Top/level.dat", saves);
	assert(exists(p));
	free(p);
	p = strfmt("%s/Top/TopWorld", saves);
	assert(!exists(p));
	free(p);

	assert(contentlist(&cs, in, CWORLD) == 0);
	assert(cs.n == 5);
	assert(findc(&cs, "MyWorld") && findc(&cs, "WorldNew") &&
	       findc(&cs, "WorldOld") && findc(&cs, "WorldZip") &&
	       findc(&cs, "Top"));
	contentsfree(&cs);

	/* screenshots */
	shots = strfmt("%s/screenshots", game);
	p = strfmt("%s/a.png", shots);
	assert(writefile(p, "png", 3, 0644) == 0);
	setmtime(p, 1000);
	free(p);
	p = strfmt("%s/b.png", shots);
	assert(writefile(p, "png", 3, 0644) == 0);
	setmtime(p, 3000);
	free(p);
	p = strfmt("%s/c.txt", shots);
	assert(writefile(p, "x", 1, 0644) == 0);
	free(p);
	p = strfmt("%s/d.png", shots);
	assert(mkdirp(p) == 0);
	free(p);
	assert(contentlist(&cs, in, CSCREEN) == 0);
	assert(cs.n == 2);
	assert(!strcmp(cs.v[0].file, "b.png") && cs.v[0].mtime == 3000);
	assert(!strcmp(cs.v[1].file, "a.png") && cs.v[1].mtime == 1000);
	c = findc(&cs, "a.png");
	assert(c && contentdelete(in, CSCREEN, c) == 0);
	contentsfree(&cs);
	p = strfmt("%s/a.png", shots);
	assert(!exists(p));
	free(p);

	p = strfmt("%s/shot.png", dir);
	assert(writefile(p, "png", 3, 0644) == 0);
	assert(contentadd(in, CSCREEN, p) == 0);
	free(p);
	p = strfmt("%s/shot.png", shots);
	assert(exists(p));
	free(p);

	/* no level.dat for world dir leaves nothing behind */
	p = strfmt("%s/MyBad", saves);
	assert(!exists(p));
	free(p);

	assert(contentlist(&cs, in, CRESOURCE) == 0);
	assert(cs.n >= 2);
	contentsfree(&cs);
	free(saves);
	free(shots);
	(void)st;
}

int
main(void)
{
	char dir[] = "tmp/content.XXXXXX";
	char *game, *mods, *nogame;
	Inst in, in2;
	Contents cs = { NULL, 0 };

	assert(mkdirp("tmp") == 0);
	assert(mkdtemp(dir) != NULL);
	game = strfmt("%s/game", dir);
	assert(mkdirp(game) == 0);
	memset(&in, 0, sizeof in);
	in.id = "test";
	in.name = "test";
	in.dir = game;
	in.gamedir = game;

	assert(contentlist(&cs, &in, CMODS) == 0 && cs.n == 0);
	assert(contentlist(&cs, &in, CSCREEN) == 0 && cs.n == 0);
	contentsfree(&cs);

	mods = strfmt("%s/mods", game);
	testmods(dir, &in, mods);
	testpacks(dir, &in, game);
	testworlds(dir, &in, game);

	memset(&in2, 0, sizeof in2);
	nogame = strfmt("%s/nogame", dir);
	in2.dir = nogame;
	in2.gamedir = nogame;
	assert(contentlist(&cs, &in2, CMODS) == 0 && cs.n == 0);
	assert(contentlist(&cs, &in2, CWORLD) == 0 && cs.n == 0);
	contentsfree(&cs);
	assert(contentlist(&cs, &in, CLAST) == -1);
	assert(contentadd(&in, CLAST, dir) == -1);
	contentsfree(&cs);

	free(nogame);
	free(mods);
	free(game);
	assert(rmrf(dir) == 0);
	return 0;
}
