/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
static void putfile(const char *path, const char *s, mode_t mode) { writefile(path, s, strlen(s), mode); }
static char *mkartifact(const char *name, const char *rel, const char *data)
{
	char *s = strfmt("{\"name\":\"%s\",\"downloads\":{\"artifact\":{\"url\":\"https://example.invalid/%s.jar\",\"sha1\":\"%s\",\"size\":%zu}}}", name, data, hash("SHA1", data, strlen(data)), strlen(data));
	putfile(datapath("libraries/%s", rel), data, 0644);
	return s;
}
static void mkcache(void)
{
	static char z[65];
	const char *idx = "{\"objects\":{}}";
	char *libs[] = {
		mkartifact("org.test:alpha:1.0", "org/test/alpha/1.0/alpha-1.0.jar", "alpha"),
		mkartifact("org.test:beta:1.0", "org/test/beta/1.0/beta-1.0.jar", "beta"),
		mkartifact("com.mojang:minecraft:1.20.1:client", "com/mojang/minecraft/1.20.1/minecraft-1.20.1-client.jar", "client"),
	};
	char *old = mkartifact("com.mojang:minecraft:1.5.2:client", "com/mojang/minecraft/1.5.2/minecraft-1.5.2-client.jar", "oldclient");
	char *forge = mkartifact("net.minecraftforge:forge:1.20.1-47.2.0:installer", "net/minecraftforge/forge/1.20.1-47.2.0/forge-1.20.1-47.2.0-installer.jar", "installer");
	memset(z, '0', 64);
	putfile(datapath("assets/indexes/testindex.json"), idx, 0644);
	putfile(datapath("meta/index.json"), strfmt("{\"formatVersion\":1,\"packages\":[{\"name\":\"Minecraft\",\"uid\":\"net.minecraft\",\"sha256\":\"%s\"}]}", z), 0644);
	putfile(datapath("meta/net.minecraft/index.json"), strfmt("{\"formatVersion\":1,\"name\":\"Minecraft\",\"uid\":\"net.minecraft\",\"versions\":[{\"version\":\"1.20.1\",\"type\":\"release\",\"releaseTime\":\"2023-06-12T13:25:51+00:00\",\"recommended\":true,\"sha256\":\"%s\"}]}", z), 0644);
	putfile(datapath("meta/net.minecraft/1.20.1.json"), strfmt(
	    "{\"formatVersion\":1,\"uid\":\"net.minecraft\",\"name\":\"Minecraft\",\"version\":\"1.20.1\",\"type\":\"release\",\"releaseTime\":\"2023-06-12T13:25:51+00:00\",\"mainClass\":\"net.minecraft.client.main.Main\",\"minecraftArguments\":\"--username ${auth_player_name} --session ${auth_session} --accessToken ${auth_access_token} --uuid ${auth_uuid} --userType ${user_type} --userProperties ${user_properties} --vname ${version_name} --vtype ${version_type} --gameDir ${game_directory} --assetsDir ${assets_root} --assetIndex ${assets_index_name} --gameAssets ${game_assets} --profile ${profile_name} --unknown ${no_such_variable}\",\"compatibleJavaMajors\":[17],\"compatibleJavaName\":\"java-runtime-gamma\",\"assetIndex\":{\"id\":\"testindex\",\"url\":\"https://example.invalid/testindex.json\",\"sha1\":\"%s\",\"size\":%zu,\"totalSize\":0},\"libraries\":[%s,%s],\"mainJar\":%s,\"+jvmArgs\":[\"-Dprofile.jvmarg=1\"],\"+tweakers\":[\"org.test.Tweaker\"],\"+traits\":[\"feature:is_quick_play_singleplayer\",\"feature:is_quick_play_multiplayer\"],\"requires\":[],\"order\":-2}",
	    hash("SHA1", idx, strlen(idx)), strlen(idx), libs[0], libs[1], libs[2]), 0644);
	putfile(datapath("meta/net.minecraft/1.5.2.json"), strfmt(
	    "{\"formatVersion\":1,\"uid\":\"net.minecraft\",\"name\":\"Minecraft\",\"version\":\"1.5.2\",\"type\":\"release\",\"releaseTime\":\"2013-05-02T00:00:00+00:00\",\"minecraftArguments\":\"--username ${auth_player_name} --session ${auth_session} --gameDir ${game_directory} --vname ${version_name}\",\"libraries\":[],\"mainJar\":%s,\"+tweakers\":[\"org.test.OldTweaker\"],\"+traits\":[\"legacyLaunch\",\"legacyFML\"],\"requires\":[],\"order\":0}", old), 0644);
	putfile(datapath("libraries/net/minecraft/launchwrapper/1.5/launchwrapper-1.5.jar"), "lw", 0644);
	putfile(datapath("libraries/net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar"), "jopt", 0644);
	putfile(datapath("libraries/org/ow2/asm/asm-all/4.1/asm-all-4.1.jar"), "asm", 0644);
	putfile(datapath("meta/net.minecraftforge/47.2.0.json"), strfmt(
	    "{\"formatVersion\":1,\"uid\":\"net.minecraftforge\",\"name\":\"Forge\",\"version\":\"47.2.0\",\"type\":\"release\",\"mainClass\":\"net.minecraftforge.FakeMain\",\"mavenFiles\":[%s],\"requires\":[{\"uid\":\"net.minecraft\",\"equals\":\"1.20.1\"}],\"order\":1}", forge), 0644);
}
static int argidx(const Strv *sv, const char *arg)
{
	size_t i;
	for (i = 0; i < sv->n; i++) if (!strcmp(sv->v[i], arg)) return (int)i;
	return -1;
}
static const char *nextarg(const Strv *sv, const char *key)
{ int i = argidx(sv, key); return i >= 0 && (size_t)(i + 1) < sv->n ? sv->v[i + 1] : NULL; }
static Strv mkargv(const Inst *in, const Json *a, int mode, const char *world, const char *server)
{ Strv sv = { 0 }; launchargv(&sv, in, a, mode, world, server); return sv; }
static Strv *g_av; static const Inst *g_in; static const Json *g_a; static int g_mode;
static const char *g_world, *g_server;
static void callargv(void) { launchargv(g_av, g_in, g_a, g_mode, g_world, g_server); }
static void calllaunch(void) { launch(g_in, g_a, g_mode, g_world, g_server, 0); }
static int badargv(const Inst *in, const Json *a, int m, const char *w, const char *s)
{ Strv sv = { 0 }; g_av = &sv; g_in = in; g_a = a; g_mode = m; g_world = w; g_server = s; errstr[0] = 0; TRY(callargv()); return failed; }
static int badlaunch(const Inst *in, const Json *a)
{ g_in = in; g_a = a; g_mode = LONLINE; g_world = g_server = NULL; errstr[0] = 0; TRY(calllaunch()); return failed; }
static void waitgone(const Inst *in)
{
	int i;
	for (i = 0; i < 500 && launchpid(in) != 0; i++) usleep(20000);
	CHECK(launchpid(in) == 0);
}
static void testargv(Inst *in, Json *a, const char *java)
{
	static const char *const flags[] = { "-Duser.language=en", "-Dinst.jvm=1",
		"-Dinst.quoted=two words", "-Dminecraft.launcher.brand=minecraft-tui",
		("-Dminecraft.launcher.version=" VERSION) };
	static const char *const nopts[] = { "java.library.path", "jna.tmpdir",
		"org.lwjgl.system.SharedLibraryExtractPath", "io.netty.native.workdir" };
	const char *nat = strfmt("%s/natives", in->dir), *uuid = jstr(a, "uuid"), *assets = datapath("assets");
	const char *kv[][2] = {
		{ "--username", "Steve" }, { "--session", strfmt("token:SECRETTOKEN:%s", uuid) },
		{ "--accessToken", "SECRETTOKEN" }, { "--uuid", uuid }, { "--userType", "msa" },
		{ "--userProperties", "{}" }, { "--vname", "1.20.1" }, { "--vtype", "release" },
		{ "--gameDir", in->gamedir }, { "--assetsDir", assets }, { "--assetIndex", "testindex" },
		{ "--gameAssets", assets }, { "--tweakClass", "org.test.Tweaker" },
		{ "--width", "854" }, { "--height", "480" }, { "--quickPlayMultiplayer", "play.example.com:25566" },
	};
	Strv av = mkargv(in, a, LONLINE, NULL, NULL);
	char *want;
	size_t i;
	int m;

	CHECK(!strcmp(av.v[0], java) && !strcmp(av.v[1], "-Xms256m") && !strcmp(av.v[2], "-Xmx1024m"));
	CHECK(argidx(&av, "-Dinst.jvm=1") < argidx(&av, "-Dinst.quoted=two words"));
	CHECK(argidx(&av, "-Dinst.quoted=two words") < argidx(&av, "-Dprofile.jvmarg=1"));
	for (i = 0; i < LEN(flags); i++) CHECK(argidx(&av, flags[i]) >= 0);
	for (i = 0; i < LEN(nopts); i++) CHECK(argidx(&av, strfmt("-D%s=%s", nopts[i], nat)) >= 0);
	want = strfmt("%s/libraries/org/test/alpha/1.0/alpha-1.0.jar:%s/libraries/org/test/beta/1.0/beta-1.0.jar:%s/libraries/com/mojang/minecraft/1.20.1/minecraft-1.20.1-client.jar", datadir, datadir, datadir);
	CHECK(streq(nextarg(&av, "-cp"), want));
	m = argidx(&av, "net.minecraft.client.main.Main");
	CHECK(m >= 0 && (size_t)(m + 1) < av.n && !strcmp(av.v[m + 1], "--username"));
	for (i = 0; i < LEN(kv); i++) CHECK(streq(nextarg(&av, kv[i][0]), kv[i][1]));
	CHECK(argidx(&av, "--server") < 0 && argidx(&av, "--port") < 0 && argidx(&av, "--demo") < 0);
	av = mkargv(in, a, LONLINE, NULL, "other.example:12345");
	CHECK(streq(nextarg(&av, "--quickPlayMultiplayer"), "other.example:12345"));
	av = mkargv(in, a, LONLINE, NULL, "[::1]:12345");
	CHECK(streq(nextarg(&av, "--quickPlayMultiplayer"), "[::1]:12345"));
	av = mkargv(in, a, LONLINE, "My World", NULL);
	CHECK(streq(nextarg(&av, "--quickPlaySingleplayer"), "My World"));
	av = mkargv(in, a, LOFFLINE, NULL, NULL);
	CHECK(streq(nextarg(&av, "--accessToken"), "0") && streq(nextarg(&av, "--userType"), "legacy"));
	CHECK(streq(nextarg(&av, "--session"), strfmt("token:0:%s", uuid)));
	av = mkargv(in, NULL, LDEMO, NULL, NULL);
	CHECK(streq(nextarg(&av, "--username"), "Player") && streq(nextarg(&av, "--accessToken"), "0"));
	CHECK(streq(nextarg(&av, "--uuid"), strfmt("%032d", 0)) && argidx(&av, "--demo") >= 0);
	CHECK(badargv(in, NULL, LONLINE, NULL, NULL) && errstr[0]);
	instset(in, "WrapperCommand", "wrap 'two words'");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(!strcmp(av.v[0], "wrap") && !strcmp(av.v[1], "two words") && !strcmp(av.v[2], java));
	instset(in, "WrapperCommand", NULL);
}

