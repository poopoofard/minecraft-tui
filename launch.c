/* See LICENSE file for copyright and license details. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "util.h"
#include "net.h"
#include "zip.h"
#include "inst.h"
#include "meta.h"
#include "java.h"
#include "auth.h"
#include "launch.h"
#include "config.h"

typedef struct {
	const char *name;
	const char *val;
} Placeholder;

static int
cfgtrue(const Inst *in, const char *key)
{
	char *v = instget(in, key);
	int r = v && !strcmp(v, "true");

	free(v);
	return r;
}

static long
cfgint(const Inst *in, const char *key, long def)
{
	char *v = instget(in, key), *end;
	long x;

	if (!v)
		return def;
	errno = 0;
	x = strtol(v, &end, 10);
	if (errno || end == v || *end || x <= 0)
		x = def;
	free(v);
	return x;
}

static int
pickjava(Java *j, const Profile *p, const Inst *in)
{
	char *ov, *jp;
	Java t;

	memset(j, 0, sizeof *j);
	ov = instget(in, "OverrideJavaLocation");
	jp = ov && !strcmp(ov, "true") ? instget(in, "JavaPath") : NULL;
	free(ov);
	if (!jp || !*jp || access(jp, X_OK) || isdir(jp)) {
		free(jp);
		jp = javafind(p);
		if (!jp)
			return -1;
	}
	if (javaprobe(&t, jp) == 0) {
		free(jp);
		*j = t;
		return 0;
	}
	j->path = jp;
	j->version = xstrdup("unknown");
	j->major = 0;
	errstr[0] = '\0';
	return 0;
}

static char *
substword(const char *s, size_t slen, const Placeholder *ph, size_t nph)
{
	const char *p, *end = s + slen, *e, *val;
	char *out;
	size_t i, n, len = 0, cap = slen + 32, vl;

	out = xcalloc(cap, 1);
	for (p = s; p < end; ) {
		if (*p == '$' && p + 1 < end && p[1] == '{' && (e = memchr(p + 2, '}', (size_t)(end - p - 2)))) {
			n = (size_t)(e - p - 2);
			val = "";
			for (i = 0; i < nph; i++)
				if (strlen(ph[i].name) == n && !strncmp(ph[i].name, p + 2, n)) {
					val = ph[i].val;
					break;
				}
			vl = strlen(val);
			while (len + vl + 1 > cap) {
				cap *= 2;
				out = xrealloc(out, cap);
			}
			memcpy(out + len, val, vl);
			len += vl;
			p = e + 1;
		} else {
			if (len + 2 > cap) {
				cap *= 2;
				out = xrealloc(out, cap);
			}
			out[len++] = *p++;
		}
	}
	out[len] = 0;
	return out;
}

static int
parseaddress(const char *s, char **host, char **port)
{
	const char *p = s, *e;
	char *pt = NULL, *end;
	long pn = 25565;
	size_t len;

	if (!s || !*s)
		return seterr("empty server address");
	if (s[0] == '[') {
		e = strchr(s + 1, ']');
		if (!e || e == s + 1 || (e[1] && e[1] != ':'))
			return seterr("invalid server address: %s", s);
		p = s + 1;
		len = (size_t)(e - s - 1);
		if (e[1])
			pt = xstrdup(e + 2);
	} else if ((e = strchr(s, ':')) && !strchr(e + 1, ':')) {
		len = (size_t)(e - s);
		pt = xstrdup(e + 1);
	} else {
		len = strlen(s);
	}
	if (!len) {
		free(pt);
		return seterr("invalid server address: %s", s);
	}
	if (pt && *pt) {
		errno = 0;
		pn = strtol(pt, &end, 10);
		if (errno || *pt < '0' || *pt > '9' || *end || pn < 1 || pn > 65535) {
			free(pt);
			return seterr("invalid port in server address: %s", s);
		}
	}
	free(pt);
	*host = xcalloc(len + 1, 1);
	memcpy(*host, p, len);
	*port = strfmt("%ld", pn);
	return 0;
}

static char *
joincp(const Strv *libs, const char *mainjar)
{
	char *cp, *tmp;
	size_t i;

	cp = xstrdup(mainjar);
	for (i = libs->n; i > 0; i--) {
		tmp = strfmt("%s:%s", libs->v[i - 1], cp);
		free(cp);
		cp = tmp;
	}
	return cp;
}

static int
pushsplit(Strv *dst, const char *s)
{
	Strv sp = { 0 };
	size_t i;

	if (strvsplit(&sp, s)) {
		strvfree(&sp);
		return -1;
	}
	for (i = 0; i < sp.n; i++)
		strvpush(dst, xstrdup(sp.v[i]));
	strvfree(&sp);
	return 0;
}

static int
buildgame(Strv *sv, const Profile *p, const Inst *in, const Account *a,
    int mode, const char *world, const char *server,
    const char *assets_root, const char *game_assets)
{
	const char *sp, *player, *token, *uuid;
	char *session, *joinaddr = NULL, *host = NULL, *port = NULL;
	size_t i, len;
	int rc = -1;

	if (mode != LDEMO && !a)
		return seterr("no account selected");
	player = mode == LDEMO ? "Player" : a->name ? a->name : "";
	uuid = mode == LDEMO ? "0000000000000000" "0000000000000000" : a->uuid ? a->uuid : "";
	token = mode == LONLINE && a && a->token && a->token[0] ? a->token : "0";
	session = strfmt("token:%s:%s", token, uuid);
	{
		const Placeholder ph[] = {
			{ "auth_player_name", player },
			{ "auth_session", session },
			{ "auth_access_token", token },
			{ "auth_uuid", uuid },
			{ "user_type", mode == LONLINE ? "msa" : "legacy" },
			{ "user_properties", "{}" },
			{ "version_name", p->mcver ? p->mcver : "" },
			{ "version_type", p->mctype ? p->mctype : "" },
			{ "game_directory", in->gamedir },
			{ "assets_root", assets_root },
			{ "assets_index_name", p->assetid ? p->assetid : "" },
			{ "game_assets", game_assets },
			{ "profile_name", in->name ? in->name : "" },
		};

		sp = p->mcargs;
		while (sp && *sp) {
			sp += strspn(sp, " \t\n\r\f\v");
			if (!*sp)
				break;
			len = strcspn(sp, " \t\n\r\f\v");
			strvpush(sv, substword(sp, len, ph, LEN(ph)));
			sp += len;
		}
	}
	for (i = 0; i < p->tweakers.n; i++) {
		strvpush(sv, xstrdup("--tweakClass"));
		strvpush(sv, xstrdup(p->tweakers.v[i]));
	}
	if (cfgtrue(in, "OverrideWindow")) {
		char *w = instget(in, "MinecraftWinWidth");
		char *h = instget(in, "MinecraftWinHeight");

		if (w && h && *w && *h) {
			strvpush(sv, xstrdup("--width"));
			strvpush(sv, xstrdup(w));
			strvpush(sv, xstrdup("--height"));
			strvpush(sv, xstrdup(h));
		}
		free(w);
		free(h);
	}

	if (!server && !world && cfgtrue(in, "JoinServerOnLaunch")) {
		joinaddr = instget(in, "JoinServerOnLaunchAddress");
		if (joinaddr && joinaddr[0])
			server = joinaddr;
	}
	if (server && *server) {
		if (parseaddress(server, &host, &port))
			goto fail;
		if (strvhas(&p->traits, "feature:is_quick_play_multiplayer")) {
			char *addr = strchr(host, ':') ? strfmt("[%s]:%s", host, port) : strfmt("%s:%s", host, port);

			strvpush(sv, xstrdup("--quickPlayMultiplayer"));
			strvpush(sv, addr);
		} else {
			strvpush(sv, xstrdup("--server"));
			strvpush(sv, host);
			strvpush(sv, xstrdup("--port"));
			strvpush(sv, port);
			host = port = NULL;
		}
	}
	if (world) {
		if (!strvhas(&p->traits, "feature:is_quick_play_singleplayer")) {
			seterr("this version cannot quick-play a singleplayer world");
			goto fail;
		}
		strvpush(sv, xstrdup("--quickPlaySingleplayer"));
		strvpush(sv, xstrdup(world));
	}
	if (mode == LDEMO)
		strvpush(sv, xstrdup("--demo"));
	rc = 0;
fail:
	free(session);
	free(joinaddr);
	free(host);
	free(port);
	return rc;
}

static int
buildargv(Strv *out, const Inst *in, const Account *a, int mode,
    const char *world, const char *server, char **javapath_out, char **javaversion_out)
{
	Profile p = { 0 };
	Java j = { 0 };
	Strv sv = { 0 }, wrap = { 0 };
	char *natdir = NULL, *assets_root = NULL, *game_assets = NULL;
	char *mainjar = NULL, *merged = NULL, *cp = NULL;
	char **srcs = NULL;
	char *excl[] = { "META-INF/", NULL };
	size_t i;
	long minm, maxm;
	int rc = -1;

	if (mode != LDEMO && !a)
		return seterr("no account selected");
	if (metaresolve(&p, in))
		goto fail;
	if (dlrun(&p.dls, "libraries") || metaassets(&p.dls, &p) ||
	    dlrun(&p.dls, "assets") || metavirtual(&p, in, &game_assets) || pickjava(&j, &p, in))
		goto fail;
	natdir = strfmt("%s/natives", in->dir);
	if (rmrf(natdir) || mkdirp(natdir))
		goto fail;
	for (i = 0; i < p.natives.n; i++)
		if (unzip(p.natives.v[i], natdir, "", excl, 0))
			goto fail;
	if (!p.mainjar) {
		seterr("profile has no main jar");
		goto fail;
	}
	mainjar = xstrdup(p.mainjar);
	if (p.jarmods.n > 0) {
		merged = strfmt("%s/bin/minecraft.jar", in->dir);
		if (mkparent(merged))
			goto fail;
		srcs = xcalloc(p.jarmods.n + 2, sizeof *srcs);
		srcs[0] = mainjar;
		for (i = 0; i < p.jarmods.n; i++)
			srcs[i + 1] = p.jarmods.v[i];
		srcs[p.jarmods.n + 1] = NULL;
		if (zipmerge(merged, srcs))
			goto fail;
		free(mainjar);
		mainjar = merged;
		merged = NULL;
		free(srcs);
		srcs = NULL;
	}
	assets_root = datapath("assets");
	strvpush(&sv, xstrdup(j.path));
	minm = minmem;
	maxm = maxmem;
	if (cfgtrue(in, "OverrideMemory")) {
		minm = cfgint(in, "MinMemAlloc", minmem);
		maxm = cfgint(in, "MaxMemAlloc", maxmem);
	}
	if (maxm < minm)
		minm = maxm;
	strvpush(&sv, strfmt("-Xms%ldm", minm));
	strvpush(&sv, strfmt("-Xmx%ldm", maxm));
	if (j.major != 8)
		strvpush(&sv, xstrdup("-Duser.language=en"));
	if (pushsplit(&sv, jvmargs))
		goto fail;
	if (cfgtrue(in, "OverrideJavaArgs")) {
		char *v = instget(in, "JvmArgs");

		if (v && pushsplit(&sv, v)) {
			free(v);
			goto fail;
		}
		free(v);
	}
	for (i = 0; i < p.jvmargs.n; i++)
		strvpush(&sv, xstrdup(p.jvmargs.v[i]));
	if (strvhas(&p.traits, "legacyFML") || p.jarmods.n > 0) {
		strvpush(&sv, xstrdup("-Dfml.ignoreInvalidMinecraftCertificates=true"));
		strvpush(&sv, xstrdup("-Dfml.ignorePatchDiscrepancies=true"));
	}
	strvpush(&sv, strfmt("-Djava.library.path=%s", natdir));
	strvpush(&sv, strfmt("-Djna.tmpdir=%s", natdir));
	strvpush(&sv, strfmt("-Dorg.lwjgl.system.SharedLibraryExtractPath=%s", natdir));
	strvpush(&sv, strfmt("-Dio.netty.native.workdir=%s", natdir));
	if (p.forgeinstaller) {
		strvpush(&sv, strfmt("-Dforgewrapper.librariesDir=%s/libraries", datadir));
		strvpush(&sv, strfmt("-Dforgewrapper.installer=%s", p.forgeinstaller));
		strvpush(&sv, strfmt("-Dforgewrapper.minecraft=%s", mainjar));
		/* jars built by the installer differ in compression when java
		 * uses a system zlib-ng; downloads are verified by us */
		strvpush(&sv, xstrdup("-Dforgewrapper.skipHashCheck=true"));
	}
	strvpush(&sv, xstrdup("-Dminecraft.launcher.brand=minecraft-tui"));
	strvpush(&sv, xstrdup("-Dminecraft.launcher.version=" VERSION));
	cp = joincp(&p.classpath, mainjar);
	strvpush(&sv, xstrdup("-cp"));
	strvpush(&sv, cp);
	cp = NULL;
	strvpush(&sv, xstrdup(p.mainclass ? p.mainclass : ""));
	if (buildgame(&sv, &p, in, a, mode, world, server, assets_root,
	    game_assets ? game_assets : assets_root))
		goto fail;
	if (cfgtrue(in, "OverrideCommands")) {
		char *v = instget(in, "WrapperCommand");

		if (v && pushsplit(&wrap, v)) {
			free(v);
			goto fail;
		}
		free(v);
		if (wrap.n) {
			sv.v = xrealloc(sv.v, (sv.n + wrap.n + 1) * sizeof *sv.v);
			memmove(sv.v + wrap.n, sv.v, (sv.n + 1) * sizeof *sv.v);
			memcpy(sv.v, wrap.v, wrap.n * sizeof *sv.v);
			sv.n += wrap.n;
			free(wrap.v);
			wrap.v = NULL;
			wrap.n = 0;
		}
	}
	if (javapath_out)
		*javapath_out = xstrdup(j.path);
	if (javaversion_out)
		*javaversion_out = xstrdup(j.version ? j.version : "");
	*out = sv;
	memset(&sv, 0, sizeof sv);
	rc = 0;
