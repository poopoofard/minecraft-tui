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
#include "auth.h"
#include "launch.h"

static const char *dummyhash =
    "0000000000000000000000000000000000000000000000000000000000000000";

static void
putfile(const char *path, const char *data, mode_t mode)
{
	assert(writefile(path, data, strlen(data), mode) == 0);
}

static Json *
mkartifact(const char *name, const char *rel, const char *data, const char *url)
{
	Json *lib, *dl, *art;
	char hex[41], *path;

	sha1buf(data, strlen(data), hex);
	path = datapath("libraries/%s", rel);
	assert(writefile(path, data, strlen(data), 0644) == 0);
	free(path);
	lib = jnew(JOBJ);
	if (name)
		jset(lib, "name", jnewstr(name));
	dl = jnew(JOBJ);
	art = jnew(JOBJ);
	jset(art, "path", jnewstr(rel));
	jset(art, "url", jnewstr(url));
	jset(art, "sha1", jnewstr(hex));
	jset(art, "size", jnewnum((double)strlen(data)));
	jset(dl, "artifact", art);
	jset(lib, "downloads", dl);
	return lib;
}

static void
mkcache(void)
{
	Json *root, *pkgs, *pkg, *idx, *vers, *v, *ver, *libs, *maj;
	Json *jargs, *tw, *tr, *req, *ai;
	char *path, hex[41], *idxdata;

	idxdata = "{\"objects\":{}}";
	sha1buf(idxdata, strlen(idxdata), hex);
	path = datapath("assets/indexes/testindex.json");
	putfile(path, idxdata, 0644);
	free(path);

	root = jnew(JOBJ);
	jset(root, "formatVersion", jnewnum(1));
	pkgs = jnew(JARR);
	pkg = jnew(JOBJ);
	jset(pkg, "name", jnewstr("Minecraft"));
	jset(pkg, "uid", jnewstr("net.minecraft"));
	jset(pkg, "sha256", jnewstr(dummyhash));
	jadd(pkgs, pkg);
	jset(root, "packages", pkgs);
	path = datapath("meta/index.json");
	assert(jwritefile(path, root, 0644) == 0);
	free(path);
	jfree(root);

	idx = jnew(JOBJ);
	jset(idx, "formatVersion", jnewnum(1));
	jset(idx, "name", jnewstr("Minecraft"));
	jset(idx, "uid", jnewstr("net.minecraft"));
	vers = jnew(JARR);
	v = jnew(JOBJ);
	jset(v, "version", jnewstr("1.20.1"));
	jset(v, "type", jnewstr("release"));
	jset(v, "releaseTime", jnewstr("2023-06-12T13:25:51+00:00"));
	jset(v, "recommended", jnewbool(1));
	jset(v, "sha256", jnewstr(dummyhash));
	jadd(vers, v);
	jset(idx, "versions", vers);
	path = datapath("meta/net.minecraft/index.json");
	assert(jwritefile(path, idx, 0644) == 0);
	free(path);
	jfree(idx);

	ver = jnew(JOBJ);
	jset(ver, "formatVersion", jnewnum(1));
	jset(ver, "uid", jnewstr("net.minecraft"));
	jset(ver, "name", jnewstr("Minecraft"));
	jset(ver, "version", jnewstr("1.20.1"));
	jset(ver, "type", jnewstr("release"));
	jset(ver, "releaseTime", jnewstr("2023-06-12T13:25:51+00:00"));
	jset(ver, "mainClass", jnewstr("net.minecraft.client.main.Main"));
	jset(ver, "minecraftArguments", jnewstr(
	    "--username ${auth_player_name} --session ${auth_session} "
	    "--accessToken ${auth_access_token} --uuid ${auth_uuid} "
	    "--userType ${user_type} --userProperties ${user_properties} "
	    "--vname ${version_name} --vtype ${version_type} "
	    "--gameDir ${game_directory} --assetsDir ${assets_root} "
	    "--assetIndex ${assets_index_name} --gameAssets ${game_assets} "
	    "--profile ${profile_name} --unknown ${no_such_variable}"));
	maj = jnew(JARR);
	jadd(maj, jnewnum(17));
	jset(ver, "compatibleJavaMajors", maj);
	jset(ver, "compatibleJavaName", jnewstr("java-runtime-gamma"));
	ai = jnew(JOBJ);
	jset(ai, "id", jnewstr("testindex"));
	jset(ai, "url", jnewstr("https://example.invalid/testindex.json"));
	jset(ai, "sha1", jnewstr(hex));
	jset(ai, "size", jnewnum((double)strlen(idxdata)));
	jset(ai, "totalSize", jnewnum(0));
	jset(ver, "assetIndex", ai);
	libs = jnew(JARR);
	jadd(libs, mkartifact("org.test:alpha:1.0",
	    "org/test/alpha/1.0/alpha-1.0.jar", "alpha",
	    "https://example.invalid/alpha.jar"));
	jadd(libs, mkartifact("org.test:beta:1.0",
	    "org/test/beta/1.0/beta-1.0.jar", "beta",
	    "https://example.invalid/beta.jar"));
	jset(ver, "libraries", libs);
	jset(ver, "mainJar", mkartifact("com.mojang:minecraft:1.20.1:client",
	    "com/mojang/minecraft/1.20.1/minecraft-1.20.1-client.jar",
	    "client", "https://example.invalid/client.jar"));
	jargs = jnew(JARR);
	jadd(jargs, jnewstr("-Dprofile.jvmarg=1"));
	jset(ver, "+jvmArgs", jargs);
	tw = jnew(JARR);
	jadd(tw, jnewstr("org.test.Tweaker"));
	jset(ver, "+tweakers", tw);
	tr = jnew(JARR);
	jadd(tr, jnewstr("feature:is_quick_play_singleplayer"));
	jadd(tr, jnewstr("feature:is_quick_play_multiplayer"));
	jset(ver, "+traits", tr);
	req = jnew(JARR);
	jset(ver, "requires", req);
	jset(ver, "order", jnewnum(-2));
	path = datapath("meta/net.minecraft/1.20.1.json");
	assert(jwritefile(path, ver, 0644) == 0);
	free(path);
	jfree(ver);
}