static void testsettings(Inst *in, Json *a, const char *java)
{
	Strv av;

	instset(in, "OverrideMemory", "false"); instset(in, "MinMemAlloc", "512"); instset(in, "MaxMemAlloc", "256");
	instset(in, "OverrideJavaArgs", "false"); instset(in, "JvmArgs", "-Dignored=1");
	instset(in, "OverrideWindow", "false"); instset(in, "WrapperCommand", "wrap 'ignored'");
	instset(in, "OverrideCommands", "false");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(!strcmp(av.v[0], java) && !strcmp(av.v[1], "-Xms512m") && !strcmp(av.v[2], "-Xmx4096m"));
	CHECK(argidx(&av, "-Dignored=1") < 0 && argidx(&av, "--width") < 0 && argidx(&av, "--height") < 0);
	CHECK(argidx(&av, "-Dprofile.jvmarg=1") >= 0);
	putfile(datapath("java/custom/release"), "JAVA_VERSION=\"17.0.1\"\n", 0644);
	putfile(datapath("java/custom/bin/java"), "#!/bin/sh\n", 0755);
	instset(in, "OverrideJavaLocation", "false");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(!strcmp(av.v[0], datapath("java/custom/bin/java")));
	instset(in, "OverrideJavaLocation", "true"); instset(in, "OverrideMemory", "true");
	instset(in, "MinMemAlloc", "256"); instset(in, "MaxMemAlloc", "1024");
	instset(in, "OverrideJavaArgs", "true"); instset(in, "JvmArgs", "-Dinst.jvm=1 '-Dinst.quoted=two words'");
	instset(in, "MinMemAlloc", "0"); instset(in, "MaxMemAlloc", "lots");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(!strcmp(av.v[1], "-Xms512m") && !strcmp(av.v[2], "-Xmx4096m"));
	instset(in, "MinMemAlloc", "128x"); instset(in, "MaxMemAlloc", "-5");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(!strcmp(av.v[1], "-Xms512m") && !strcmp(av.v[2], "-Xmx4096m"));
	instset(in, "MinMemAlloc", "256"); instset(in, "MaxMemAlloc", "1024");
	instset(in, "OverrideWindow", "true"); instset(in, "MinecraftWinWidth", "854");
	instset(in, "MinecraftWinHeight", "480"); instset(in, "WrapperCommand", NULL); instset(in, "OverrideCommands", "true");
}

