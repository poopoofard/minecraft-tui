/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "util.h"
#include "json.h"
#include "zip.h"
#include "inst.h"

static int
findidx(const Insts *is, const char *id)
{
	size_t i;

	for (i = 0; i < is->n; i++)
		if (!strcmp(is->v[i].id, id))
			return (int)i;
	return -1;
}

static int
grouphas(const char *group, const char *id)
{
	char *p = datapath("instgroups.json");
	Json *root, *g, *arr, *e;
	int ok = 0;

	root = jparsefile(p);
	free(p);
	if (!root)
		return 0;
	g = jget(jget(root, "groups"), group);
	arr = jget(g, "instances");
	if (arr && arr->type == JARR)
		jforeach(e, arr)
			if (e->type == JSTR && e->str &&
			    !strcmp(e->str, id))
				ok = 1;
	jfree(root);
	return ok;
}

static int
groupexists(const char *group)
{
	char *p = datapath("instgroups.json");
	Json *root;
	int ok;

	root = jparsefile(p);
	free(p);
	if (!root)
		return 0;
	ok = jget(jget(root, "groups"), group) != NULL;
	jfree(root);
	return ok;
}

static void
checkcfg(Inst *in, const char *key, const char *want)
{
	char *v = instget(in, key);

	assert(v && !strcmp(v, want));
	free(v);
}

static int
ziphas(const Strv *sv, const char *name)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (!strcmp(sv->v[i], name))
			return 1;
	return 0;
}

static int
zipprefix(const Strv *sv, const char *pre)
{
	size_t i, n = strlen(pre);

	for (i = 0; i < sv->n; i++)
		if (!strncmp(sv->v[i], pre, n))
			return 1;
	return 0;
}

static void
testloaders(void)
{
	assert(loaderbyuid("net.fabricmc.fabric-loader") == &loaders[0]);
	assert(loaderbyuid("org.quiltmc.quilt-loader") == &loaders[1]);
	assert(loaderbyuid("net.minecraftforge") == &loaders[2]);
	assert(loaderbyuid("net.neoforged") == &loaders[3]);
	assert(loaderbyuid(NULL) == NULL && loaderbyuid("x") == NULL);
	assert(loaderbyslug("fabric") == &loaders[0]);
	assert(loaderbyslug("quilt") == &loaders[1]);
	assert(loaderbyslug("forge") == &loaders[2]);
	assert(loaderbyslug("neoforge") == &loaders[3]);
	assert(loaderbyslug(NULL) == NULL && loaderbyslug("x") == NULL);
}

static void
testcreate(void)
{
	Inst a, b, u, c, d, e, bob, lt;
	char *p;
	Json *j, *comps, *comp;

	assert(instcreate(&a, "Alpha", "Group1", "1.20.1",
	                  "net.fabricmc.fabric-loader", "0.16.9") == 0);
	assert(!strcmp(a.id, "Alpha") && a.dir[0] == '/');
	assert(isdir(a.dir) && isdir(a.gamedir));
	assert(!strcmp(a.gamedir + strlen(a.dir), "/minecraft"));
	assert(!strcmp(a.name, "Alpha") && !strcmp(a.group, "Group1"));
	assert(!strcmp(a.mcver, "1.20.1"));
	assert(!strcmp(a.loader, "net.fabricmc.fabric-loader"));
	assert(!strcmp(a.loaderver, "0.16.9"));
	assert(a.played == 0 && a.lastplayed == 0);
	checkcfg(&a, "ConfigVersion", "1.3");
	checkcfg(&a, "InstanceType", "OneSix");
	checkcfg(&a, "name", "Alpha");
	checkcfg(&a, "iconKey", "default");
	p = strfmt("%s/mmc-pack.json", a.dir);
	j = jparsefile(p);
	free(p);
	assert(j && jnum(j, "formatVersion", 0) == 1);
	comps = jget(j, "components");
	assert(comps && comps->type == JARR && jlen(comps) == 2);
	comp = comps->child;
	assert(comp && comp->type == JOBJ);
	assert(!strcmp(jstr(comp, "uid"), "net.minecraft"));
	assert(!strcmp(jstr(comp, "version"), "1.20.1"));
	assert(jbool(comp, "important", 0) == 1);
	comp = comp->next;
	assert(comp && !strcmp(jstr(comp, "uid"),
	                       "net.fabricmc.fabric-loader"));
	assert(!strcmp(jstr(comp, "version"), "0.16.9"));
	jfree(j);

	assert(instcreate(&b, "Alpha", "Team", "1.19.4", NULL, NULL) == 0);
	assert(!strcmp(b.id, "Alpha-1"));
	assert(!strcmp(b.name, "Alpha") && !strcmp(b.group, "Team"));
	assert(!strcmp(b.mcver, "1.19.4"));
	assert(b.loader == NULL && b.loaderver == NULL);
	assert(grouphas("Team", "Alpha-1"));
	checkcfg(&b, "name", "Alpha");

	assert(instcreate(&u, "a/b\\c", NULL, "1.20", NULL, NULL) == 0);
	assert(u.id && safepath(u.id));
	assert(!strchr(u.id, '/') && !strchr(u.id, '\\') && u.id[0] != '.');

	assert(instcreate(&c, "Mia", "Group2", "1.20", NULL, NULL) == 0);
	assert(instcreate(&d, "Zed", "Group3", "1.20", NULL, NULL) == 0);
	assert(instcreate(&e, "Abe", "Group3", "1.20", NULL, NULL) == 0);
	assert(instcreate(&bob, "Bob", NULL, "1.20", NULL, NULL) == 0);
	assert(instcreate(&lt, "LinkTarget", NULL, "1.20", NULL, NULL) == 0);
	p = datapath("instances/LinkAlias");
	assert(symlink(lt.dir, p) == 0);
	free(p);

	instfree(&a);
	instfree(&b);
	instfree(&u);
	instfree(&c);
	instfree(&d);
	instfree(&e);
	instfree(&bob);
	instfree(&lt);
}

