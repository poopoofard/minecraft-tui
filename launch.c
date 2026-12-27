/* See LICENSE file for copyright and license details. */
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "mctui.h"
#include "config.h"

typedef struct {
	const Inst *in;
	Strv argv;
	const char *token;
	int fg;
} Game;

static volatile sig_atomic_t child; /* the running game or command */
static volatile sig_atomic_t stopped; /* SIGTERM or ^C arrived before the game finished starting */
static int notifyfd = -1; /* where launch() waits for the supervisor to have the lock */

/* value of a setting whose Override... switch is on, or NULL */
static char *
setting(const Inst *in, const char *override, const char *key)
{
	return insttrue(in, override) ? instget(in, key) : NULL;
}

/* a setting in MiB, or def if it is not a sensible number */
static long
memory(const Inst *in, const char *key, long def)
{
	char *s = setting(in, "OverrideMemory", key), *end;
	long v = s ? strtol(s, &end, 10) : 0;

	return v > 0 && v < 100000000 && !*end ? v : def;
}

/* replace the ${name}s in the game's arguments */
static void
gameargs(Strv *sv, const Profile *p, const Inst *in, const Json *a, int mode, const char *assets)
{
	const char *token = mode == LONLINE ? jstr(a, "token") : "0";
	const char *vars[][2] = {
		{ "${auth_player_name}", jstr(a, "name") },
		{ "${auth_session}", strfmt("token:%s:%s", token, jstr(a, "uuid")) },
		{ "${auth_access_token}", token },
		{ "${auth_uuid}", jstr(a, "uuid") },
		{ "${user_type}", mode == LONLINE ? "msa" : "legacy" },
		{ "${user_properties}", "{}" },
		{ "${version_name}", p->mcver },
		{ "${version_type}", p->mctype },
		{ "${profile_name}", in->name },
		{ "${game_directory}", in->gamedir },
		{ "${assets_root}", datapath("assets") },
		{ "${assets_index_name}", p->assetid },
		{ "${game_assets}", assets },
	};
	char *args = xstrdup(p->mcargs ? p->mcargs : ""), *w;
	size_t i;

	while ((w = strtoken(&args, " "))) {
		if (!*w)
			continue;
		for (i = 0; i < LEN(vars); i++)
			w = strrepl(w, vars[i][0], vars[i][1] ? vars[i][1] : "");
		strvpush(sv, w);
	}
}

static void
joinargs(Strv *sv, const Profile *p, const char *world, const char *server)
{
	const char *host = server, *port = NULL, *s;

	if (world) {
		if (!strvhas(&p->traits, "feature:is_quick_play_singleplayer"))
			err("this version cannot start in a world");
		ADD(sv, "--quickPlaySingleplayer", world);
	} else if (server && strvhas(&p->traits, "feature:is_quick_play_multiplayer")) {
		ADD(sv, "--quickPlayMultiplayer", server);
	} else if (server) {
		/* host, host:port, [v6 address] or [v6 address]:port */
		if (*server == '[') {
			s = strchr(server, ']');
			host = substrdup(server + 1, s ? (size_t)(s - server - 1) : strlen(server + 1));
			if (s && s[1] == ':')
				port = s + 2;
		} else if ((s = strchr(server, ':')) && !strchr(s + 1, ':')) {
			host = substrdup(server, (size_t)(s - server));
			port = s + 1;
		}
		ADD(sv, "--server", host, "--port", port && *port ? port : "25565");
	}
}

#if defined(__sun) || defined(__FreeBSD__)
#ifdef __FreeBSD__
#define LWJGL_SH "contrib/freebsd/lwjgl.sh"
#else
#define LWJGL_SH "contrib/openindiana/lwjgl.sh"
#endif

static int
hasarg(const Strv *sv, const char *start, const char *part)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (!strncmp(sv->v[i], start, strlen(start)) && hassuffix(sv->v[i], part))
			return 1;
	return 0;
}

/* nobody publishes natives of LWJGL for illumos, nor of old versions for FreeBSD;
 * use those of the script */
static void
lwjglargs(Strv *sv, const Profile *p)
{
	static const char lw[] = "/org/lwjgl/lwjgl/";
	const char *s, *ver, *dir;
	size_t i, n;

	for (i = 0; i < p->classpath.n && !hasarg(sv, "-Dorg.lwjgl.librarypath=", ""); i++) {
		if (!(s = strstr(p->classpath.v[i], lw)))
			continue;
		s += strlen(lw);
		s += strncmp(s, "lwjgl/", 6) ? 0 : 6; /* LWJGL 2 */
		if (!(n = strspn(s, "0123456789.")))
			continue;
		ver = substrdup(s, n);
		dir = datapath(strfmt("lwjgl/%s", ver));
		if (!exists(dir))
			err("no LWJGL natives, run " LWJGL_SH " %s '%s'",
			    ver, strrepl(dir, "'", "'\\''"));
		strvpush(sv, strfmt("-Dorg.lwjgl.librarypath=%s", dir));
	}
}