static void testold(Inst *in, Json *a, const char *java)
{
	const char *cp;
	Strv av;

	instset(in, "JavaPath", java); instset(in, "OverrideJavaLocation", "true");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(!strcmp(av.v[0], java) && !strcmp(av.v[1], "-Xms512m") && !strcmp(av.v[2], "-Xmx4096m"));
	CHECK(argidx(&av, "net.minecraft.launchwrapper.Launch") >= 0);
	CHECK(argidx(&av, "-Dfml.ignoreInvalidMinecraftCertificates=true") >= 0);
	CHECK(argidx(&av, "-Dfml.ignorePatchDiscrepancies=true") >= 0);
	CHECK(streq(nextarg(&av, "--tweakClass"), "org.test.OldTweaker"));
	CHECK(argidx(&av, "--width") < 0 && argidx(&av, "--height") < 0);
	CHECK(streq(nextarg(&av, "--username"), "Steve") && streq(nextarg(&av, "--session"), strfmt("token:SECRETTOKEN:%s", jstr(a, "uuid"))));
	CHECK(streq(nextarg(&av, "--gameDir"), in->gamedir) && streq(nextarg(&av, "--vname"), "1.5.2"));
	cp = strfmt("%s/libraries/net/minecraft/launchwrapper/1.5/launchwrapper-1.5.jar:%s/libraries/net/sf/jopt-simple/jopt-simple/4.5/jopt-simple-4.5.jar:%s/libraries/org/ow2/asm/asm-all/4.1/asm-all-4.1.jar:%s/libraries/com/mojang/minecraft/1.5.2/minecraft-1.5.2-client.jar", datadir, datadir, datadir, datadir);
	CHECK(streq(nextarg(&av, "-cp"), cp));
	av = mkargv(in, a, LONLINE, NULL, "example.com");
	CHECK(streq(nextarg(&av, "--server"), "example.com") && streq(nextarg(&av, "--port"), "25565"));
	av = mkargv(in, a, LONLINE, NULL, "example.com:12345");
	CHECK(streq(nextarg(&av, "--server"), "example.com") && streq(nextarg(&av, "--port"), "12345"));
	av = mkargv(in, a, LONLINE, NULL, "[::1]:12345");
	CHECK(streq(nextarg(&av, "--server"), "::1") && streq(nextarg(&av, "--port"), "12345"));
	av = mkargv(in, a, LONLINE, NULL, "[::1]");
	CHECK(streq(nextarg(&av, "--server"), "::1") && streq(nextarg(&av, "--port"), "25565"));
	av = mkargv(in, a, LONLINE, NULL, "[::1]:");
	CHECK(streq(nextarg(&av, "--server"), "::1") && streq(nextarg(&av, "--port"), "25565"));
	av = mkargv(in, a, LONLINE, NULL, "::1");
	CHECK(streq(nextarg(&av, "--server"), "::1") && streq(nextarg(&av, "--port"), "25565"));
	av = mkargv(in, a, LONLINE, NULL, "[2001:db8::1]:25566");
	CHECK(streq(nextarg(&av, "--server"), "2001:db8::1") && streq(nextarg(&av, "--port"), "25566"));
}