static void
testlist(void)
{
	Insts is = { NULL, 0 };
	Inst x;
	char *p, *q, *cfg;
	char *v;
	const char *raw;
	int ia, ib, iu, imia, iz, iabe, ibob, ibroken, iold, ilegacy, ilink;

	p = datapath("instances/.hidden");
	mkdirp(p);
	free(p);
	p = datapath("instances/.hidden/instance.cfg");
	{
		const char *cfg = "[General]\nname=Hidden\n";
		writefile(p, cfg, strlen(cfg), 0644);
	}
	free(p);
	p = datapath("instances/nocfg");
	mkdirp(p);
	free(p);
	p = datapath("instances/afile");
	writefile(p, "x", 1, 0644);
	free(p);

	p = datapath("instances/Broken");
	mkdirp(p);
	q = strfmt("%s/instance.cfg", p);
	raw = "name=Broken\ntotalTimePlayed=75\nlastTimePlayed=123456\n";
	writefile(q, raw, strlen(raw), 0644);
	free(q);
	q = strfmt("%s/mmc-pack.json", p);
	writefile(q, "{bad", 4, 0644);
	free(q);
	free(p);

	p = datapath("instances/Old");
	mkdirp(p);
	q = strfmt("%s/instance.cfg", p);
	raw = "name=Old Name\ntotalTimePlayed=42\nlastTimePlayed=43\n";
	writefile(q, raw, strlen(raw), 0644);
	free(q);
	free(p);
	p = datapath("instances/Legacy");
	mkdirp(p);
	q = strfmt("%s/.minecraft", p);
	mkdirp(q);
	free(q);
	q = strfmt("%s/instance.cfg", p);
	writefile(q, "[General]\nname=Legacy\n", 22, 0644);
	free(q);
	free(p);

	assert(instlist(&is) == 0);
	/* created: Alpha, Alpha-1, a/b\c.., Mia, Zed, Abe, Bob, LinkTarget,
	 * a/b\c..? no: Alpha, Alpha-1, a/b\c.., Mia, Zed, Abe, Bob,
	 * LinkTarget, LinkAlias, Broken, Old, Legacy = 12 */
	assert(is.n == 12);
	ia = findidx(&is, "Alpha");
	ib = findidx(&is, "Alpha-1");
	iu = findidx(&is, "a-b-c");
	imia = findidx(&is, "Mia");
	iz = findidx(&is, "Zed");
	iabe = findidx(&is, "Abe");
	ibob = findidx(&is, "Bob");
	ibroken = findidx(&is, "Broken");
	iold = findidx(&is, "Old");
	ilegacy = findidx(&is, "Legacy");
	ilink = findidx(&is, "LinkAlias");
	assert(ia >= 0 && ib >= 0 && iu >= 0 && imia >= 0 && iz >= 0);
	assert(iabe >= 0 && ibob >= 0 && ibroken >= 0 && iold >= 0);
	assert(ilegacy >= 0 && ilink >= 0);
	assert(iu >= 0 && iu > ib);
	assert(findidx(&is, ".hidden") < 0);
	assert(findidx(&is, "nocfg") < 0);
	assert(findidx(&is, "afile") < 0);
	/* groups: Group1(Alpha), Group2(Mia), Group3(Abe,Zed), Team(Alpha-1) */
	assert(ia < imia && imia < iabe && iabe < iz && iz < ib);
	/* null group after grouped */
	assert(ib < ibob);
	assert(instload(&x, "Broken") == 0);
	assert(!strcmp(x.name, "Broken"));
	assert(x.mcver == NULL && x.loader == NULL && x.loaderver == NULL);
	assert(x.played == 75 && x.lastplayed == 123456);
	assert(!strcmp(x.gamedir + strlen(x.dir), "/minecraft"));
	instfree(&x);
	assert(instload(&x, "Old") == 0);
	assert(!strcmp(x.name, "Old Name"));
	assert(x.played == 42 && x.lastplayed == 43);
	assert(instset(&x, "notes", "legacy") == 0);
	v = instget(&x, "notes");
	assert(v && !strcmp(v, "legacy"));
	free(v);
	p = strfmt("%s/instance.cfg", x.dir);
	cfg = readfile(p, NULL);
	free(p);
	assert(cfg && !strstr(cfg, "[General]"));
	assert(strstr(cfg, "notes=legacy\n"));
	free(cfg);
	instfree(&x);
	assert(instload(&x, "Legacy") == 0);
	assert(hassuffix(x.gamedir, "/.minecraft"));
	instfree(&x);
	instsfree(&is);
	(void)ilegacy;
	(void)ilink;
}