#ifdef __sun
static void
sunargs(Strv *sv, const Profile *p)
{
	if (!hasarg(sv, "-XX:+Use", "GC")) /* G1 of OpenJDK 21 crashes */
		strvpush(sv, "-XX:+UseSerialGC");
	/* malloc() cannot grow past a heap in the low addresses */
	if (!hasarg(sv, "-XX:HeapBaseMinAddress=", ""))
		strvpush(sv, "-XX:HeapBaseMinAddress=8g");
	/* the options of Minecraft 26 leave no stack to the small default */
	ADD(sv, "-Djdk.lang.processReaperUseDefaultStackSize=true", "-Dorg.lwjgl.system.allocator=system");
	lwjglargs(sv, p);
}
#endif

#ifdef __FreeBSD__
static void
bsdargs(Strv *sv, const Profile *p)
{
	static const char openal[] = "/usr/local/lib/libopenal.so.1";
	size_t i;

	for (i = 0; i < p->classpath.n && !hassuffix(p->classpath.v[i], "-natives-freebsd.jar"); i++)
		;
	if (i < p->classpath.n) { /* all there, but the OpenAL of LWJGL lacks a library and does not load */
		if (hasarg(sv, "-Dorg.lwjgl.openal.libname=", ""))
			return;
		if (!exists(openal))
			err("no OpenAL, install the package openal-soft");
		strvpush(sv, strfmt("-Dorg.lwjgl.openal.libname=%s", openal));
		return;
	}
	/* the natives of the script have no jemalloc */
	if (!hasarg(sv, "-Dorg.lwjgl.system.allocator=", "") && !hasarg(sv, "-Dorg.lwjgl.librarypath=", ""))
		strvpush(sv, "-Dorg.lwjgl.system.allocator=system");
	lwjglargs(sv, p);
}
#endif
#endif

void
launchargv(Strv *sv, const Inst *in, const Json *a, int mode, const char *world, const char *server)
{
	static const char demo[] = "{\"name\": \"Player\", \"uuid\": \"00000000000000000000000000000000\"}";
	static const char *const excl[] = { "META-INF/", NULL };
	const char *s;
	char *natives = strfmt("%s/natives", in->dir), *assets;
	Buf cp = { 0 };
	Profile p;
	Java java = { 0 };
	Strv jars = { 0 };
	long min, max;
	size_t i;

	if (!a && mode != LDEMO)
		err("no account selected");
	metaresolve(&p, in);
	dlrun(&p.dls, "libraries");
	assets = metaassets(&p, in);
	if ((s = setting(in, "OverrideJavaLocation", "JavaPath")) && !(java = javaprobe(s)).version)
		err("%s does not work", s);
	if (!java.version)
		java = javafind(p.javamajors);
	rmrf(natives);
	mkdirs(natives);
	for (i = 0; i < p.natives.n; i++)
		unzip(p.natives.v[i], natives, "", excl, 0);
	if (p.jarmods.n) {
		strvpush(&jars, p.mainjar);
		strvadd(&jars, (const char **)p.jarmods.v);
		p.mainjar = strfmt("%s/bin/minecraft.jar", in->dir);
		zipmerge(p.mainjar, jars.v);
	}
	for (i = 0; i < p.classpath.n; i++) {
		bufadd(&cp, p.classpath.v[i], strlen(p.classpath.v[i]));
		bufadd(&cp, ":", 1);
	}
	bufadd(&cp, p.mainjar, strlen(p.mainjar));

	if ((s = setting(in, "OverrideCommands", "WrapperCommand")))
		strvsplit(sv, s);
	strvpush(sv, java.path);
	min = memory(in, "MinMemAlloc", minmem);
	max = memory(in, "MaxMemAlloc", maxmem);
	ADD(sv, strfmt("-Xms%ldm", MIN(min, max)), strfmt("-Xmx%ldm", max));
	if (java.major != 8)
		strvpush(sv, "-Duser.language=en");
	strvsplit(sv, jvmargs);
	if ((s = setting(in, "OverrideJavaArgs", "JvmArgs")))
		strvsplit(sv, s);
	if (p.jvmargs.n)
		strvadd(sv, (const char **)p.jvmargs.v);
#ifdef __sun
	sunargs(sv, &p);
#elif defined(__FreeBSD__)
	bsdargs(sv, &p);
#endif
	if (p.jarmods.n || strvhas(&p.traits, "legacyFML"))
		ADD(sv, "-Dfml.ignoreInvalidMinecraftCertificates=true", "-Dfml.ignorePatchDiscrepancies=true");
	ADD(sv, strfmt("-Djava.library.path=%s", natives), strfmt("-Djna.tmpdir=%s", natives),
	    strfmt("-Dorg.lwjgl.system.SharedLibraryExtractPath=%s", natives),
	    strfmt("-Dio.netty.native.workdir=%s", natives));
	if (p.forgeinstaller) {
		strvpush(sv, strfmt("-Dforgewrapper.librariesDir=%s", datapath("libraries")));
		strvpush(sv, strfmt("-Dforgewrapper.installer=%s", p.forgeinstaller));
		strvpush(sv, strfmt("-Dforgewrapper.minecraft=%s", p.mainjar));
		/* jars built by the installer differ in compression when java
		 * uses a system zlib-ng; downloads are verified by us */
		strvpush(sv, "-Dforgewrapper.skipHashCheck=true");
	}
	ADD(sv, "-Dminecraft.launcher.brand=minecraft-tui", "-Dminecraft.launcher.version=" VERSION);
	ADD(sv, "-cp", cp.v);
	strvpush(sv, p.mainclass);

	gameargs(sv, &p, in, mode == LDEMO ? jparse(demo) : a, mode, assets);
	for (i = 0; i < p.tweakers.n; i++)
		ADD(sv, "--tweakClass", p.tweakers.v[i]);
	if (insttrue(in, "OverrideWindow")) {
		s = instget(in, "MinecraftWinWidth");
		ADD(sv, "--width", s ? s : "854");
		s = instget(in, "MinecraftWinHeight");
		ADD(sv, "--height", s ? s : "480");
	}
	joinargs(sv, &p, world, server ? server : setting(in, "JoinServerOnLaunch", "JoinServerOnLaunchAddress"));
	if (mode == LDEMO)
		strvpush(sv, "--demo");
	setenv("INST_JAVA", java.path, 1); /* for the user's commands */
}