static void testforge(Inst *in, Json *a, const char *java)
{
	Strv av;

	instset(in, "JavaPath", java); instset(in, "OverrideJavaLocation", "true");
	av = mkargv(in, a, LONLINE, NULL, NULL);
	CHECK(argidx(&av, "net.minecraftforge.FakeMain") >= 0);
	CHECK(argidx(&av, strfmt("-Dforgewrapper.librariesDir=%s", datapath("libraries"))) >= 0);
	CHECK(argidx(&av, strfmt("-Dforgewrapper.installer=%s", datapath("libraries/net/minecraftforge/forge/1.20.1-47.2.0/forge-1.20.1-47.2.0-installer.jar"))) >= 0);
	CHECK(argidx(&av, strfmt("-Dforgewrapper.minecraft=%s", datapath("libraries/com/mojang/minecraft/1.20.1/minecraft-1.20.1-client.jar"))) >= 0);
	CHECK(argidx(&av, "-Dforgewrapper.skipHashCheck=true") >= 0);
	CHECK(streq(nextarg(&av, "--username"), "Steve"));
}

static char *readout(const Inst *in, const char *name)
{
	char *s = readfile(strfmt("%s/%s", in->gamedir, name), NULL);
	CHECK(s);
	return s;
}
static int countstr(const char *s, const char *needle)
{
	size_t n = strlen(needle);
	int c = 0;
	while ((s = strstr(s, needle))) {
		c++;
		s += n;
	}
	return c;
}
static void checkrun(const Inst *in, const Strv *exp, const char *java)
{
	static const char *keys[] = { "INST_NAME", "INST_ID", "INST_DIR", "INST_MC_DIR", "INST_JAVA" };
	const char *vals[] = { in->name, in->id, in->dir, in->gamedir, java };
	char *buf;
	size_t i;

	buf = readout(in, "args.out");
	for (i = 1; i < exp->n; i++) {
		CHECK(!strncmp(buf, exp->v[i], strlen(exp->v[i])));
		buf += strlen(exp->v[i]);
		CHECK(*buf++ == '\n');
	}
	CHECK(!*buf);
	CHECK(streq(readout(in, "cwd.out"), strfmt("%s\n", in->gamedir)));
	buf = readout(in, "env.out");
	for (i = 0; i < LEN(keys); i++) CHECK(strstr(buf, strfmt("|%s=%s|", keys[i], vals[i])));
	buf = readfile(strfmt("%s/mctui.log", in->dir), NULL);
	CHECK(buf && !strstr(buf, "SECRETTOKEN") && strstr(buf, "<token>"));
	CHECK(strstr(buf, java) && strstr(buf, "-Xms256m"));
	CHECK(!strstr(buf, "PARENTBUF"));
	buf = readfile(strfmt("%s/fd.out", in->gamedir), NULL);
	if (buf) {
		CHECK(countstr(buf, "mctui.log") == 2);
		CHECK(countstr(buf, "/dev/null") == 1);
		CHECK(countstr(buf, "mctui.pid") == 0);
	}
}
static void checkhookenv(const Inst *in, const char *name, const char *java)
{
	static const char *keys[] = { "INST_NAME", "INST_ID", "INST_DIR", "INST_MC_DIR", "INST_JAVA" };
	const char *vals[] = { in->name, in->id, in->dir, in->gamedir, java };
	char *buf = readout(in, name);
	size_t i;
	for (i = 0; i < LEN(keys); i++) CHECK(strstr(buf, strfmt("%s=%s\n", keys[i], vals[i])));
}
static void testrun(Inst *in, Json *a, const char *java)
{
	Strv exp = mkargv(in, a, LONLINE, NULL, NULL);
	char *path = strfmt("%s/sleepsec", in->gamedir), *s;
	int saved, devnull;
	size_t i;

	putfile(path, "10", 0644);
	instset(in, "totalTimePlayed", "5");
	instload(in, in->id);
	CHECK(launchpid(in) == 0);
	fflush(stdout);
	saved = dup(1);
	devnull = open("/dev/null", O_WRONLY);
	if (saved >= 0)
		fcntl(saved, F_SETFD, FD_CLOEXEC);
	if (devnull >= 0)
		fcntl(devnull, F_SETFD, FD_CLOEXEC);
	if (saved >= 0 && devnull >= 0) {
		dup2(devnull, 1);
		fputs("PARENTBUF", stdout); /* must not reach the child's log */
	}
	launch(in, a, LONLINE, NULL, NULL, 0);
	CHECK(launchpid(in) > 0);
	fflush(stdout);
	if (saved >= 0) {
		dup2(saved, 1);
		close(saved);
	}
	if (devnull >= 0)
		close(devnull);
	for (i = 0; i < 100 && !exists(strfmt("%s/started", in->gamedir)); i++) usleep(10000);
	CHECK(exists(strfmt("%s/started", in->gamedir)) && launchpid(in) > 0);
	CHECK(badlaunch(in, a) && errstr[0] && launchpid(in) > 0);
	usleep(200000);
	launchkill(in);
	waitgone(in);
	checkrun(in, &exp, java);
	checkhookenv(in, "preenv", java);
	checkhookenv(in, "postenv", java);
	CHECK(exists(strfmt("%s/premarker", in->gamedir)) && exists(strfmt("%s/postmarker", in->gamedir)));
	CHECK((s = instget(in, "lastLaunchTime")) && strtol(s, NULL, 10) > 0);
	unlink(path);
}
static void testfg(Inst *in, Json *a)
{
	char *mark = strfmt("%s/intmarker", in->gamedir), *sleepsec = strfmt("%s/sleepsec", in->gamedir);
	pid_t pid;
	int i, st = 0, done = 0;

	unlink(strfmt("%s/started", in->gamedir));
	unlink(mark);
	putfile(sleepsec, "10", 0644);
	fflush(NULL);
	if (!(pid = fork())) {
		launch(in, a, LONLINE, NULL, NULL, 1);
		_exit(0);
	}
	CHECK(pid > 0);
	for (i = 0; i < 500 && !exists(strfmt("%s/started", in->gamedir)); i++) usleep(20000);
	CHECK(exists(strfmt("%s/started", in->gamedir)) && launchpid(in) == pid);
	kill(pid, SIGINT);
	for (i = 0; i < 500; i++) {
		if (waitpid(pid, &st, WNOHANG) == pid) {
			done = 1;
			break;
		}
		usleep(20000);
	}
	if (!done) {
		launchkill(in);
		for (i = 0; i < 500 && !done; i++) {
			if (waitpid(pid, &st, WNOHANG) == pid)
				done = 1;
			else
				usleep(20000);
		}
	}
	CHECK(done && WIFEXITED(st) && !WEXITSTATUS(st));
	CHECK(exists(mark));
	CHECK(launchpid(in) == 0);
	unlink(mark);
	unlink(sleepsec);
}
static void testsignal(Inst *in, Json *a)
{
	int i;

	instset(in, "PreLaunchCommand", "trap 'exit 0' TERM; echo sig > sighook; while :; do sleep 1; done");
	unlink(strfmt("%s/started", in->gamedir));
	unlink(strfmt("%s/sighook", in->gamedir));
	CHECK(launchpid(in) == 0);
	launch(in, a, LONLINE, NULL, NULL, 0);
	for (i = 0; i < 500 && !exists(strfmt("%s/sighook", in->gamedir)); i++) usleep(20000);
	CHECK(exists(strfmt("%s/sighook", in->gamedir)) && launchpid(in) > 0);
	launchkill(in);
	waitgone(in);
	CHECK(!exists(strfmt("%s/started", in->gamedir)));
	unlink(strfmt("%s/sighook", in->gamedir));
	instset(in, "PreLaunchCommand", "echo pre > premarker; env | grep '^INST_' | sort > preenv");
}
/* behaviours the old launcher had; checked last so earlier checks still run */
static void testbugs(Inst *in, Json *a)
{
	Strv av = mkargv(in, a, LONLINE, NULL, NULL);
	char *s;

	CHECK(streq(nextarg(&av, "--profile"), in->name));
	av = mkargv(in, a, LONLINE, NULL, "example.com");
	CHECK(streq(nextarg(&av, "--quickPlayMultiplayer"), "example.com"));
	CHECK((s = instget(in, "totalTimePlayed")) && strtol(s, NULL, 10) >= 5);
	CHECK((s = instget(in, "lastTimePlayed")) && strtol(s, NULL, 10) < 60); /* a duration */
}