static const char *
nextarg(const Strv *sv, const char *key)
{
	size_t i;

	for (i = 0; i + 1 < sv->n; i++)
		if (!strcmp(sv->v[i], key))
			return sv->v[i + 1];
	return NULL;
}

static int
findarg(const Strv *sv, const char *arg)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (!strcmp(sv->v[i], arg))
			return (int)i;
	return -1;
}

static int
hasargsub(const Strv *sv, const char *sub)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (strstr(sv->v[i], sub))
			return 1;
	return 0;
}

static void
hasarg(const Strv *sv, const char *arg)
{
	assert(findarg(sv, arg) >= 0);
}

static void
noarg(const Strv *sv, const char *arg)
{
	assert(findarg(sv, arg) < 0);
}

static int
hasline(const char *buf, const char *line)
{
	size_t n;
	const char *p;

	n = strlen(line);
	p = buf;
	while ((p = strstr(p, line))) {
		if ((p == buf || p[-1] == '\n') &&
		    (p[n] == '\0' || p[n] == '\n'))
			return 1;
		p++;
	}
	return 0;
}

static void
waitgone(const Inst *in)
{
	int i;

	for (i = 0; i < 250; i++) {
		if (launchpid(in) == 0)
			return;
		usleep(20000);
	}
	assert(0 && "supervisor did not exit");
}

static void
checkargfile(const char *path, const Strv *argv)
{
	char *buf, *line, *nl;
	size_t i;

	buf = readfile(path, NULL);
	assert(buf != NULL);
	line = buf;
	i = 0;
	while (i + 1 < argv->n) {
		nl = strchr(line, '\n');
		assert(nl != NULL);
		*nl = '\0';
		assert(!strcmp(line, argv->v[i + 1]));
		line = nl + 1;
		i++;
	}
	assert(i + 1 == argv->n);
	assert(*line == '\0');
	free(buf);
}

static void
checkenv(const char *path, const Inst *in, const char *java)
{
	char *buf, *line;

	buf = readfile(path, NULL);
	assert(buf != NULL);
	line = strfmt("INST_NAME=%s", in->name);
	assert(hasline(buf, line));
	free(line);
	line = strfmt("INST_ID=%s", in->id);
	assert(hasline(buf, line));
	free(line);
	line = strfmt("INST_DIR=%s", in->dir);
	assert(hasline(buf, line));
	free(line);
	line = strfmt("INST_MC_DIR=%s", in->gamedir);
	assert(hasline(buf, line));
	free(line);
	line = strfmt("INST_JAVA=%s", java);
	assert(hasline(buf, line));
	free(line);
	free(buf);
}