static void
testcfg(void)
{
	Inst c, br, m;
	char *p, *q, *v, *raw;
	size_t i;
	static const char *vals[] = {
		"plain value",
		"a;b,c=d\"e",
		"  padded  ",
		"back\\slash",
		"line1\nline2\tend\r!",
		"",
		"\x01\x1f\x7f",
		"caf\xc3\xa9"
	};

	assert(instload(&c, "Mia") == 0);
	p = strfmt("%s/instance.cfg", c.dir);
	raw = readfile(p, NULL);
	q = strfmt("%s[UI]\nWindowWidth=800\nname=NotGeneral\n", raw);
	free(raw);
	assert(writefile(p, q, strlen(q), 0644) == 0);
	free(q);
	assert(instget(&c, "WindowWidth") == NULL);
	checkcfg(&c, "name", "Mia");
	for (i = 0; i < LEN(vals); i++) {
		char *k = strfmt("k%zu", i);

		assert(instset(&c, k, vals[i]) == 0);
		v = instget(&c, k);
		assert(v && !strcmp(v, vals[i]));
		free(v);
		free(k);
	}
	assert(instset(&c, "notes", "first") == 0);
	assert(instset(&c, "notes", "second") == 0);
	checkcfg(&c, "notes", "second");
	assert(instset(&c, "notes", NULL) == 0);
	assert(instget(&c, "notes") == NULL);
	raw = readfile(p, NULL);
	free(p);
	assert(raw);
	assert(strstr(raw, "notes=first") == NULL);
	assert(strstr(raw, "name=NotGeneral"));
	{
		char *a = strstr(raw, "k0=");
		char *b = strstr(raw, "[UI]");

		assert(a && b && a < b);
	}
	free(raw);
	assert(instset(&c, "sp", "  x  ") == 0);
	checkcfg(&c, "sp", "  x  ");
	p = strfmt("%s/instance.cfg", c.dir);
	raw = readfile(p, NULL);
	free(p);
	assert(raw && strstr(raw, "sp=\"  x  \"\n"));
	free(raw);
	assert(instset(&c, "nl", "a\nb\tc\\d\"e") == 0);
	checkcfg(&c, "nl", "a\nb\tc\\d\"e");
	assert(instset(&c, "empty", "") == 0);
	checkcfg(&c, "empty", "");
	assert(instset(&c, "empty", NULL) == 0);
	assert(instget(&c, "empty") == NULL);
	instfree(&c);

	assert(instload(&br, "Broken") == 0);
	assert(instset(&br, "notes", "x") == 0);
	checkcfg(&br, "notes", "x");
	instfree(&br);

	/* raw QSettings parsing */
	p = datapath("instances/parse");
	mkdirp(p);
	q = strfmt("%s/instance.cfg", p);
	free(p);
	{
		const char *cfgtext =
			"[General]\nConfigVersion=1.3\nInstanceType=OneSix\n"
			"name=\"A\\x0042C\"\n"
			"v=\"caf\\x00e9\"\n"
			"semi=\"a;b\"\n"
			"spaces=\"  pad  \"\n"
			"hex=\"x\\x0001y\"\n"
			"sur=\"\\xd83d\\xde00\"\n"
			"crlf=win\r\n"
			"path=C:\\\\mods\n";

		writefile(q, cfgtext, strlen(cfgtext), 0644);
	}
	assert(instload(&m, "parse") == 0);
	assert(!strcmp(m.name, "ABC"));
	checkcfg(&m, "v", "caf\xc3\xa9");
	checkcfg(&m, "semi", "a;b");
	checkcfg(&m, "spaces", "  pad  ");
	checkcfg(&m, "hex", "x\001y");
	checkcfg(&m, "sur", "\xf0\x9f\x98\x80");
	checkcfg(&m, "crlf", "win");
	checkcfg(&m, "path", "C:\\mods");
	instfree(&m);
	free(q);
}