#if defined(__sun) || defined(__FreeBSD__)
static int countarg(const Strv *sv, const char *arg)
{
	size_t i;
	int n = 0;
	for (i = 0; i < sv->n; i++) if (!strcmp(sv->v[i], arg)) n++;
	return n;
}
static int countprefix(const Strv *sv, const char *prefix)
{
	size_t i, n = strlen(prefix);
	int c = 0;
	for (i = 0; i < sv->n; i++) if (!strncmp(sv->v[i], prefix, n)) c++;
	return c;
}
static void lwjinst(Inst *in, const char *name, const char *ver, const char *mc, const char *lw, const char *java)
{
	instcreate(in, name, ver, NULL, NULL);
	putfile(strfmt("%s/patches/net.minecraft.json", in->dir), strfmt(
	    "{\"type\":\"release\",\"order\":-2,\"mainClass\":\"net.minecraft.client.main.Main\","
	    "\"minecraftArguments\":\"--username ${auth_player_name}\",\"mainJar\":%s,\"libraries\":[%s]}", mc, lw), 0644);
	instset(in, "OverrideJavaLocation", "true");
	instset(in, "JavaPath", java);
}
#endif

#ifdef __sun
static void testsun(Json *a, const char *java)
{
	Inst s3, s2;
	Strv av;
	char *mc = mkartifact("com.mojang:minecraft:sun", "com/mojang/minecraft/sun/minecraft-sun.jar", "sun");
	char *l3 = mkartifact("org.lwjgl:lwjgl:3.4.3-mojang",
	    "org/lwjgl/lwjgl/3.4.3-mojang/lwjgl-3.4.3-mojang.jar", "lwjgl3");
	char *l2 = mkartifact("org.lwjgl.lwjgl:lwjgl:2.9.4-nightly-20150209",
	    "org/lwjgl/lwjgl/lwjgl/2.9.4-nightly-20150209/lwjgl-2.9.4-nightly-20150209.jar", "lwjgl2");

	lwjinst(&s3, "Sun LWJGL3", "sun3", mc, l3, java);
	CHECK(badargv(&s3, a, LONLINE, NULL, NULL));
	CHECK(strstr(errstr, "contrib/openindiana/lwjgl.sh") && strstr(errstr, "lwjgl.sh 3.4.3 '"));
	mkdirs(datapath("lwjgl/3.4.3"));
	av = mkargv(&s3, a, LONLINE, NULL, NULL);
	CHECK(argidx(&av, strfmt("-Dorg.lwjgl.librarypath=%s", datapath("lwjgl/3.4.3"))) >= 0);
	CHECK(countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1);
	CHECK(countarg(&av, "-XX:+UseSerialGC") == 1 && countarg(&av, "-XX:HeapBaseMinAddress=8g") == 1);
	CHECK(argidx(&av, "-Djdk.lang.processReaperUseDefaultStackSize=true") >= 0);
	CHECK(argidx(&av, "-Dorg.lwjgl.system.allocator=system") >= 0);

	/* options from the user's JvmArgs are not added again */
	instset(&s3, "OverrideJavaArgs", "true");
	instset(&s3, "JvmArgs", "-XX:+UseGCOverheadLimit -XX:HeapBaseMinAddress=4g -Dorg.lwjgl.librarypath=/custom");
	av = mkargv(&s3, a, LONLINE, NULL, NULL);
	CHECK(countarg(&av, "-XX:+UseSerialGC") == 1);
	CHECK(countarg(&av, "-XX:HeapBaseMinAddress=4g") == 1 && countprefix(&av, "-XX:HeapBaseMinAddress=") == 1);
	CHECK(countarg(&av, "-Dorg.lwjgl.librarypath=/custom") == 1 && countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1);
	instset(&s3, "JvmArgs", "-XX:+UseG1GC");
	av = mkargv(&s3, a, LONLINE, NULL, NULL);
	CHECK(countprefix(&av, "-XX:+UseSerialGC") == 0 && countarg(&av, "-XX:+UseG1GC") == 1);

	lwjinst(&s2, "Sun LWJGL2", "sun2", mc, l2, java);
	CHECK(badargv(&s2, a, LONLINE, NULL, NULL));
	CHECK(strstr(errstr, "contrib/openindiana/lwjgl.sh") && strstr(errstr, "lwjgl.sh 2.9.4 '"));
	mkdirs(datapath("lwjgl/2.9.4"));
	av = mkargv(&s2, a, LONLINE, NULL, NULL);
	CHECK(argidx(&av, strfmt("-Dorg.lwjgl.librarypath=%s", datapath("lwjgl/2.9.4"))) >= 0);
	CHECK(countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1);
	CHECK(countarg(&av, "-XX:+UseSerialGC") == 1 && countarg(&av, "-XX:HeapBaseMinAddress=8g") == 1);
}
#endif