static void
checkcwd(const char *path, const char *want)
{
	char *buf;
	size_t n;

	buf = readfile(path, NULL);
	assert(buf != NULL);
	n = strlen(buf);
	assert(n > 0 && buf[n - 1] == '\n');
	buf[n - 1] = '\0';
	assert(!strcmp(buf, want));
	free(buf);
}

static void
testargv(Inst *in, const char *java)
{
	static const char *uuid = "0123456789abcdef0123456789abcdef";
	Strv av = {0};
	Account a;
	const char *s;
	char *want, *assets, *cp, *natdir;

	memset(&a, 0, sizeof(a));
	a.type = AMSA;
	a.name = xstrdup("Steve");
	a.uuid = xstrdup(uuid);
	a.token = xstrdup("SECRETTOKEN");

	assert(launchargv(&av, in, &a, LONLINE, NULL, NULL) == 0);
	assert(av.n > 0);
	assert(!hasargsub(&av, "log4j.configurationFile"));
	assert(!strcmp(av.v[0], java));
	assert(!strcmp(av.v[1], "-Xms256m"));
	assert(!strcmp(av.v[2], "-Xmx1024m"));
	hasarg(&av, "-Duser.language=en");
	hasarg(&av, "-Dinst.jvm=1");
	hasarg(&av, "-Dinst.quoted=two words");
	assert(findarg(&av, "-Dinst.jvm=1") < findarg(&av, "-Dinst.quoted=two words"));
	assert(findarg(&av, "-Dinst.quoted=two words") <
	    findarg(&av, "-Dprofile.jvmarg=1"));
	hasarg(&av, "-Dprofile.jvmarg=1");
	natdir = strfmt("%s/natives", in->dir);
	want = strfmt("-Djava.library.path=%s", natdir);
	hasarg(&av, want);
	free(want);
	want = strfmt("-Djna.tmpdir=%s", natdir);
	hasarg(&av, want);
	free(want);
	want = strfmt("-Dorg.lwjgl.system.SharedLibraryExtractPath=%s", natdir);
	hasarg(&av, want);
	free(want);
	want = strfmt("-Dio.netty.native.workdir=%s", natdir);
	hasarg(&av, want);
	free(want);
	free(natdir);
	hasarg(&av, "-Dminecraft.launcher.brand=minecraft-tui");
	hasarg(&av, "-Dminecraft.launcher.version=" VERSION);
	assets = datapath("assets");
	cp = strfmt("%s/libraries/org/test/alpha/1.0/alpha-1.0.jar:"
	    "%s/libraries/org/test/beta/1.0/beta-1.0.jar:"
	    "%s/libraries/com/mojang/minecraft/1.20.1/"
	    "minecraft-1.20.1-client.jar", datadir, datadir, datadir);
	s = nextarg(&av, "-cp");
	assert(s && !strcmp(s, cp));
	free(cp);
	s = nextarg(&av, "net.minecraft.client.main.Main");
	assert(s != NULL);
	assert(!strcmp(s, "--username"));
	assert(!strcmp(nextarg(&av, "--username"), "Steve"));
	want = strfmt("token:SECRETTOKEN:%s", uuid);
	assert(!strcmp(nextarg(&av, "--session"), want));
	free(want);
	assert(!strcmp(nextarg(&av, "--accessToken"), "SECRETTOKEN"));
	assert(!strcmp(nextarg(&av, "--uuid"), uuid));
	assert(!strcmp(nextarg(&av, "--userType"), "msa"));
	assert(!strcmp(nextarg(&av, "--userProperties"), "{}"));
	assert(!strcmp(nextarg(&av, "--vname"), "1.20.1"));
	assert(!strcmp(nextarg(&av, "--vtype"), "release"));
	assert(!strcmp(nextarg(&av, "--gameDir"), in->gamedir));
	assert(!strcmp(nextarg(&av, "--assetsDir"), assets));
	assert(!strcmp(nextarg(&av, "--assetIndex"), "testindex"));
	assert(!strcmp(nextarg(&av, "--gameAssets"), assets));
	assert(!strcmp(nextarg(&av, "--profile"), in->name));
	assert(!strcmp(nextarg(&av, "--unknown"), ""));
	free(assets);
	assert(!strcmp(nextarg(&av, "--tweakClass"), "org.test.Tweaker"));
	assert(!strcmp(nextarg(&av, "--width"), "854"));
	assert(!strcmp(nextarg(&av, "--height"), "480"));
	assert(!strcmp(nextarg(&av, "--quickPlayMultiplayer"),
	    "play.example.com:25566"));
	noarg(&av, "--server");
	noarg(&av, "--port");
	noarg(&av, "--demo");
	strvfree(&av);

	/* explicit server overrides JoinServerOnLaunch */
	assert(launchargv(&av, in, &a, LONLINE, NULL, "other.example:12345") == 0);
	assert(!strcmp(nextarg(&av, "--quickPlayMultiplayer"),
	    "other.example:12345"));
	strvfree(&av);

	/* quick play singleplayer world */
	assert(launchargv(&av, in, &a, LONLINE, "My World", NULL) == 0);
	assert(!strcmp(nextarg(&av, "--quickPlaySingleplayer"), "My World"));
	strvfree(&av);

	/* offline mode: no token, legacy user type */
	assert(launchargv(&av, in, &a, LOFFLINE, NULL, NULL) == 0);
	assert(!strcmp(nextarg(&av, "--accessToken"), "0"));
	assert(!strcmp(nextarg(&av, "--userType"), "legacy"));
	want = strfmt("token:0:%s", uuid);
	assert(!strcmp(nextarg(&av, "--session"), want));
	free(want);
	strvfree(&av);

	/* demo mode without account */
	assert(launchargv(&av, in, NULL, LDEMO, NULL, NULL) == 0);
	assert(!strcmp(nextarg(&av, "--username"), "Player"));
	assert(!strcmp(nextarg(&av, "--accessToken"), "0"));
	assert(!strcmp(nextarg(&av, "--uuid"),
	    "00000000000000000000000000000000"));
	hasarg(&av, "--demo");
	strvfree(&av);

	assert(launchargv(&av, in, NULL, LONLINE, NULL, NULL) < 0);
	assert(errstr[0] != '\0');
	strvfree(&av);
	free(a.name);
	free(a.uuid);
	free(a.token);
}

