/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <archive.h>
#include <archive_entry.h>
#if defined(__aarch64__) || defined(__arm64__)
#define TARGET "linux-arm64"
#else
#define TARGET "linux-x64"
#endif
static void put(const char *path, const char *s) { writefile(path, s, strlen(s), 0644); }
static char *sha1s(const char *s, size_t n) { return hash("SHA1", s, n); }
static void
metainfo(int major, const char *name, const char *type, const char *url, const char *sha)
{
	put(datapath("meta/net.adoptium.java/java%d.json", major),
	    strfmt("{\"runtimes\":[{\"runtimeOS\":\"" TARGET "\",\"downloadType\":\"%s\","
	           "\"name\":\"%s\",\"url\":\"%s\",\"checksum\":{\"type\":\"sha1\","
	           "\"hash\":\"%s\"}}]}", type, name, url, sha));
}
static void
mkzip(const char *path, const char *name, const char *data)
{
	struct archive *a = archive_write_new();
	struct archive_entry *e = archive_entry_new();
	archive_write_set_format_zip(a);
	archive_write_open_filename(a, path);
	archive_entry_set_pathname(e, name);
	archive_entry_set_filetype(e, AE_IFREG);
	archive_entry_set_perm(e, 0644);
	archive_entry_set_size(e, strlen(data));
	archive_write_header(a, e);
	archive_write_data(a, data, strlen(data));
	archive_write_close(a);
	archive_write_free(a);
	archive_entry_free(e);
}
static void
sendstr(int fd, const char *s)
{
	write(fd, s, strlen(s));
}
static void
serve(int lfd, const char *root)
{
	char req[1024], *p, *e, *buf;
	ssize_t n;
	size_t len;
	int c;
	for (;;) {
		if ((c = accept(lfd, NULL, NULL)) < 0)
			_exit(0);
		n = read(c, req, sizeof req - 1);
		req[n > 0 ? n : 0] = 0;
		p = strchr(req, ' ');
		e = p ? strchr(p + 1, ' ') : NULL;
		if (e) {
			*e = 0;
			buf = readfile(strfmt("%s%s", root, p + 1), &len);
		} else buf = NULL;
		if (e && buf) {
			sendstr(c, strfmt("HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n"
			                  "Connection: close\r\n\r\n", len));
			write(c, buf, len);
		} else {
			sendstr(c, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n"
			           "Connection: close\r\n\r\n");
		}
		close(c);
	}
}
static const char *ppath;
static void doprobe(void *a) { (void)a; (void)javaprobe(ppath); }
static int probefails(const char *path) { ppath = path; return try(doprobe, NULL) < 0; }
static int imajor;
static void doinstall(void *a) { (void)a; (void)javainstall(imajor); }
static int installfails(int major) { imajor = major; return try(doinstall, NULL) < 0; }
static pid_t srv; static char *tdir;
static void cleanup(void) { if (srv) { kill(srv, SIGTERM); waitpid(srv, NULL, 0); } if (tdir) { setenv("PATH", "/usr/bin:/bin", 1); rmrf(tdir); } }
int
main(void)
{
	char tmpl[] = "./tmp/java-XXXXXX", base[128], prev[32] = "", cwd[4096];
	const char *url;
	char *root, *dir, *www, *fs, *buf, *p;
	Java j;
	Javas js = { 0 };
	struct sockaddr_in a;
	socklen_t alen = sizeof a;
	struct stat st;
	pid_t pid;
	int lfd, one = 1, port;
	size_t i, len, count;
	mkdirs("./tmp");
	CHECK((dir = tempdir(tmpl)) && (root = abspath(dir)));
	tdir = root; atexit(cleanup);
	setenv("HOME", strfmt("%s/home", root), 1);
	setenv("XDG_DATA_HOME", strfmt("%s/xdg", root), 1);
	setenv("MCTUI_DIR", strfmt("%s/mctui", root), 1);
	initdirs(strfmt("%s/data", root));
	mkdirs(strfmt("%s/bin", dir = strfmt("%s/jdk17", root)));
	put(p = strfmt("%s/bin/java", dir), "#!/bin/sh\n");
	put(strfmt("%s/release", dir), "IMPLEMENTOR=\"T\"\nJAVA_VERSION=\"17.0.9\"\n");
	j = javaprobe(p);
	CHECK(j.major == 17 && streq(j.version, "17.0.9"));
	CHECK(symlink(p, buf = strfmt("%s/linkjava", root)) == 0);
	CHECK((j = javaprobe(buf)).major == 17);
	CHECK(probefails(strfmt("%s/missing", root)) && probefails(""));
	mkdirs(strfmt("%s/sub/dir", dir));
	CHECK(javaprobe(strfmt("%s/sub/dir", dir)).version == NULL);
	CHECK(javaprobe(dir).version == NULL);
	mkdirs(strfmt("%s/usrbin", root));
	buf = strfmt("%s/usrbin/java", root);
	CHECK(symlink("../jdk17/bin/java", buf) == 0 && (j = javaprobe(buf)).major == 17);
	put(p = strfmt("%s/bin/java", strfmt("%s/script", root)),
	    "#!/bin/sh\nprintf 'openjdk version \"21.0.5\"\\n' >&2\n");
	CHECK(chmod(p, 0755) == 0 && (j = javaprobe(p)).major == 21);
	dir = strfmt("%s/nojavaver", root);
	mkdirs(strfmt("%s/bin", dir));
	put(p = strfmt("%s/bin/java", dir),
	    "#!/bin/sh\nprintf 'openjdk version \"22.0.1\"\\n' >&2\n");
	CHECK(chmod(p, 0755) == 0);
	put(strfmt("%s/release", dir), "IMPLEMENTOR=\"T\"\n");
	j = javaprobe(p);
	CHECK(j.major == 22 && streq(j.version, "22.0.1"));
	for (i = 0; i < 2; i++) {
		dir = datapath("java/testjre%d", i ? 21 : 17);
		p = strfmt("%s/bin/java", dir);
		put(p, "#!/bin/sh\n");
		CHECK(chmod(p, 0755) == 0);
		put(strfmt("%s/release", dir), strfmt("JAVA_VERSION=\"%d.0.1\"\n", i ? 21 : 17));
	}
	mkdirs(strfmt("%s/home", root));
	mkdirs(strfmt("%s/path", root));
	CHECK(symlink(datapath("java/testjre17/bin/java"), strfmt("%s/path/java", root)) == 0);
	CHECK(setenv("PATH", strfmt("%s/path", root), 1) == 0 && unsetenv("JAVA_HOME") == 0);
	javalist(&js);
	count = 0;
	for (i = 0; i < js.n; i++)
		if (streq(js.v[i].path, datapath("java/testjre17/bin/java")))
			count++;
	CHECK(count == 1);
	j = javafind(jparse("[21, 17]"));
	CHECK(streq(j.path, datapath("java/testjre21/bin/java")));
	CHECK(getcwd(cwd, sizeof cwd));
	CHECK(chdir(strfmt("%s/script/bin", root)) == 0);
	CHECK(setenv("PATH", ":", 1) == 0);
	js = (Javas){ 0 };
	javalist(&js);
	count = 0;
	for (i = 0; i < js.n; i++)
		if (streq(js.v[i].path, "./java") && js.v[i].major == 21)
			count++;
	CHECK(count == 1);
	CHECK(chdir(cwd) == 0);
	CHECK(unsetenv("HOME") == 0);
	js = (Javas){ 0 };
	javalist(&js);
	for (i = 0; i < js.n; i++)
		CHECK(strncmp(js.v[i].path, "/.jdks/", 7) &&
		      strncmp(js.v[i].path, "/.sdkman/", 9));
	CHECK(setenv("HOME", strfmt("%s/home", root), 1) == 0);
	CHECK(setenv("PATH", "/usr/bin:/bin", 1) == 0);
	mkdirs(strfmt("%s/www", root));
	www = strfmt("%s/www", root);
	CHECK((lfd = socket(AF_INET, SOCK_STREAM, 0)) >= 0 &&
	       setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) == 0);
	a = (struct sockaddr_in){ .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	CHECK(bind(lfd, (struct sockaddr *)&a, sizeof a) == 0 && listen(lfd, 16) == 0);
	CHECK(getsockname(lfd, (struct sockaddr *)&a, &alen) == 0);
	port = ntohs(a.sin_port);
	if (!(pid = fork())) {
		signal(SIGPIPE, SIG_IGN);
		alarm(60);
		serve(lfd, www);
		_exit(0);
	}
	CHECK(pid >= 0);
	close(lfd); srv = pid;
	snprintf(base, sizeof base, "http://127.0.0.1:%d", port);
	mkdirs(strfmt("%s/src17/rt17/bin", root));
	put(strfmt("%s/src17/rt17/bin/java", root), "fakejava");
	CHECK(chmod(strfmt("%s/src17/rt17/bin/java", root), 0755) == 0);
	mkdirs(strfmt("%s/src17/rt17/lib", root));
	CHECK(symlink("../bin/java", strfmt("%s/src17/rt17/lib/link", root)) == 0);
	fs = strfmt("%s/test17.zip", www);
	zipdir(fs, strfmt("%s/src17", root), NULL);
	buf = readfile(fs, &len);
	url = strfmt("%s/test17.zip", base);
	metainfo(17, "adoptium17", "archive", url, sha1s(buf, len));
#if defined(__sun) || defined(__FreeBSD__)
	/* java.c refuses to install Linux runtimes on other systems */
	(void)prev; (void)st; (void)mkzip;
	CHECK(installfails(17) && strstr(errstr, "no Java 17 runtime") &&
	      strstr(errstr, "install one yourself"));
	CHECK(!exists(datapath("java/adoptium17")) && !exists(datapath("java/.download")) &&
	      !exists(datapath("java/.new")));
#else
	p = javainstall(17);
	CHECK(streq(p, datapath("java/adoptium17/bin/java")));
	CHECK(streq(readfile(p, NULL), "fakejava") && stat(p, &st) == 0 && (st.st_mode & 0111));
	CHECK(readlink(datapath("java/adoptium17/lib/link"), prev, sizeof prev - 1) > 0 &&
	       streq(prev, "../bin/java") && !exists(datapath("java/.new")) &&
	       !exists(datapath("java/.download")));
	metainfo(8, "badsum8", "archive", url, "0000000000000000000000000000000000000000");
	CHECK(installfails(8) && strstr(errstr, "checksum"));
	CHECK(!exists(datapath("java/badsum8")) && !exists(datapath("java/.new")) &&
	       !exists(datapath("java/.download")));
	metainfo(13, "net13", "archive", strfmt("%s/missing.json", base), "");
	CHECK(installfails(13) && strstr(errstr, "HTTP") && strstr(errstr, "missing.json"));
	CHECK(!exists(datapath("java/net13")));
	mkzip(fs = strfmt("%s/badpath.zip", www), "../escape", "x");
	buf = readfile(fs, &len);
	metainfo(11, "testbad11", "archive", strfmt("%s/badpath.zip", base), sha1s(buf, len));
	put(datapath("java/testbad11/keep"), "keep");
	CHECK(installfails(11) && strstr(errstr, "unsafe path"));
	CHECK(exists(datapath("java/testbad11/keep")) && !exists(datapath("java/.testbad11")) &&
	      !exists(datapath("java/.new")) && !exists(datapath("java/.download")));
	mkdirs(strfmt("%s/badsrc/rt/bin", root));
	CHECK(symlink("../../escape", strfmt("%s/badsrc/rt/bin/link", root)) == 0);
	fs = strfmt("%s/badlink.zip", www);
	zipdir(fs, strfmt("%s/badsrc", root), NULL);
	buf = readfile(fs, &len);
	metainfo(12, "testbad12", "archive", strfmt("%s/badlink.zip", base), sha1s(buf, len));
	CHECK(installfails(12) && strstr(errstr, "unsafe link"));
	CHECK(!exists(datapath("java/testbad12")) && !exists(datapath("java/.testbad12")) &&
	      !exists(datapath("java/.new")) && !exists(datapath("java/.download")));
	mkdirs(strfmt("%s/zsrc/jre/bin", root));
	put(strfmt("%s/zsrc/jre/bin/java", root), "arcjava");
	CHECK(chmod(strfmt("%s/zsrc/jre/bin/java", root), 0755) == 0);
	fs = strfmt("%s/testarc.zip", www);
	zipdir(fs, strfmt("%s/zsrc", root), NULL);
	buf = readfile(fs, &len);
	metainfo(16, "testarc16", "archive", strfmt("%s/testarc.zip", base), sha1s(buf, len));
	p = javainstall(16);
	CHECK(streq(p, datapath("java/testarc16/bin/java")));
	CHECK(streq(readfile(p, NULL), "arcjava") && !exists(datapath("java/.testarc16.archive")));
	CHECK(!exists(datapath("java/.download")) && !exists(datapath("java/.new")));
	CHECK(stat(p, &st) == 0 && (st.st_mode & 0111));
	mkdirs(strfmt("%s/nosrc/rt/lib", root));
	put(strfmt("%s/nosrc/rt/lib/x", root), "x");
	fs = strfmt("%s/nobin.zip", www);
	zipdir(fs, strfmt("%s/nosrc", root), NULL);
	buf = readfile(fs, &len);
	metainfo(16, "testarc16", "archive", strfmt("%s/nobin.zip", base), sha1s(buf, len));
	CHECK(installfails(16) && strstr(errstr, "bin/java"));
	CHECK(exists(datapath("java/testarc16/bin/java")) &&
	      streq(readfile(datapath("java/testarc16/bin/java"), NULL), "arcjava"));
	CHECK(!exists(datapath("java/.new")) && !exists(datapath("java/.download")));
	fs = strfmt("%s/testarc.zip", www);
	buf = readfile(fs, &len);
	metainfo(16, "testarc16", "archive", strfmt("%s/testarc.zip", base), sha1s(buf, len));
	put(datapath("java/testarc16/old"), "old");
	p = javainstall(16);
	CHECK(streq(p, datapath("java/testarc16/bin/java")) &&
	      streq(readfile(p, NULL), "arcjava"));
	CHECK(!exists(datapath("java/testarc16/old")) && !exists(datapath("java/.old")));
	CHECK(!exists(datapath("java/.new")) && !exists(datapath("java/.download")));
#endif
	CHECK(kill(pid, SIGTERM) == 0 && waitpid(pid, NULL, 0) == pid && !(srv = 0));
	return 0;
}