#ifdef __FreeBSD__
static void testfreebsd(Json *a, const char *java)
{
	Inst f3, f2, f4;
	Strv av;
	char *mc = mkartifact("com.mojang:minecraft:bsd", "com/mojang/minecraft/bsd/minecraft-bsd.jar", "bsd");
	char *l3 = mkartifact("org.lwjgl:lwjgl:3.3.3",
	    "org/lwjgl/lwjgl/3.3.3/lwjgl-3.3.3.jar", "lwjgl3");
	char *l2 = mkartifact("org.lwjgl.lwjgl:lwjgl:2.9.4-nightly-20150209",
	    "org/lwjgl/lwjgl/lwjgl/2.9.4-nightly-20150209/lwjgl-2.9.4-nightly-20150209.jar", "lwjgl2");
	char *l4 = mkartifact("org.lwjgl:lwjgl:3.4.3",
	    "org/lwjgl/lwjgl/3.4.3/lwjgl-3.4.3.jar", "lwjgl4");
	char *n4 = mkartifact("org.lwjgl:lwjgl:3.4.3:natives-freebsd",
	    "org/lwjgl/lwjgl/3.4.3/lwjgl-3.4.3-natives-freebsd.jar", "lwjgl4natives");

	lwjinst(&f3, "BSD LWJGL3", "bsd3", mc, l3, java);
	CHECK(badargv(&f3, a, LONLINE, NULL, NULL));
	CHECK(strstr(errstr, "contrib/freebsd/lwjgl.sh") && strstr(errstr, "lwjgl.sh 3.3.3 '"));
	mkdirs(datapath("lwjgl/3.3.3"));
	av = mkargv(&f3, a, LONLINE, NULL, NULL);
	CHECK(argidx(&av, strfmt("-Dorg.lwjgl.librarypath=%s", datapath("lwjgl/3.3.3"))) >= 0);
	CHECK(countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1);
	CHECK(countarg(&av, "-Dorg.lwjgl.system.allocator=system") == 1);
	CHECK(countarg(&av, "-XX:+UseSerialGC") == 0 && countarg(&av, "-XX:HeapBaseMinAddress=8g") == 0);
	CHECK(countarg(&av, "-Djdk.lang.processReaperUseDefaultStackSize=true") == 0);

	/* options from the user's JvmArgs are not added again */
	instset(&f3, "OverrideJavaArgs", "true");
	instset(&f3, "JvmArgs", "-Dorg.lwjgl.system.allocator=custom -Dorg.lwjgl.librarypath=/custom");
	av = mkargv(&f3, a, LONLINE, NULL, NULL);
	CHECK(countarg(&av, "-Dorg.lwjgl.librarypath=/custom") == 1 && countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1);
	CHECK(countarg(&av, "-Dorg.lwjgl.system.allocator=custom") == 1 && countprefix(&av, "-Dorg.lwjgl.system.allocator=") == 1);
	instset(&f3, "JvmArgs", "-Dorg.lwjgl.librarypath=/custom");
	av = mkargv(&f3, a, LONLINE, NULL, NULL);
	CHECK(countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1 && countprefix(&av, "-Dorg.lwjgl.system.allocator=") == 0);

	lwjinst(&f2, "BSD LWJGL2", "bsd2", mc, l2, java);
	CHECK(badargv(&f2, a, LONLINE, NULL, NULL));
	CHECK(strstr(errstr, "contrib/freebsd/lwjgl.sh") && strstr(errstr, "lwjgl.sh 2.9.4 '"));
	mkdirs(datapath("lwjgl/2.9.4"));
	av = mkargv(&f2, a, LONLINE, NULL, NULL);
	CHECK(argidx(&av, strfmt("-Dorg.lwjgl.librarypath=%s", datapath("lwjgl/2.9.4"))) >= 0);
	CHECK(countprefix(&av, "-Dorg.lwjgl.librarypath=") == 1);
	CHECK(countarg(&av, "-Dorg.lwjgl.system.allocator=system") == 1);
	CHECK(countarg(&av, "-XX:+UseSerialGC") == 0 && countarg(&av, "-XX:HeapBaseMinAddress=8g") == 0);
	CHECK(countarg(&av, "-Djdk.lang.processReaperUseDefaultStackSize=true") == 0);

	/* LWJGL 3.3.4 and newer have their natives as a jar, no directory needed */
	CHECK(!exists(datapath("lwjgl/3.4.3")));
	lwjinst(&f4, "BSD LWJGL4", "bsd4", mc, strfmt("%s,%s", l4, n4), java);
	if (exists("/usr/local/lib/libopenal.so.1")) {
		av = mkargv(&f4, a, LONLINE, NULL, NULL);
		CHECK(countarg(&av, "-Dorg.lwjgl.openal.libname=/usr/local/lib/libopenal.so.1") == 1);
	} else {
		CHECK(badargv(&f4, a, LONLINE, NULL, NULL) && strstr(errstr, "openal-soft"));
	}
	instset(&f4, "OverrideJavaArgs", "true");
	instset(&f4, "JvmArgs", "-Dorg.lwjgl.openal.libname=/custom");
	av = mkargv(&f4, a, LONLINE, NULL, NULL);
	CHECK(countprefix(&av, "-Dorg.lwjgl.openal.libname=") == 1);
	CHECK(!countprefix(&av, "-Dorg.lwjgl.librarypath="));
	CHECK(!countprefix(&av, "-Dorg.lwjgl.system.allocator="));
	CHECK(countarg(&av, "-XX:+UseSerialGC") == 0 && countarg(&av, "-XX:HeapBaseMinAddress=8g") == 0);
	CHECK(countarg(&av, "-Djdk.lang.processReaperUseDefaultStackSize=true") == 0);
	CHECK(strstr(nextarg(&av, "-cp"), "lwjgl-3.4.3-natives-freebsd.jar"));
	CHECK(!exists(datapath("lwjgl/3.4.3")));
}
#endif