static void
testrun(Inst *in, Account *a, const char *java)
{
	Strv exp = {0};
	char *path, *log, *s, *argsfile, *cwdout, *envout, *marker;
	char *line;
	long v;
	size_t i;

	assert(launchargv(&exp, in, a, LOFFLINE, NULL, NULL) == 0);
	argsfile = strfmt("%s/args.out", in->gamedir);
	cwdout = strfmt("%s/cwd.out", in->gamedir);
	envout = strfmt("%s/env.out", in->gamedir);
	path = strfmt("%s/sleepsec", in->gamedir);
	putfile(path, "10", 0644);
	free(path);
	assert(instset(in, "totalTimePlayed", "5") == 0);

	assert(launch(in, a, LOFFLINE, NULL, NULL, 0) == 0);
	for (i = 0; i < 100 && !exists(argsfile); i++)
		usleep(10000);
	assert(exists(argsfile));
	assert(launchpid(in) > 0);
	checkargfile(argsfile, &exp);
	checkcwd(cwdout, in->gamedir);
	checkenv(envout, in, java);

	log = strfmt("%s/mctui.log", in->dir);
	s = readfile(log, NULL);
	assert(s != NULL);
	assert(strstr(s, "SECRETTOKEN") == NULL);
	assert(strstr(s, "<token>") != NULL);
	assert(strstr(s, java) != NULL);
	assert(strstr(s, "-Xms256m") != NULL);
	assert(strstr(s, "17.0.1") != NULL);
	free(s);

	assert(launch(in, a, LOFFLINE, NULL, NULL, 0) < 0);
	assert(launchpid(in) > 0);
	usleep(200000);
	assert(launchkill(in) == 0);
	waitgone(in);
	assert(launchpid(in) == 0);

	line = instget(in, "totalTimePlayed");
	assert(line != NULL);
	v = strtol(line, NULL, 10);
	assert(v >= 6);
	free(line);
	line = instget(in, "lastTimePlayed");
	assert(line != NULL && strtol(line, NULL, 10) > 0);
	free(line);
	line = instget(in, "lastLaunchTime");
	assert(line != NULL && strtol(line, NULL, 10) > 0);
	free(line);

	marker = strfmt("%s/premarker", in->gamedir);
	assert(exists(marker));
	free(marker);
	marker = strfmt("%s/postmarker", in->gamedir);
	assert(exists(marker));
	free(marker);
	path = strfmt("%s/sleepsec", in->gamedir);
	unlink(path);
	free(path);
	free(log);
	free(argsfile);
	free(cwdout);
	free(envout);
	strvfree(&exp);
}