fail:
	strvfree(&sv);
	strvfree(&wrap);
	free(natdir);
	free(assets_root);
	free(game_assets);
	free(mainjar);
	free(merged);
	free(cp);
	free(srcs);
	free(j.path);
	free(j.version);
	profilefree(&p);
	return rc;
}

int
launchargv(Strv *argv, const Inst *in, const Account *a, int mode,
    const char *world, const char *server)
{
	return buildargv(argv, in, a, mode, world, server, NULL, NULL);
}

static void
logheader(int fd, const char *javapath, const char *javaversion,
    const Strv *argv, const char *token)
{
	char *clean;
	size_t i;
	int secret = token && token[0] && strcmp(token, "0");

	dprintf(fd, "java: %s (%s)\n", javapath, javaversion ? javaversion : "");
	dprintf(fd, "args:");
	for (i = 0; i < argv->n; i++) {
		if (token && token[0] && !strcmp(argv->v[i], token))
			dprintf(fd, " <token>");
		else if (secret) {
			clean = strrepl(argv->v[i], token, "<token>");
			dprintf(fd, " %s", clean);
			free(clean);
		} else
			dprintf(fd, " %s", argv->v[i]);
	}
	dprintf(fd, "\n");
}

static void
resetsignals(void)
{
	struct sigaction sa = { .sa_handler = SIG_DFL };
	sigset_t set;
	int i;

	for (i = 1; i < NSIG; i++)
		if (i != SIGKILL && i != SIGSTOP)
			sigaction(i, &sa, NULL);
	sigemptyset(&set);
	sigprocmask(SIG_SETMASK, &set, NULL);
}