static void
testpack(void)
{
	Inst ver, r;
	char *p;
	Json *j, *comps, *comp;
	const char *json =
		"{\"components\":["
		"{\"uid\":\"net.minecraft\",\"version\":\"1.19\","
		"\"cachedName\":\"old\"},"
		"{\"uid\":\"net.fabricmc.fabric-loader\",\"version\":\"0.14\"},"
		"{\"uid\":\"org.lwjgl3\",\"version\":\"3.3.1\","
		"\"dependencyOnly\":true},"
		"{\"uid\":\"com.example.extra\",\"version\":\"7\","
		"\"foo\":\"bar\"},"
		"{\"uid\":\"com.example.dep\",\"version\":\"2\","
		"\"dependencyOnly\":true}],\"formatVersion\":1}";

	assert(instcreate(&ver, "VersionTest", NULL, "1.18",
	                  "net.fabricmc.fabric-loader", "0.14") == 0);
	p = strfmt("%s/mmc-pack.json", ver.dir);
	writefile(p, json, strlen(json), 0644);
	instfree(&ver);
	assert(instload(&ver, "VersionTest") == 0);
	assert(!strcmp(ver.mcver, "1.19"));
	assert(!strcmp(ver.loader, "net.fabricmc.fabric-loader"));
	assert(!strcmp(ver.loaderver, "0.14"));
	assert(instsetversion(&ver, "1.20.4", "quilt", "0.20.0") == 0);
	assert(!strcmp(ver.mcver, "1.20.4"));
	assert(!strcmp(ver.loader, "org.quiltmc.quilt-loader"));
	assert(!strcmp(ver.loaderver, "0.20.0"));
	j = jparsefile(p);
	assert(j && jlen(jget(j, "components")) == 3);
	comps = jget(j, "components");
	comp = comps->child;
	assert(!strcmp(jstr(comp, "uid"), "net.minecraft"));
	assert(!strcmp(jstr(comp, "version"), "1.20.4"));
	assert(jbool(comp, "important", 0) == 1);
	comp = comp->next;
	assert(!strcmp(jstr(comp, "uid"), "org.quiltmc.quilt-loader"));
	assert(!strcmp(jstr(comp, "version"), "0.20.0"));
	comp = comp->next;
	assert(!strcmp(jstr(comp, "uid"), "com.example.extra"));
	assert(!strcmp(jstr(comp, "foo"), "bar"));
	jfree(j);
	assert(instload(&r, "VersionTest") == 0);
	assert(!strcmp(r.mcver, "1.20.4"));
	assert(!strcmp(r.loader, "org.quiltmc.quilt-loader"));
	instfree(&r);
	assert(instsetversion(&ver, "1.20.4", NULL, NULL) == 0);
	assert(ver.loader == NULL && ver.loaderver == NULL);
	j = jparsefile(p);
	comps = jget(j, "components");
	assert(jlen(comps) == 2);
	assert(!strcmp(jstr(comps->child, "uid"), "net.minecraft"));
	assert(!strcmp(jstr(comps->child->next, "uid"), "com.example.extra"));
	jfree(j);
	free(p);
	assert(instsetversion(&ver, "1.20.4", "nope", "1") == -1);
	instfree(&ver);
}