int
main(void)
{
	char tmpl[] = "tmp/launch-XXXXXX";
	char cwd[4096];
	char *root, *ddir, *java, *script;
	Inst in;
	Account a;
	size_t n;
	char *buf;

	if (mkdir("tmp", 0755) < 0)
		assert(isdir("tmp"));
	root = mkdtemp(tmpl);
	assert(root != NULL);
	assert(getcwd(cwd, sizeof(cwd)) != NULL);
	ddir = strfmt("%s/%s/data dir", cwd, root);
	assert(mkdirp(ddir) == 0);
	assert(initdirs(ddir) == 0);
	assert(netinit() == 0);

	assert(instcreate(&in, "My Test Instance", NULL, "1.20.1",
	    NULL, NULL) == 0);
	java = strfmt("%s/%s/fakejava", cwd, root);
	script =
	    "#!/bin/sh\n"
	    "for a in \"$@\"; do\n"
	    "\tif [ \"$a\" = \"-version\" ] || [ \"$a\" = \"--version\" ]; then\n"
	    "\t\techo 'openjdk version \"17.0.1\" 2022-04-19' >&2\n"
	    "\t\techo '    java.version = 17.0.1' >&2\n"
	    "\t\texit 0\n"
	    "\tfi\n"
	    "done\n"
	    "printf '%s\\n' \"$@\" > args.out\n"
	    "pwd > cwd.out\n"
	    "env | grep '^INST_' | sort > env.out\n"
	    "echo \"fakejava $*\"\n"
	    "if [ -f sleepsec ]; then\n"
	    "\tsleep \"$(cat sleepsec)\"\n"
	    "fi\n"
	    "exit 0\n";
	putfile(java, script, 0755);

	assert(instset(&in, "OverrideJavaLocation", "true") == 0);
	assert(instset(&in, "JavaPath", java) == 0);
	assert(instset(&in, "OverrideMemory", "true") == 0);
	assert(instset(&in, "MinMemAlloc", "256") == 0);
	assert(instset(&in, "MaxMemAlloc", "1024") == 0);
	assert(instset(&in, "OverrideJavaArgs", "true") == 0);
	assert(instset(&in, "JvmArgs", "-Dinst.jvm=1 '-Dinst.quoted=two words'") == 0);
	assert(instset(&in, "OverrideWindow", "true") == 0);
	assert(instset(&in, "MinecraftWinWidth", "854") == 0);
	assert(instset(&in, "MinecraftWinHeight", "480") == 0);
	assert(instset(&in, "JoinServerOnLaunch", "true") == 0);
	assert(instset(&in, "JoinServerOnLaunchAddress",
	    "play.example.com:25566") == 0);
	assert(instset(&in, "OverrideCommands", "true") == 0);
	assert(instset(&in, "PreLaunchCommand", "echo pre > premarker") == 0);
	assert(instset(&in, "PostExitCommand", "echo post >> postmarker") == 0);
	mkcache();

	testargv(&in, java);

	/* max memory below min lowers the minimum */
	assert(instset(&in, "MinMemAlloc", "512") == 0);
	assert(instset(&in, "MaxMemAlloc", "256") == 0);
	{
		Strv av = { 0 };

		assert(launchargv(&av, &in, NULL, LDEMO, NULL, NULL) == 0);
		assert(!strcmp(av.v[1], "-Xms256m"));
		assert(!strcmp(av.v[2], "-Xmx256m"));
		strvfree(&av);
	}
	assert(instset(&in, "MinMemAlloc", "256") == 0);
	assert(instset(&in, "MaxMemAlloc", "1024") == 0);

	memset(&a, 0, sizeof(a));
	a.type = AMSA;
	a.name = xstrdup("Steve");
	a.uuid = xstrdup("0123456789abcdef0123456789abcdef");
	a.token = xstrdup("SECRETTOKEN");
	testrun(&in, &a, java);
	free(a.name);
	free(a.uuid);
	free(a.token);

	/* make sure nothing was downloaded */
	{
		char *p = strfmt("%s/libraries/org/test/alpha/1.0/alpha-1.0.jar", ddir);
		buf = readfile(p, &n);
		free(p);
	}
	assert(buf != NULL);
	assert(n == 5 && !memcmp(buf, "alpha", 5));
	free(buf);

	instfree(&in);
	netfree();
	rmrf(root);
	free(datadir);
	datadir = NULL;
	free(ddir);
	free(java);
	return 0;
}