static void
closefds(int keep)
{
	DIR *d;
	struct dirent *de;
	int dfd, fd;
	long max;

	d = opendir("/proc/self/fd");
	if (!d) {
		max = sysconf(_SC_OPEN_MAX);
		if (max < 0 || max > 65536)
			max = 65536;
		for (fd = 3; fd < max; fd++)
			if (fd != keep)
				close(fd);
		return;
	}
	dfd = dirfd(d);
	while ((de = readdir(d))) {
		fd = atoi(de->d_name);
		if (fd > 2 && fd != keep && fd != dfd)
			close(fd);
	}
	closedir(d);
}

static void
setinstenv(const Inst *in, const char *javapath)
{
	setenv("INST_NAME", in->name ? in->name : "", 1);
	setenv("INST_ID", in->id ? in->id : "", 1);
	setenv("INST_DIR", in->dir ? in->dir : "", 1);
	setenv("INST_MC_DIR", in->gamedir ? in->gamedir : "", 1);
	setenv("INST_JAVA", javapath ? javapath : "", 1);
}

static void
stdin_null(void)
{
	int fd = open("/dev/null", O_RDONLY);

	if (fd > 0) {
		dup2(fd, 0);
		close(fd);
	}
}

static int
runsh(const Inst *in, const char *javapath, const char *cmd)
{
	pid_t pid;
	int st;

	if (!cmd || !*cmd)
		return 0;
	pid = fork();
	if (pid < 0)
		return seterr("fork: %s", strerror(errno));
	if (pid == 0) {
		resetsignals();
		stdin_null();
		if (chdir(in->gamedir))
			_exit(127);
		setinstenv(in, javapath);
		execlp("sh", "sh", "-c", cmd, (char *)NULL);
		_exit(127);
	}
	while (waitpid(pid, &st, 0) < 0)
		if (errno != EINTR)
			return seterr("waitpid: %s", strerror(errno));
	if (WIFEXITED(st))
		return WEXITSTATUS(st) ? seterr("command exited with status %d", WEXITSTATUS(st)) : 0;
	return seterr("command killed by signal %d", WTERMSIG(st));
}