static void
testcopy(void)
{
	Inst a, cp;
	char *p, *v;

	assert(instload(&a, "Alpha") == 0);
	assert(instset(&a, "totalTimePlayed", "123") == 0);
	assert(instset(&a, "lastTimePlayed", "456") == 0);
	assert(instset(&a, "lastLaunchTime", "789") == 0);
	p = strfmt("%s/mctui.pid", a.dir);
	writefile(p, "1", 1, 0644);
	free(p);
	p = strfmt("%s/mctui.log", a.dir);
	writefile(p, "x", 1, 0644);
	free(p);
	p = strfmt("%s/mods/mod.dat", a.gamedir);
	writefile(p, "m", 1, 0644);
	free(p);
	p = strfmt("%s/logs/latest.log", a.gamedir);
	writefile(p, "l", 1, 0644);
	free(p);
	assert(instcopy(&a, "Alpha Copy") == 0);
	assert(instload(&cp, "Alpha Copy") == 0);
	assert(!strcmp(cp.id, "Alpha Copy"));
	assert(!strcmp(cp.name, "Alpha Copy"));
	assert(!strcmp(cp.group, "Group1"));
	assert(cp.played == 0 && cp.lastplayed == 0);
	assert(instget(&cp, "totalTimePlayed") == NULL);
	assert(instget(&cp, "lastTimePlayed") == NULL);
	assert(instget(&cp, "lastLaunchTime") == NULL);
	p = strfmt("%s/mctui.pid", cp.dir);
	assert(!exists(p));
	free(p);
	p = strfmt("%s/mctui.log", cp.dir);
	assert(!exists(p));
	free(p);
	p = strfmt("%s/mods/mod.dat", cp.gamedir);
	assert(exists(p));
	free(p);
	p = strfmt("%s/logs/latest.log", cp.gamedir);
	assert(exists(p));
	free(p);
	p = strfmt("%s/mctui.pid", a.dir);
	assert(exists(p));
	free(p);
	v = instget(&a, "totalTimePlayed");
	assert(v && !strcmp(v, "123"));
	free(v);
	assert(grouphas("Group1", a.id) && grouphas("Group1", cp.id));
	assert(instdelete(&cp) == 0);
	assert(!exists(cp.dir));
	assert(grouphas("Group1", a.id) && !grouphas("Group1", cp.id));
	instfree(&cp);
	instfree(&a);
}

static void
testgroups(void)
{
	Inst b, sh1, sh2;

	assert(instload(&b, "Alpha-1") == 0);
	assert(instrename(&b, "Alpha Renamed") == 0);
	assert(!strcmp(b.name, "Alpha Renamed"));
	assert(!strcmp(b.id, "Alpha-1"));
	checkcfg(&b, "name", "Alpha Renamed");
	assert(instrename(&b, NULL) == -1);
	assert(instsetgroup(&b, "Moved") == 0);
	assert(!strcmp(b.group, "Moved"));
	assert(grouphas("Moved", "Alpha-1"));
	assert(!groupexists("Team"));
	assert(instsetgroup(&b, NULL) == 0);
	assert(b.group == NULL && !groupexists("Moved"));
	assert(instcreate(&sh1, "SharedOne", "Shared", "1.20", NULL, NULL) == 0);
	assert(instcreate(&sh2, "SharedTwo", "Shared", "1.20", NULL, NULL) == 0);
	assert(grouphas("Shared", sh1.id) && grouphas("Shared", sh2.id));
	assert(instsetgroup(&sh1, "Other") == 0);
	assert(grouphas("Shared", sh2.id) && !grouphas("Shared", sh1.id));
	assert(instsetgroup(&sh2, NULL) == 0);
	assert(!groupexists("Shared") && grouphas("Other", sh1.id));
	assert(instsetgroup(&sh1, "") == 0);
	assert(!groupexists("Other"));
	instfree(&b);
	instfree(&sh1);
	instfree(&sh2);
}