/* SIGTERM and ^C ask the game to quit; if it hangs doing that, or on a second one, it is killed */
static void
stop(int sig)
{
	int olderr = errno;

	if (sig == SIGTERM || sig == SIGINT)
		stopped = 1;
	if (!child) {
		errno = olderr;
		return;
	}
	if (sig == SIGALRM || alarm(killwait))
		sig = SIGKILL;
	if (kill(-child, sig) < 0)
		kill(child, sig); /* no group of its own */
	errno = olderr;
}

/* run a program in the game directory; its output goes to ours */
static void
spawn(const Inst *in, char *const *argv)
{
	sigset_t set, old;
	pid_t pid;
	int st, group = getsid(0) == getpid() && tcgetpgrp(0) < 0 &&
	    tcgetpgrp(1) < 0 && tcgetpgrp(2) < 0;

	fflush(NULL);
	sigemptyset(&set);
	sigaddset(&set, SIGTERM);
	sigaddset(&set, SIGINT);
	sigaddset(&set, SIGALRM);
	sigprocmask(SIG_BLOCK, &set, &old);
	if (stopped) {
		sigprocmask(SIG_SETMASK, &old, NULL);
		err("stopped");
	}
	if ((pid = fork()) < 0) {
		sigprocmask(SIG_SETMASK, &old, NULL);
		syserr("fork");
	}
	if (pid == 0) {
		signal(SIGTERM, SIG_DFL);
		signal(SIGALRM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		if (group) /* unless it has a terminal, where it has to stay in the foreground */
			setpgid(0, 0);
		if (chdir(in->gamedir) == 0) {
			sigprocmask(SIG_SETMASK, &old, NULL);
			execvp(argv[0], argv);
		}
		fprintf(stderr, "%s: %s\n", argv[0], strerror(errno));
		_exit(127);
	}
	if (group)
		setpgid(pid, pid);
	child = pid;
	sigprocmask(SIG_SETMASK, &old, NULL);
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	child = 0;
	alarm(0);
	if (WIFSIGNALED(st))
		err("%s was killed by signal %d", argv[0], WTERMSIG(st));
	if (WEXITSTATUS(st))
		err("%s exited with status %d", argv[0], WEXITSTATUS(st));
}

static void
hook(const Inst *in, const char *key)
{
	char *cmd = setting(in, "OverrideCommands", key);

	if (cmd)
		spawn(in, (char *[]){ "sh", "-c", cmd, NULL });
}

static void
rungame(void *arg)
{
	Game *g = arg;

	spawn(g->in, g->argv.v);
}

/* the lock file, which the game must not inherit */
static int
openpid(const Inst *in, int flags)
{
	int fd = open(strfmt("%s/mctui.pid", in->dir), flags, 0600);

	if (fd >= 0)
		fcntl(fd, F_SETFD, FD_CLOEXEC);
	return fd;
}

/* s is empty or what went wrong */
static void
notify(const char *s)
{
	if (write(notifyfd, s, strlen(s) + 1) < 0)
		_exit(1); /* launch() is gone */
	close(notifyfd);
	notifyfd = -1;
}

/* what is left to do once everything is prepared, maybe in a process of its own */
static void
supervise(void *arg)
{
	Game *g = arg;
	const Inst *in = g->in;
	struct flock lock = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	struct sigaction sa = { .sa_handler = stop, .sa_flags = SA_RESTART }; /* signal() may be for one time only */
	int fd = openpid(in, O_RDWR | O_CREAT), log, devnull, r;
	char *played;
	time_t start;
	size_t i;

	/* held until this process exits, launchpid() asks who has it */
	if (fd < 0 || fcntl(fd, F_SETLK, &lock) < 0)
		err("%s is already running", in->name);
	if (notifyfd >= 0)
		notify("");
	if (!g->fg) {
		if ((log = open(strfmt("%s/mctui.log", in->dir), O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
			syserr("mctui.log");
		if ((devnull = open("/dev/null", O_RDONLY)) < 0)
			syserr("/dev/null");
		dup2(devnull, 0);
		dup2(log, 1);
		dup2(log, 2);
		if (devnull > 2)
			close(devnull);
		if (log > 2)
			close(log);
		for (i = 0; i < g->argv.n; i++)
			puts(g->token ? strrepl(g->argv.v[i], g->token, "<token>") : g->argv.v[i]);
		fflush(stdout);
	}
	stopped = 0;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGALRM, &sa, NULL);
	if (g->fg)
		sigaction(SIGINT, &sa, NULL);
	else
		signal(SIGINT, SIG_IGN); /* for the game */
	setenv("INST_NAME", in->name, 1);
	setenv("INST_ID", in->id, 1);
	setenv("INST_DIR", in->dir, 1);
	setenv("INST_MC_DIR", in->gamedir, 1);
	hook(in, "PreLaunchCommand");
	if (stopped)
		err("stopped");
	start = time(NULL);
	r = try(rungame, g);
	instset(in, "lastTimePlayed", strfmt("%ld", (long)(time(NULL) - start)));
	played = instget(in, "totalTimePlayed"); /* in may be from before the last game */
	instset(in, "totalTimePlayed", strfmt("%ld", (played ? MAX(atol(played), 0) : 0) + (long)(time(NULL) - start)));
	stopped = 0;
	hook(in, "PostExitCommand");
	if (r < 0)
		err("%s", errstr);
}

void
launch(const Inst *in, const Json *a, int mode, const char *world, const char *server, int fg)
{
	Game g = { .in = in, .token = mode == LONLINE && a ? jstr(a, "token") : NULL, .fg = fg };
	char msg[sizeof errstr] = "";
	int pfd[2];
	ssize_t r;

	if (launchpid(in))
		err("%s is already running", in->name);
	mkdirs(in->gamedir);
	launchargv(&g.argv, in, a, mode, world, server);
	instset(in, "lastLaunchTime", strfmt("%ld000", (long)time(NULL)));
	fflush(NULL); /* or the forked supervisor would write them again */
	if (fg) {
		supervise(&g);
	} else {
		if (pipe(pfd) < 0)
			syserr("pipe");
		notifyfd = pfd[1];
		if (detach()) {
			close(pfd[0]);
			if (try(supervise, &g) < 0) {
				if (notifyfd >= 0)
					notify(errstr);
				else
					fprintf(stderr, "minecraft-tui: %s\n", errstr);
			}
			_exit(0);
		}
		close(pfd[1]);
		notifyfd = -1;
		while ((r = read(pfd[0], msg, sizeof msg - 1)) < 0 && errno == EINTR)
			;
		close(pfd[0]);
		if (r <= 0 || *msg)
			err("%s", r > 0 ? msg : "the game's supervisor died");
	}
}

pid_t
launchpid(const Inst *in)
{
	struct flock lock = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	int fd = openpid(in, O_RDONLY);

	if (fd < 0)
		return 0;
	if (fcntl(fd, F_GETLK, &lock) < 0 || lock.l_type == F_UNLCK)
		lock.l_pid = 0;
	close(fd);
	return lock.l_pid;
}

void
launchkill(const Inst *in)
{
	pid_t pid = launchpid(in);

	if (!pid)
		err("%s is not running", in->name);
	if (kill(pid, SIGTERM) < 0)
		syserr("kill");
}
