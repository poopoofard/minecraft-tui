/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <errno.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#ifdef __SANITIZE_ADDRESS__
#endif
static int
findidx(const Insts *is, const char *id)
{
	size_t i;
	for (i = 0; i < is->n; i++)
		if (streq(is->v[i].id, id))
			return (int)i;
	return -1;
}
static int
findname(const Insts *is, const char *name)
{
	size_t i;
	for (i = 0; i < is->n; i++)
		if (streq(is->v[i].name, name))
			return (int)i;
	return -1;
}
static void
importname(const char *dir, const char *zipname, const char *name)
{
	Inst st = { .dir = strfmt("%s/instage", dir) };
	char *zip = strfmt("%s/%s", dir, zipname);

	rmrf(st.dir);
	mkdirs(st.dir);
	instset(&st, "name", name);
	zipdir(zip, st.dir, NULL);
	rmrf(st.dir);
	instimport(zip);
}
static Json *
groupobj(const char *group)
{
	return jget(jget(jload(datapath("instgroups.json")), "groups"), group);
}
static int
grouphas(const char *group, const char *id)
{
	Json *e;
	jforeach(e, jget(groupobj(group), "instances"))
		if (e->type == JSTR && streq(e->str, id))
			return 1;
	return 0;
}
static void
checkcfg(const Inst *in, const char *key, const char *want)
{
	char *v = instget(in, key);
	CHECK(v && streq(v, want));
}
static int
ziphas(const char *zip, const char *name)
{
	return zipread(zip, name) != NULL;
}
int
main(void)
{
	char dir[] = "tmp/inst.XXXXXX";
	static const char *const vals[] = {
		"plain value", "a;b,c=d\"e", "  padded  ", "back\\slash",
		"line1\nline2\tend\r!", "\x01\x1f\x7f", "caf\xc3\xa9", "\xf0\x9f\x98\x80"
	};
	static const char *const badkeys[] = {
		"PreLaunchCommand", "WrapperCommand", "PostExitCommand",
		"JavaPath", "OverrideCommands", "OverrideJavaLocation"
	};
	Insts is = { 0 };
	Inst a, b, u, c, d, e, bob, lt, x, m, v, r, cp, sh1, sh2, la, fake;
	Inst ex, im, im1, im2, deep;
	char *p, *raw, *zip, *zip2, *stage, *bad;
	char longname[203], failname[201];
	Json *j, *comps;
	struct stat st;
	size_t i;
	int bi, wst;
	pid_t pid;
	mkdirs("tmp");
	CHECK(tempdir(dir));
	setenv("HOME", dir, 1); setenv("XDG_DATA_HOME", dir, 1); setenv("MCTUI_DIR", dir, 1);
	initdirs(dir);
	CHECK(loaderby("net.fabricmc.fabric-loader") == &loaders[0] &&
	      loaderby("net.neoforged") == &loaders[3]);
	CHECK(loaderby("quilt") == &loaders[1] && !loaderby(NULL) && !loaderby("x"));
	instcreate(&a, "Alpha", "1.20.1", loaderby("fabric"), "0.16.9");
	instsetgroup(&a, "Group1");
	CHECK(streq(a.id, "Alpha") && isdir(a.gamedir));
	CHECK(hassuffix(a.gamedir, "/minecraft") && streq(a.mcver, "1.20.1"));
	CHECK(a.loader == loaderby("fabric"));
	CHECK(streq(a.loaderver, "0.16.9") && !a.played);
	checkcfg(&a, "ConfigVersion", "1.3");
	checkcfg(&a, "InstanceType", "OneSix");
	checkcfg(&a, "iconKey", "default");
	j = jload(strfmt("%s/mmc-pack.json", a.dir));
	CHECK(j && jnum(j, "formatVersion") == 1);
	CHECK(jbool(jget(j, "components")->child, "important"));
	instcreate(&b, "Alpha", "1.19.4", NULL, NULL);
	instsetgroup(&b, "Team");
	CHECK(streq(b.id, "Alpha-1") && streq(b.name, "Alpha"));
	CHECK(!b.loader && !b.loaderver && grouphas("Team", "Alpha-1"));
	instcreate(&u, "a/b\\c", "1.20", NULL, NULL);
	CHECK(streq(u.id, "a-b-c"));
	TRY(instcreate(&c, "", "1.20", NULL, NULL)); CHECK(failed);
	instcreate(&c, "Mia", "1.20", NULL, NULL);
	instsetgroup(&c, "Group2");
	instcreate(&d, "Zed", "1.20", NULL, NULL);
	instsetgroup(&d, "Group3");
	instcreate(&e, "Abe", "1.20", NULL, NULL);
	instsetgroup(&e, "Group3");
	instcreate(&bob, "Bob", "1.20", NULL, NULL); instcreate(&lt, "LinkTarget", "1.20", NULL, NULL);
	CHECK(symlink(lt.dir, datapath("instances/LinkAlias")) == 0);
	raw = "name=Old Name\ntotalTimePlayed=42\nlastTimePlayed=43\n";
	mkdirs(datapath("instances/Old")); writefile(datapath("instances/Old/instance.cfg"), raw, strlen(raw), 0644);
	raw = "[General]\nname=Legacy\n";
	mkdirs(datapath("instances/Legacy/.minecraft")); writefile(datapath("instances/Legacy/instance.cfg"), raw, strlen(raw), 0644);
	raw = "[General]\nname=Hidden\n";
	mkdirs(datapath("instances/.hidden")); writefile(datapath("instances/.hidden/instance.cfg"), raw, strlen(raw), 0644);
	mkdirs(datapath("instances/nocfg"));
	writefile(datapath("instances/afile"), "x", 1, 0644);
	raw = "name=Broken\ntotalTimePlayed=75\nlastTimePlayed=123456\n";
	mkdirs(datapath("instances/Broken")); writefile(datapath("instances/Broken/instance.cfg"), raw, strlen(raw), 0644);
	writefile(datapath("instances/Broken/mmc-pack.json"), "{bad", 4, 0644);
	mkdirs(datapath("instances/Unread")); writefile(datapath("instances/Unread/instance.cfg"), raw, strlen(raw), 0644);
	chmod(datapath("instances/Unread"), 0);
	instlist(&is);
	CHECK(is.n == 12);
	CHECK(findidx(&is, ".hidden") < 0 && findidx(&is, "nocfg") < 0);
	CHECK(findidx(&is, "afile") < 0 && findidx(&is, "Unread") < 0);
	CHECK(findidx(&is, "Alpha") < findidx(&is, "Mia") &&
	      findidx(&is, "Mia") < findidx(&is, "Abe") &&
	      findidx(&is, "Abe") < findidx(&is, "Zed") &&
	      findidx(&is, "Zed") < findidx(&is, "Alpha-1") &&
	      findidx(&is, "Alpha-1") < findidx(&is, "Bob"));
	bi = findidx(&is, "Broken");
	CHECK(bi >= 0 && streq(is.v[bi].name, "Broken") && !is.v[bi].mcver &&
	      !is.v[bi].loader && is.v[bi].played == 75);
	instload(&x, "Old");
	CHECK(streq(x.name, "Old Name"));
	instset(&x, "notes", "legacy");
	raw = readfile(strfmt("%s/instance.cfg", x.dir), NULL);
	CHECK(raw && strstr(raw, "name=Old Name") && streq(instget(&x, "notes"), "legacy"));
	instload(&x, "Legacy");
	CHECK(hassuffix(x.gamedir, "/.minecraft"));
	TRY(instload(&x, "../Legacy")); CHECK(failed);
	instload(&c, "Mia");
	p = strfmt("%s/instance.cfg", c.dir);
	raw = strfmt("%s[UI]\nWindowWidth=800\nname=NotGeneral\n", readfile(p, NULL));
	writefile(p, raw, strlen(raw), 0644);
	CHECK(!instget(&c, "WindowWidth"));
	checkcfg(&c, "name", "Mia");
	for (i = 0; i < LEN(vals); i++) {
		char *k = strfmt("k%zu", i);
		instset(&c, k, vals[i]);
		checkcfg(&c, k, vals[i]);
	}
	instset(&c, "notes", "first");
	instset(&c, "notes", "second");
	checkcfg(&c, "notes", "second");
	instset(&c, "notes", NULL);
	CHECK(!instget(&c, "notes"));
	instset(&c, "empty", "x");
	instset(&c, "empty", "");
	CHECK(!instget(&c, "empty"));
	instset(&c, "sp", "  x  ");
	raw = readfile(p, NULL);
	CHECK(strstr(raw, "sp=\"  x  \"\n") && strstr(raw, "[UI]"));
	CHECK(strstr(raw, "k0=") < strstr(raw, "[UI]"));
	CHECK(strstr(raw, "caf\xc3\xa9") || strstr(raw, "caf\\x00e9"));
	CHECK(strstr(raw, "\xf0\x9f\x98\x80") || strstr(raw, "\\xd83d\\xde00"));
	instset(&c, "nl", "a\nb\tc\\d\"e");
	checkcfg(&c, "nl", "a\nb\tc\\d\"e");
	instset(&c, "t", "true");
	CHECK(insttrue(&c, "t") && !insttrue(&c, "missing"));
	mkdirs(datapath("instances/parse"));
	p = datapath("instances/parse/instance.cfg");
	raw = "[General]\nConfigVersion=1.3\nInstanceType=OneSix\n"
	      "name=\"A\\x0042C\"\nv=\"caf\\x00e9\"\nsemi=\"a;b\"\n"
	      "spaces=\"  pad  \"\nhex=\"x\\x0001y\"\n"
	      "trail=  tail  \nendbs=abc\\\nendx=\\x\n41=tail\n"
	      "sur=\"\\xd83d\\xde00\"\ncrlf=win\r\npath=C:\\\\mods\n"
	      "dup=first\ndup=second\n[UI]\nWindowWidth=800\nname=NotGeneral\n";
	writefile(p, raw, strlen(raw), 0644);
	instload(&m, "parse");
	CHECK(streq(m.name, "ABC"));
	checkcfg(&m, "v", "caf\xc3\xa9");
	checkcfg(&m, "semi", "a;b");
	checkcfg(&m, "spaces", "  pad  ");
	checkcfg(&m, "hex", "x\001y");
	checkcfg(&m, "trail", "tail");
	checkcfg(&m, "endbs", "abc\\");
	checkcfg(&m, "endx", "x");
	checkcfg(&m, "41", "tail");
	checkcfg(&m, "sur", "\xf0\x9f\x98\x80");
	checkcfg(&m, "crlf", "win");
	checkcfg(&m, "path", "C:\\mods");
	raw = instget(&m, "dup");
	CHECK(raw && (!strcmp(raw, "first") || !strcmp(raw, "second")));
	instset(&m, "dup", "one");
	raw = readfile(p, NULL);
	CHECK(!strstr(raw, "dup=first") && !strstr(raw, "dup=second"));
	checkcfg(&m, "dup", "one");
	instset(&m, "newkey", "z");
	raw = readfile(p, NULL);
	CHECK(strstr(raw, "newkey=") < strstr(raw, "[UI]"));
	checkcfg(&m, "newkey", "z");
	mkdirs(datapath("instances/qtcfg"));
	p = datapath("instances/qtcfg/instance.cfg");
	raw = "[UI]\nWindowWidth=800\n[general]\n"
	      "name=\"N; C\"\nat=@@home\nsemi=x;c\n";
	writefile(p, raw, strlen(raw), 0644);
	instload(&m, "qtcfg");
	CHECK(streq(m.name, "N; C"));
	checkcfg(&m, "name", "N; C");
	checkcfg(&m, "at", "@home");
	checkcfg(&m, "semi", "x;c");
	instset(&m, "at", "@home");
	raw = readfile(p, NULL);
	CHECK(raw && strstr(raw, "at=\"@@home\"\n") && !strstr(raw, "[General]"));
	{
		char *q = raw;
		int ng = 0;
		while ((q = strstr(q, "eneral]"))) { ng++; q++; }
		CHECK(ng == 1);
	}
	CHECK(strstr(raw, "[UI]") && strstr(raw, "WindowWidth=800"));
	checkcfg(&m, "at", "@home");
	checkcfg(&m, "name", "N; C");
	instcreate(&v, "VersionTest", "1.18", loaderby("fabric"), "0.14");
	p = strfmt("%s/mmc-pack.json", v.dir);
	raw = "{\"components\":["
	      "{\"uid\":\"net.minecraft\",\"version\":\"1.19\",\"cachedName\":\"old\"},"
	      "{\"uid\":\"net.fabricmc.fabric-loader\",\"version\":\"0.14\"},"
	      "{\"uid\":\"org.lwjgl3\",\"version\":\"3.3.1\"},"
	      "{\"uid\":\"com.example.extra\",\"version\":\"7\",\"foo\":\"bar\"},"
	      "{\"uid\":\"com.example.dep\",\"version\":\"2\",\"dependencyOnly\":true}],"
	      "\"formatVersion\":1}";
	writefile(p, raw, strlen(raw), 0644);
	instload(&v, "VersionTest");
	CHECK(streq(v.mcver, "1.19") && v.loader == loaderby("fabric"));
	instsetversion(&v, "1.20.4", loaderby("quilt"), "0.20.0");
	instload(&v, "VersionTest");
	CHECK(streq(v.mcver, "1.20.4") && v.loader == loaderby("quilt"));
	comps = jget(jload(p), "components");
	CHECK(comps && comps->child && streq(jstr(comps->child, "uid"), "net.minecraft"));
	CHECK(jbool(comps->child, "important"));
	CHECK(streq(jstr(comps->child->next, "uid"), "org.quiltmc.quilt-loader"));
	CHECK(streq(jstr(comps->child->next->next, "uid"), "com.example.extra"));
	CHECK(streq(jstr(comps->child->next->next, "foo"), "bar"));
	CHECK(!comps->child->next->next->next);
	instload(&r, "VersionTest");
	CHECK(r.loader == loaderby("quilt"));
	instsetversion(&v, "1.20.4", NULL, NULL);
	instload(&v, "VersionTest");
	CHECK(!v.loader && !v.loaderver);
	comps = jget(jload(p), "components");
	CHECK(comps && comps->child && comps->child->next &&
	      streq(jstr(comps->child->next, "uid"), "com.example.extra"));
	CHECK(!comps->child->next->next);
	instload(&a, "Alpha");
	instset(&a, "totalTimePlayed", "123"); instset(&a, "lastTimePlayed", "456"); instset(&a, "lastLaunchTime", "789");
	writefile(strfmt("%s/mctui.pid", a.dir), "1", 1, 0644);
	writefile(strfmt("%s/mctui.log", a.dir), "x", 1, 0644);
	writefile(strfmt("%s/mods/mod.dat", a.gamedir), "m", 1, 0644);
	writefile(strfmt("%s/logs/latest.log", a.gamedir), "l", 1, 0644);
	instcopy(&a, "Alpha Copy");
	instload(&cp, "Alpha Copy");
	CHECK(streq(cp.group, "Group1") && !cp.played);
	CHECK(!instget(&cp, "totalTimePlayed") && !instget(&cp, "lastLaunchTime"));
	CHECK(!exists(strfmt("%s/mctui.pid", cp.dir)) && !exists(strfmt("%s/mctui.log", cp.dir)));
	CHECK(exists(strfmt("%s/mods/mod.dat", cp.gamedir)));
	CHECK(exists(strfmt("%s/logs/latest.log", cp.gamedir)));
	CHECK(exists(strfmt("%s/mctui.pid", a.dir)));
	checkcfg(&a, "totalTimePlayed", "123");
	CHECK(grouphas("Group1", cp.id));
	instdelete(&cp);
	CHECK(!exists(cp.dir) && grouphas("Group1", a.id) && !grouphas("Group1", cp.id));
	instload(&b, "Alpha-1");
	instset(&b, "name", "Alpha Renamed");
	checkcfg(&b, "name", "Alpha Renamed");
	instsetgroup(&b, "Moved");
	CHECK(grouphas("Moved", "Alpha-1") && !groupobj("Team"));
	instload(&b, "Alpha-1");
	CHECK(streq(b.group, "Moved"));
	instsetgroup(&b, NULL);
	CHECK(!groupobj("Moved"));
	instload(&b, "Alpha-1");
	CHECK(!b.group);
	instcreate(&sh1, "SharedOne", "1.20", NULL, NULL);
	instsetgroup(&sh1, "Shared");
	instcreate(&sh2, "SharedTwo", "1.20", NULL, NULL);
	instsetgroup(&sh2, "Shared");
	instsetgroup(&sh1, "Other");
	CHECK(grouphas("Shared", sh2.id) && !grouphas("Shared", sh1.id));
	instsetgroup(&sh2, NULL);
	CHECK(!groupobj("Shared") && grouphas("Other", sh1.id));
	instsetgroup(&sh1, "");
	CHECK(!groupobj("Other"));
	raw = "{\"formatVersion\":1,\"groups\":[]}";
	writefile(datapath("instgroups.json"), raw, strlen(raw), 0644);
	instsetgroup(&sh1, "FixedA");
	CHECK(grouphas("FixedA", sh1.id));
	raw = "{\"formatVersion\":1,\"groups\":\"bad\"}";
	writefile(datapath("instgroups.json"), raw, strlen(raw), 0644);
	instsetgroup(&sh1, "FixedB");
	CHECK(grouphas("FixedB", sh1.id) && !groupobj("FixedA"));
	raw = "{\"formatVersion\":1,\"groups\":{"
	      "\"G1\":{\"hidden\":false,\"instances\":[\"Old\",\"Old\"]},"
	      "\"G2\":{\"hidden\":false,\"instances\":[\"Old\"]},"
	      "\"G3\":{\"hidden\":false,\"instances\":[\"OtherId\"]}}}";
	writefile(datapath("instgroups.json"), raw, strlen(raw), 0644);
	instload(&x, "Old");
	CHECK(streq(x.group, "G1") && streq(x.name, "Old Name"));
	instsetgroup(&x, "G4");
	CHECK(!groupobj("G1") && !groupobj("G2") && grouphas("G3", "OtherId") &&
	      grouphas("G4", "Old"));
	instload(&la, "LinkAlias");
	instcopy(&la, "Link Copy");
	CHECK(lstat(datapath("instances/Link Copy"), &st) == 0 && S_ISDIR(st.st_mode));
	CHECK(streq(instget(&la, "name"), la.name) && !streq(la.name, "Link Copy"));
	instload(&cp, "Link Copy");
	instdelete(&cp);
	instdelete(&la);
	CHECK(lstat(datapath("instances/LinkAlias"), &st) < 0 && errno == ENOENT);
	CHECK(isdir(datapath("instances/LinkTarget")));
	writefile(datapath("instgroups.json"), "{bad", 4, 0644);
	TRY(instsetgroup(&b, "Corrupt")); CHECK(failed);
	raw = readfile(datapath("instgroups.json"), NULL);
	CHECK(raw && streq(raw, "{bad"));
	TRY(instcreate(&fake, "CorruptNew", "1.20", NULL, NULL)); CHECK(failed);
	CHECK(!exists(datapath("instances/CorruptNew")) && !exists(datapath("instances/.new")));
	TRY(instcopy(&b, "Corrupt Copy")); CHECK(failed);
	CHECK(!exists(datapath("instances/Corrupt Copy")) && !exists(datapath("instances/.copy")));
	writefile(datapath("instgroups.json"), "[1]", 3, 0644);
	TRY(instsetgroup(&b, "Corrupt")); CHECK(failed);
	rmrf(datapath("instgroups.json"));
	instcreate(&ex, "Export Me", "1.20.1", loaderby("fabric"), "0.16.9");
	instset(&ex, "notes", "keep me");
	instset(&ex, "PreLaunchCommand", "touch /tmp/pwn");
	instset(&ex, "totalTimePlayed", "55");
	instset(&ex, "lastTimePlayed", "66");
	writefile(strfmt("%s/mctui.pid", ex.dir), "1", 1, 0644);
	writefile(strfmt("%s/mctui.log", ex.dir), "x", 1, 0644);
	writefile(strfmt("%s/logs/root.log", ex.dir), "x", 1, 0644);
	writefile(strfmt("%s/extra.txt", ex.dir), "e", 1, 0644);
	writefile(strfmt("%s/mods/m.jar", ex.gamedir), "m", 1, 0644);
	writefile(strfmt("%s/config/c.txt", ex.gamedir), "c", 1, 0644);
	writefile(strfmt("%s/saves/W/level.dat", ex.gamedir), "l", 1, 0644);
	writefile(strfmt("%s/logs/latest.log", ex.gamedir), "l", 1, 0644);
	zip = strfmt("%s/export.zip", dir);
	instexport(&ex, zip);
	CHECK(exists(zip) && ziphas(zip, "instance.cfg") && ziphas(zip, "mmc-pack.json"));
	CHECK(ziphas(zip, "extra.txt") && ziphas(zip, "minecraft/mods/m.jar"));
	CHECK(ziphas(zip, "minecraft/saves/W/level.dat"));
	CHECK(!ziphas(zip, "mctui.pid") && !ziphas(zip, "mctui.log"));
	CHECK(!ziphas(zip, "logs/root.log") && !ziphas(zip, "minecraft/logs/latest.log"));
	instimport(zip);
	instload(&im, "Export Me-1");
	CHECK(streq(im.name, "Export Me") && streq(im.mcver, "1.20.1"));
	CHECK(!instget(&im, "PreLaunchCommand") && im.played == 55);
	checkcfg(&im, "notes", "keep me");
	CHECK(exists(strfmt("%s/minecraft/mods/m.jar", im.dir)));
	CHECK(!exists(strfmt("%s/minecraft/logs/latest.log", im.dir)));
	CHECK(!exists(strfmt("%s/logs/root.log", im.dir)));
	CHECK(!exists(strfmt("%s/mctui.pid", im.dir)));
	instimport(zip);
	instload(&im1, "Export Me-2");
	CHECK(streq(im1.name, "Export Me"));
	instdelete(&ex);
	CHECK(!exists(ex.dir));
	instimport(zip);
	instload(&im2, "Export Me");
	CHECK(streq(im2.name, "Export Me") && !instget(&im2, "PreLaunchCommand"));
	TRY(instimport("")); CHECK(failed);
	stage = strfmt("%s/stage", dir);
	mkdirs(strfmt("%s/Inner", stage));
	raw = "[General]\nConfigVersion=1.3\nInstanceType=OneSix\n"
	      "name=\"Deep Pack\"\niconKey=default\n"
	      "PreLaunchCommand=a\nPreLaunchCommand=b\n"
	      "WrapperCommand=c\nPostExitCommand=d\n"
	      "JavaPath=/bad/one\nJavaPath=/bad/two\n"
	      "OverrideCommands=true\nOverrideJavaLocation=true\nnotes=keepme\n";
	writefile(strfmt("%s/Inner/instance.cfg", stage), raw, strlen(raw), 0644);
	raw = "{\"components\":[{\"uid\":\"net.minecraft\",\"version\":\"1.20.2\"}],"
	      "\"formatVersion\":1}";
	writefile(strfmt("%s/Inner/mmc-pack.json", stage), raw, strlen(raw), 0644);
	writefile(strfmt("%s/Inner/minecraft/mods/y.jar", stage), "y", 1, 0644);
	zip2 = strfmt("%s/deep.zip", dir);
	zipdir(zip2, stage, NULL);
	instimport(zip2);
	instload(&deep, "Deep Pack");
	CHECK(streq(deep.mcver, "1.20.2"));
	for (i = 0; i < LEN(badkeys); i++)
		CHECK(!instget(&deep, badkeys[i]));
	checkcfg(&deep, "notes", "keepme");
	CHECK(exists(strfmt("%s/minecraft/mods/y.jar", deep.dir)));
	CHECK(!exists(strfmt("%s/Inner", deep.dir)));
	raw = readfile(strfmt("%s/instance.cfg", deep.dir), NULL);
	CHECK(raw && !strstr(raw, "PreLaunchCommand") && !strstr(raw, "JavaPath"));
	CHECK(!strstr(raw, "WrapperCommand") && !strstr(raw, "PostExitCommand"));
	CHECK(!strstr(raw, "OverrideCommands") && !strstr(raw, "OverrideJavaLocation"));
	TRY(instimport(strfmt("%s/missing.zip", dir))); CHECK(failed);
	CHECK(!exists(datapath("instances/.import")));
	bad = strfmt("%s/bad.zip", dir);
	writefile(bad, "not a zip", 9, 0644);
	TRY(instimport(bad)); CHECK(failed);
	instimport(zip);
	instload(&im, "Export Me-3");
	CHECK(streq(im.name, "Export Me") && !exists(datapath("instances/.import")));
	importname(dir, "weird.zip", "a/b\\c..\x01\x1f\x7f");
	is = (Insts){ 0 };
	instlist(&is);
	bi = findname(&is, "a/b\\c..\x01\x1f\x7f");
	CHECK(bi >= 0 && streq(is.v[bi].id, "a-b-c..---") && safename(is.v[bi].id));
	importname(dir, "dot.zip", "../.hidden");
	is = (Insts){ 0 };
	instlist(&is);
	bi = findname(&is, "../.hidden");
	CHECK(bi >= 0 && safename(is.v[bi].id));
	longname[0] = '\0';
	for (i = 0; i < 99; i++)
		strcat(longname, "\xc3\xa9");
	strcat(longname, "\xf0\x9f\x98\x80");
	CHECK(strlen(longname) == 202);
	importname(dir, "utf8.zip", longname);
	is = (Insts){ 0 };
	instlist(&is);
	bi = findname(&is, longname);
	CHECK(bi >= 0 && strlen(is.v[bi].id) == 198 &&
	      !strncmp(is.v[bi].id, longname, 198) && safename(is.v[bi].id));
	memset(failname, 'F', 200);
	failname[200] = '\0';
	pid = fork();
	if (pid == 0) {
		struct rlimit rl = { 200, 200 };
		signal(SIGXFSZ, SIG_IGN);
		if (setrlimit(RLIMIT_FSIZE, &rl) < 0)
			_exit(2);
		TRY(instcreate(&fake, failname, "1.20", NULL, NULL));
		_exit(failed ? 0 : 1);
	}
	CHECK(pid > 0 && waitpid(pid, &wst, 0) == pid && WIFEXITED(wst) && WEXITSTATUS(wst) == 0);
	CHECK(!exists(datapath("instances/%s", failname)) && !exists(datapath("instances/.new")));
	instcreate(&fake, "After Fail", "1.20", NULL, NULL);
	CHECK(!exists(datapath("instances/.new")) && exists(fake.dir));
	pid = fork();
	if (pid == 0) {
		struct rlimit rl = { 0, 0 };
		signal(SIGXFSZ, SIG_IGN);
		if (setrlimit(RLIMIT_FSIZE, &rl) < 0)
			_exit(2);
		TRY(instcopy(&a, "Failed Copy"));
		_exit(failed ? 0 : 1);
	}
	CHECK(pid > 0 && waitpid(pid, &wst, 0) == pid && WIFEXITED(wst) && WEXITSTATUS(wst) == 0);
	CHECK(!exists(datapath("instances/Failed Copy")) && !exists(datapath("instances/.copy")));
	instcopy(&a, "Failed Copy");
	instload(&cp, "Failed Copy");
	CHECK(streq(cp.name, "Failed Copy") && exists(cp.dir) &&
	      !exists(datapath("instances/.copy")));
	is = (Insts){ 0 };
	instlist(&is);
	for (i = 0; i < is.n; i++)
		CHECK(strncmp(is.v[i].id, ".import", 7) != 0);
	chmod(datapath("instances/Unread"), 0755);
	rmrf(dir);
	CHECK(!exists(dir));
	return 0;
}