static void
testdelete(char *dir)
{
	Inst la, delg, fake;
	char *p, *o, *keep, *out;
	struct stat st;

	assert(instload(&la, "LinkAlias") == 0);
	assert(instdelete(&la) == 0);
	p = datapath("instances/LinkAlias");
	assert(lstat(p, &st) < 0 && errno == ENOENT);
	free(p);
	instfree(&la);
	p = datapath("instances/LinkTarget");
	assert(isdir(p));
	free(p);

	assert(instcreate(&delg, "DeleteMe", "DeleteGroup", "1.20",
	                  NULL, NULL) == 0);
	assert(grouphas("DeleteGroup", delg.id));
	p = strdup(delg.dir);
	assert(instdelete(&delg) == 0);
	assert(!exists(p));
	free(p);
	assert(!groupexists("DeleteGroup"));
	instfree(&delg);

	o = strfmt("%s/outside", dir);
	mkdirp(o);
	keep = strfmt("%s/keep", o);
	writefile(keep, "k", 1, 0644);
	memset(&fake, 0, sizeof fake);
	fake.id = "Alpha";
	fake.dir = o;
	assert(instdelete(&fake) == -1);
	assert(exists(keep));
	out = strfmt("%s/instances/../../outside", datadir);
	memset(&fake, 0, sizeof fake);
	fake.id = "Alpha";
	fake.dir = out;
	assert(instdelete(&fake) == -1);
	assert(exists(keep));
	free(out);
	memset(&fake, 0, sizeof fake);
	fake.id = "../outside";
	fake.dir = o;
	assert(instdelete(&fake) == -1);
	assert(exists(keep));
	free(keep);
	free(o);
}