int main(void)
{
	char tmpl[] = "tmp/launch-XXXXXX", cwd[4096];
	static char uuid[] = "0123456789abcdef0123456789abcdef";
	const char *cfg[][2] = {
		{ "OverrideJavaLocation", "true" }, { "OverrideMemory", "true" },
		{ "MinMemAlloc", "256" }, { "MaxMemAlloc", "1024" },
		{ "OverrideJavaArgs", "true" }, { "OverrideWindow", "true" },
		{ "JvmArgs", "-Dinst.jvm=1 '-Dinst.quoted=two words'" },
		{ "MinecraftWinWidth", "854" }, { "MinecraftWinHeight", "480" },
		{ "JoinServerOnLaunch", "true" }, { "JoinServerOnLaunchAddress", "play.example.com:25566" },
		{ "PreLaunchCommand", "echo pre > premarker; env | grep '^INST_' | sort > preenv" },
		{ "PostExitCommand", "echo post >> postmarker; env | grep '^INST_' | sort > postenv" },
		{ "OverrideCommands", "true" },
	};
	Json *a;
	Inst in, old, forge;
	char *root, *ddir, *java, *script, *buf;
	size_t i, n;

	mkdir("tmp", 0755);
	CHECK(isdir("tmp"));
	root = tempdir(tmpl);
	CHECK(root && getcwd(cwd, sizeof cwd));
	ddir = strfmt("%s/%s/data dir", cwd, root);
	mkdirs(ddir);
	setenv("HOME", ddir, 1); setenv("XDG_DATA_HOME", ddir, 1); setenv("MCTUI_DIR", ddir, 1);
	initdirs(ddir);
	instcreate(&in, "My Test Instance", "1.20.1", NULL, NULL);
	java = strfmt("%s/%s/fakejava", cwd, root);
	script = "#!/bin/sh\ncase \"$*\" in *-version*)\n"
	    "\techo 'openjdk version \"17.0.1\" 2022-04-19' >&2\n"
	    "\techo '    java.version = 17.0.1' >&2\n"
	    "\texit 0;;\nesac\n"
	    "printf '%s\\n' \"$@\" > args.out\npwd > cwd.out\n"
	    "{ printf '|'; env | grep '^INST_' | sort | tr '\\n' '|'; } > env.out\n"
	    "if [ -d /proc/$$/fd ]; then ls -l /proc/$$/fd > fd.out; fi\n"
	    "trap 'echo int > intmarker; exit 0' INT\n"
	    "touch started\nwhile [ -f sleepsec ]; do sleep 1; done\nexit 0\n";
	putfile(java, script, 0755);
	instset(&in, "JavaPath", java);
	for (i = 0; i < LEN(cfg); i++) instset(&in, cfg[i][0], cfg[i][1]);
	mkcache();
	a = jparse(strfmt("{\"type\":\"MSA\",\"name\":\"Steve\",\"uuid\":\"%s\",\"token\":\"SECRETTOKEN\"}", uuid));
	testargv(&in, a, java);
	testsettings(&in, a, java);
	instset(&in, "MinMemAlloc", "512"); instset(&in, "MaxMemAlloc", "256");
	{ Strv av = mkargv(&in, NULL, LDEMO, NULL, NULL); CHECK(!strcmp(av.v[1], "-Xms256m") && !strcmp(av.v[2], "-Xmx256m")); }
	instset(&in, "MinMemAlloc", "256"); instset(&in, "MaxMemAlloc", "1024");
	instcreate(&old, "Old Test", "1.5.2", NULL, NULL);
	testold(&old, a, java);
	instcreate(&forge, "Forge Test", "1.20.1", loaderby("net.minecraftforge"), "47.2.0");
	testforge(&forge, a, java);
	testrun(&in, a, java);
	testfg(&in, a);
	buf = readfile(strfmt("%s/libraries/org/test/alpha/1.0/alpha-1.0.jar", ddir), &n);
	CHECK(buf && n == 5 && !memcmp(buf, "alpha", 5));
	testbugs(&in, a);
	testsignal(&in, a);
#ifdef __sun
	testsun(a, java);
#elif defined(__FreeBSD__)
	testfreebsd(a, java);
#endif
	rmrf(root);
	return 0;
}