static int
runhook(const Inst *in, const char *javapath, const char *key)
{
	char *cmd;
	int r = 0;

	if (!cfgtrue(in, "OverrideCommands"))
		return 0;
	cmd = instget(in, key);
	if (cmd && *cmd)
		r = runsh(in, javapath, cmd);
	free(cmd);
	return r;
}

static ssize_t
readallfd(int fd, char *buf, size_t sz)
{
	size_t len = 0;
	ssize_t n;

	while (len < sz) {
		n = read(fd, buf + len, sz - len);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return seterr("read: %s", strerror(errno));
		}
		if (n == 0)
			break;
		len += (size_t)n;
	}
	return (ssize_t)len;
}

static void
report(int fd)
{
	if (fd >= 0) {
		dprintf(fd, "%s", errstr);
		close(fd);
	}
}

static int
rungame(const Inst *in, const Strv *argv, const char *javapath, int errfd)
{
	struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	struct timespec t0, t1;
	char *pidpath, *old;
	char buf[512], pidbuf[32];
	ssize_t n;
	size_t len;
	pid_t g;
	int lockfd = -1, ep[2], st;
	long total;
	long long ms;
	long duration;

	pidpath = strfmt("%s/mctui.pid", in->dir);
	lockfd = open(pidpath, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (lockfd < 0 || fcntl(lockfd, F_SETLK, &fl) < 0) {
		seterr("cannot lock %s: %s", pidpath, strerror(errno));
		goto fail;
	}
	len = (size_t)snprintf(pidbuf, sizeof pidbuf, "%ld\n", (long)getpid());
	if (ftruncate(lockfd, 0) < 0 || lseek(lockfd, 0, SEEK_SET) < 0 ||
	    write(lockfd, pidbuf, len) != (ssize_t)len) {
		seterr("cannot write %s: %s", pidpath, strerror(errno));
		goto fail;
	}
	free(pidpath);
	pidpath = NULL;
	if (runhook(in, javapath, "PreLaunchCommand"))
		goto fail;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (pipe(ep) < 0) {
		seterr("pipe: %s", strerror(errno));
		goto fail;
	}
	fcntl(ep[0], F_SETFD, FD_CLOEXEC);
	fcntl(ep[1], F_SETFD, FD_CLOEXEC);
	g = fork();
	if (g < 0) {
		seterr("fork: %s", strerror(errno));
		close(ep[0]);
		close(ep[1]);
		goto fail;
	}
	if (g == 0) {
		close(ep[0]);
		close(errfd);
		close(lockfd);
		resetsignals();
		stdin_null();
		if (chdir(in->gamedir)) {
			seterr("chdir %s: %s", in->gamedir, strerror(errno));
			dprintf(ep[1], "%s", errstr);
			_exit(127);
		}
		setinstenv(in, javapath);
		execvp(argv->v[0], argv->v);
		seterr("exec %s: %s", argv->v[0], strerror(errno));
		dprintf(ep[1], "%s", errstr);
		_exit(127);
	}
	close(ep[1]);
	n = readallfd(ep[0], buf, sizeof buf - 1);
	close(ep[0]);
	if (n > 0) {
		buf[n] = 0;
		seterr("%s", buf);
	}
	if (n != 0) {
		waitpid(g, NULL, 0);
		goto fail;
	}
	close(errfd);
	errfd = -1;
	while (waitpid(g, &st, 0) < 0)
		if (errno != EINTR) {
			seterr("waitpid: %s", strerror(errno));
			goto fail;
		}
	if (clock_gettime(CLOCK_MONOTONIC, &t1) == 0 && (ms = (long long)(t1.tv_sec - t0.tv_sec) * 1000 +
	    (t1.tv_nsec - t0.tv_nsec) / 1000000) > 0)
		duration = ms < 1000 ? 1 : (long)(ms / 1000);
	else
		duration = 0;
	old = instget(in, "totalTimePlayed");
	total = old ? strtol(old, NULL, 10) : in->played;
	free(old);
	if (total < 0)
		total = 0;
	total += duration;
	snprintf(buf, sizeof buf, "%ld", total);
	instset(in, "totalTimePlayed", buf);
	snprintf(buf, sizeof buf, "%ld", (long)time(NULL));
	instset(in, "lastTimePlayed", buf);
	runhook(in, javapath, "PostExitCommand");
	close(lockfd);
	if (WIFEXITED(st))
		return WEXITSTATUS(st) ? seterr("game exited with status %d", WEXITSTATUS(st)) : 0;
	return seterr("game killed by signal %d", WTERMSIG(st));
fail:
	free(pidpath);
	report(errfd);
	close(lockfd);
	return -1;
}

static void
supervisor(const Inst *in, const Strv *argv, const char *javapath,
    const char *javaversion, const char *token, int errfd)
{
	char *logpath;
	int logfd;

	resetsignals();
	signal(SIGTERM, SIG_IGN);
	closefds(errfd);
	if (setsid() < 0) {
		seterr("setsid: %s", strerror(errno));
		goto fail;
	}
	logpath = strfmt("%s/mctui.log", in->dir);
	logfd = open(logpath, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	free(logpath);
	if (logfd < 0) {
		seterr("cannot open log: %s", strerror(errno));
		goto fail;
	}
	fchmod(logfd, 0600);
	logheader(logfd, javapath, javaversion, argv, token);
	if (dup2(logfd, 1) < 0 || dup2(logfd, 2) < 0) {
		seterr("cannot redirect output: %s", strerror(errno));
		goto fail;
	}
	if (logfd > 2)
		close(logfd);
	stdin_null();
	rungame(in, argv, javapath, errfd);
	_exit(0);
fail:
	report(errfd);
	_exit(1);
}

pid_t
launchpid(const Inst *in)
{
	struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	char *path, buf[64], *end;
	ssize_t n;
	long v;
	int fd;

	path = strfmt("%s/mctui.pid", in->dir);
	fd = open(path, O_RDONLY);
	free(path);
	if (fd < 0)
		return 0;
	if (fcntl(fd, F_GETLK, &fl) < 0 || fl.l_type == F_UNLCK) {
		close(fd);
		return 0;
	}
	if (fl.l_pid <= 0 && (n = read(fd, buf, sizeof buf - 1)) > 0) {
		buf[n] = 0;
		errno = 0;
		v = strtol(buf, &end, 10);
		if (end != buf && !errno && v > 0)
			fl.l_pid = (pid_t)v;
	}
	close(fd);
	return fl.l_pid > 0 ? fl.l_pid : 0;
}

int
launch(const Inst *in, const Account *a, int mode, const char *world, const char *server, int fg)
{
	Strv argv = { 0 };
	char *javapath = NULL, *javaversion = NULL, pidbuf[32], msg[512];
	const char *token;
	struct timeval tv;
	ssize_t n;
	int pfd[2], rc = -1, st;
	pid_t m;

	if (launchpid(in) != 0)
		return seterr("instance is already running");
	if (mkdirp(in->gamedir))
		return -1;
	if (buildargv(&argv, in, a, mode, world, server, &javapath, &javaversion))
		goto fail;
	token = mode == LONLINE && a && a->token && a->token[0] ? a->token : "0";
	gettimeofday(&tv, NULL);
	snprintf(pidbuf, sizeof pidbuf, "%lld", ((long long)tv.tv_sec) * 1000 + tv.tv_usec / 1000);
	if (instset(in, "lastLaunchTime", pidbuf))
		goto fail;
	if (fg) {
		rc = rungame(in, &argv, javapath, -1);
		goto fail;
	}
	if (pipe(pfd) < 0) {
		seterr("pipe: %s", strerror(errno));
		goto fail;
	}
	fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
	m = fork();
	if (m < 0) {
		seterr("fork: %s", strerror(errno));
		close(pfd[0]);
		close(pfd[1]);
		goto fail;
	}
	if (m == 0) {
		pid_t s;

		close(pfd[0]);
		s = fork();
		if (s < 0) {
			seterr("fork: %s", strerror(errno));
			dprintf(pfd[1], "%s", errstr);
			_exit(1);
		}
		if (s > 0)
			_exit(0);
		supervisor(in, &argv, javapath, javaversion, token, pfd[1]);
		_exit(1);
	}
	close(pfd[1]);
	while (waitpid(m, &st, 0) < 0)
		if (errno != EINTR) {
			seterr("waitpid: %s", strerror(errno));
			close(pfd[0]);
			goto fail;
		}
	n = readallfd(pfd[0], msg, sizeof msg - 1);
	close(pfd[0]);
	if (n < 0)
		goto fail;
	if (n > 0) {
		msg[n] = 0;
		seterr("%s", msg);
		goto fail;
	}
	rc = 0;
fail:
	strvfree(&argv);
	free(javapath);
	free(javaversion);
	return rc;
}

int
launchkill(const Inst *in)
{
	pid_t pid;

	pid = launchpid(in);
	if (pid <= 0)
		return seterr("instance is not running");
	if (kill(-pid, SIGTERM) < 0)
		return seterr("cannot signal process group %ld: %s", (long)pid, strerror(errno));
	return 0;
}