static void
testexport(char *dir)
{
	Inst exp, im, im1, im2, deep;
	char *p, *zip, *zip2, *stage, *bad, *raw, *cfg;
	Strv zl = { NULL, 0 };
	Insts is = { NULL, 0 };
	static const char *badkeys[] = {
		"PreLaunchCommand", "WrapperCommand", "PostExitCommand",
		"JavaPath", "OverrideCommands", "OverrideJavaLocation"
	};
	size_t i;

	assert(instcreate(&exp, "Export Me", NULL, "1.20.1",
	                  "net.fabricmc.fabric-loader", "0.16.9") == 0);
	assert(instset(&exp, "notes", "keep me") == 0);
	assert(instset(&exp, "PreLaunchCommand", "touch /tmp/pwn") == 0);
	assert(instset(&exp, "totalTimePlayed", "55") == 0);
	assert(instset(&exp, "lastTimePlayed", "66") == 0);
	p = strfmt("%s/mctui.pid", exp.dir);
	writefile(p, "1", 1, 0644);
	free(p);
	p = strfmt("%s/mctui.log", exp.dir);
	writefile(p, "x", 1, 0644);
	free(p);
	p = strfmt("%s/logs/root.log", exp.dir);
	writefile(p, "x", 1, 0644);
	free(p);
	p = strfmt("%s/extra.txt", exp.dir);
	writefile(p, "e", 1, 0644);
	free(p);
	p = strfmt("%s/mods/m.jar", exp.gamedir);
	writefile(p, "m", 1, 0644);
	free(p);
	p = strfmt("%s/config/c.txt", exp.gamedir);
	writefile(p, "c", 1, 0644);
	free(p);
	p = strfmt("%s/saves/W/level.dat", exp.gamedir);
	writefile(p, "l", 1, 0644);
	free(p);
	p = strfmt("%s/logs/latest.log", exp.gamedir);
	writefile(p, "l", 1, 0644);
	free(p);

	zip = strfmt("%s/export.zip", dir);
	assert(instexport(&exp, zip) == 0);
	assert(exists(zip));
	assert(ziplist(&zl, zip) == 0);
	assert(ziphas(&zl, "instance.cfg"));
	assert(ziphas(&zl, "mmc-pack.json"));
	assert(ziphas(&zl, "extra.txt"));
	assert(ziphas(&zl, "minecraft/mods/m.jar"));
	assert(ziphas(&zl, "minecraft/config/c.txt"));
	assert(ziphas(&zl, "minecraft/saves/W/level.dat"));
	assert(!ziphas(&zl, "mctui.pid"));
	assert(!ziphas(&zl, "mctui.log"));
	assert(!zipprefix(&zl, "logs/"));
	assert(!zipprefix(&zl, "minecraft/logs/"));
	strvfree(&zl);

	assert(instimport(zip, "Imported") == 0);
	assert(instload(&im, "Imported") == 0);
	assert(!strcmp(im.name, "Imported"));
	assert(instget(&im, "PreLaunchCommand") == NULL);
	checkcfg(&im, "notes", "keep me");
	assert(im.played == 55 && im.lastplayed == 66);
	assert(!strcmp(im.mcver, "1.20.1"));
	p = strfmt("%s/minecraft/mods/m.jar", im.dir);
	assert(exists(p));
	free(p);
	p = strfmt("%s/minecraft/config/c.txt", im.dir);
	assert(exists(p));
	free(p);
	p = strfmt("%s/minecraft/saves/W/level.dat", im.dir);
	assert(exists(p));
	free(p);
	p = strfmt("%s/minecraft/logs/latest.log", im.dir);
	assert(!exists(p));
	free(p);
	p = strfmt("%s/logs/root.log", im.dir);
	assert(!exists(p));
	free(p);
	p = strfmt("%s/mctui.pid", im.dir);
	assert(!exists(p));
	free(p);
	instfree(&im);
	assert(instimport(zip, "Imported") == 0);
	assert(instload(&im1, "Imported-1") == 0);
	assert(!strcmp(im1.name, "Imported"));
	instfree(&im1);
	assert(instdelete(&exp) == 0);
	instfree(&exp);
	assert(instimport(zip, NULL) == 0);
	assert(instload(&im2, "Export Me") == 0);
	assert(!strcmp(im2.name, "Export Me"));
	assert(instget(&im2, "PreLaunchCommand") == NULL);
	instfree(&im2);

	/* one dir deep + all command keys stripped */
	stage = strfmt("%s/stage", dir);
	p = strfmt("%s/Inner", stage);
	mkdirp(p);
	free(p);
	cfg = strfmt("%s/Inner/instance.cfg", stage);
	raw = "[General]\nConfigVersion=1.3\nInstanceType=OneSix\n"
	      "name=\"Deep Pack\"\niconKey=default\n"
	      "PreLaunchCommand=x\nWrapperCommand=y\nPostExitCommand=z\n"
	      "JavaPath=/bad/java\nOverrideCommands=true\n"
	      "OverrideJavaLocation=true\nnotes=keepme\n";
	writefile(cfg, raw, strlen(raw), 0644);
	free(cfg);
	cfg = strfmt("%s/Inner/mmc-pack.json", stage);
	raw = "{\"components\":[{\"uid\":\"net.minecraft\","
	      "\"version\":\"1.20.2\"}],\"formatVersion\":1}";
	writefile(cfg, raw, strlen(raw), 0644);
	free(cfg);
	cfg = strfmt("%s/Inner/minecraft/mods/y.jar", stage);
	writefile(cfg, "y", 1, 0644);
	free(cfg);
	zip2 = strfmt("%s/deep.zip", dir);
	assert(zipdir(zip2, stage, "", NULL) == 0);
	assert(instimport(zip2, NULL) == 0);
	assert(instload(&deep, "Deep Pack") == 0);
	assert(!strcmp(deep.name, "Deep Pack"));
	assert(!strcmp(deep.mcver, "1.20.2"));
	for (i = 0; i < LEN(badkeys); i++)
		assert(instget(&deep, badkeys[i]) == NULL);
	checkcfg(&deep, "notes", "keepme");
	p = strfmt("%s/minecraft/mods/y.jar", deep.dir);
	assert(exists(p));
	free(p);
	p = strfmt("%s/Inner", deep.dir);
	assert(!exists(p));
	free(p);
	instfree(&deep);

	/* bad zip fails and leaves no temp dirs */
	bad = strfmt("%s/bad.zip", dir);
	writefile(bad, "not a zip", 9, 0644);
	assert(instimport(bad, "Bad") == -1);
	assert(instlist(&is) == 0);
	for (i = 0; i < is.n; i++)
		assert(strncmp(is.v[i].id, ".import-", 8) != 0);
	instsfree(&is);
	free(bad);
	free(zip2);
	free(zip);
	free(stage);
}

int
main(void)
{
	char dir[] = "tmp/inst.XXXXXX";

	assert(mkdirp("tmp") == 0);
	assert(mkdtemp(dir) != NULL);
	assert(initdirs(dir) == 0);

	testloaders();
	testcreate();
	testlist();
	testcfg();
	testpack();
	testcopy();
	testgroups();
	testdelete(dir);
	testexport(dir);

	assert(rmrf(dir) == 0);
	free(datadir);
	datadir = NULL;
	return 0;
}
