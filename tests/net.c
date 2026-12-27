/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>


static int
writeall(int fd, const void *buf, size_t n)
{
	const char *p = buf;
	ssize_t w;

	while (n > 0) {
		w = write(fd, p, n);
		if (w < 0)
			return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

static int
writestr(int fd, const char *s)
{
	return writeall(fd, s, strlen(s));
}

static void
reply(int fd, int code, const char *body, size_t len)
{
	char hdr[128];
	int n = snprintf(hdr, sizeof hdr, "HTTP/1.1 %d X\r\nContent-Length: %zu\r\n"
	                 "Connection: close\r\n\r\n", code, len);

	if (n < 0 || writeall(fd, hdr, (size_t)n) < 0)
		_exit(1);
	if (len && writeall(fd, body, len) < 0)
		_exit(1);
	close(fd);
}

static void
serve(int lfd)
{
	static int flaky, gone;
	static const char jbody[] = "{\"x\":\"hello\"}";
	static char req[8192], body[512];
	char path[128], *hend, *cl, *p;
	size_t got, want;
	ssize_t n;
	int fd, i;

	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		fd = accept(lfd, NULL, NULL);
		if (fd < 0)
			_exit(0);
		got = 0;
		while (got < sizeof req - 1) {
			n = read(fd, req + got, sizeof req - 1 - got);
			if (n <= 0)
				break;
			got += (size_t)n;
			req[got] = 0;
			if ((hend = strstr(req, "\r\n\r\n")))
				break;
		}
		if (got == 0) {
			close(fd);
			continue;
		}
		hend = strstr(req, "\r\n\r\n");
		want = 0;
		if (hend && (cl = strstr(req, "Content-Length: ")) && cl < hend)
			want = (size_t)strtoul(cl + 16, NULL, 10);
		while (hend && got - (size_t)(hend + 4 - req) < want && got < sizeof req - 1) {
			n = read(fd, req + got, sizeof req - 1 - got);
			if (n <= 0)
				break;
			got += (size_t)n;
		}
		path[0] = 0;
		sscanf(req, "%*15s %127s", path);
		if (!strcmp(path, "/ok"))
			reply(fd, 200, "hello", 5);
		else if (!strcmp(path, "/json"))
			reply(fd, 200, jbody, sizeof jbody - 1);
		else if (!strcmp(path, "/missing"))
			reply(fd, 404, "nope", 4);
		else if (!strcmp(path, "/redirect")) {
			writestr(fd, "HTTP/1.1 302 X\r\nLocation: /ok\r\n"
			             "Content-Length: 0\r\nConnection: close\r\n\r\n");
			close(fd);
		} else if (!strcmp(path, "/redirbad")) {
			writestr(fd, "HTTP/1.1 302 X\r\nLocation: file:///etc/passwd\r\n"
			             "Content-Length: 0\r\nConnection: close\r\n\r\n");
			close(fd);
		} else if (!strcmp(path, "/flaky")) {
			flaky++;
			if (flaky == 1)
				reply(fd, 500, "err", 3);
			else
				reply(fd, 200, "second", 6);
		} else if (!strcmp(path, "/gone")) {
			gone++;
			if (gone == 1)
				reply(fd, 404, "gone", 4);
			else
				reply(fd, 200, "second", 6);
		} else if (!strncmp(path, "/small/", 7)) {
			i = snprintf(body, sizeof body, "small-%d", atoi(path + 7));
			reply(fd, 200, body, (size_t)i);
		} else if (!strcmp(path, "/echo")) {
			p = hend ? hend + 4 : req;
			i = (int)MIN(want, got - (size_t)(p - req));
			reply(fd, 200, p, (size_t)i);
		} else if (!strcmp(path, "/big")) {
			writestr(fd, "HTTP/1.1 200 X\r\nContent-Length: 1048576\r\n"
			             "Connection: close\r\n\r\n");
			memset(body, 'x', sizeof body);
			for (i = 0; i < 2048; i++)
				if (writeall(fd, body, sizeof body) < 0)
					break;
			close(fd);
		} else
			reply(fd, 404, "unknown", 7);
	}
}

static int
cancelhook(const char *what, long done, long total)
{
	return 1;
}

static int progcalls;
static long progd, progt, firstprogt;
static int
recordhook(const char *what, long done, long total)
{
	if (!progcalls++)
		firstprogt = total;
	progd = done;
	progt = total;
	return 0;
}

static void
checkcontent(const char *path, const char *want)
{
	char *s = readfile(path, NULL);

	CHECK(s && !strcmp(s, want));
}

int
main(void)
{
	struct sockaddr_in a;
	struct timeval tv[2];
	char tmpl[] = "tmp/net.XXXXXX", base[64], url[256], path[512], want[64];
	struct timeval t0, t1;
	char *dir, *body, *s;
	socklen_t alen;
	Dls d = { 0 };
	Json *j;
	struct stat st;
	pid_t pid;
	int lfd, one = 1, st2, i, port;
	long status;

	if (mkdir("tmp", 0755) < 0 && errno != EEXIST)
		CHECK(0);
	CHECK((dir = tempdir(tmpl)));
	CHECK((lfd = socket(AF_INET, SOCK_STREAM, 0)) >= 0);
	CHECK(setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) == 0);
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(bind(lfd, (struct sockaddr *)&a, sizeof a) == 0);
	CHECK(listen(lfd, 128) == 0);
	alen = sizeof a;
	CHECK(getsockname(lfd, (struct sockaddr *)&a, &alen) == 0);
	port = ntohs(a.sin_port);
	CHECK((pid = fork()) >= 0);
	if (pid == 0) {
		alarm(60);
		serve(lfd);
		_exit(0);
	}
	close(lfd);
	snprintf(base, sizeof base, "http://127.0.0.1:%d", port);
	snprintf(url, sizeof url, "%s/ok", base);
	CHECK((body = http(url, NULL, NULL, NULL)) && !strcmp(body, "hello"));
	snprintf(url, sizeof url, "%s/missing", base);
	TRY(http(url, NULL, NULL, NULL)); CHECK(failed && strstr(errstr, url) && strstr(errstr, "404"));
	CHECK((body = http(url, NULL, NULL, &status)) && status == 404 && !strcmp(body, "nope"));
	snprintf(url, sizeof url, "%s/redirect", base);
	CHECK((body = http(url, NULL, NULL, &status)) && status == 200 && !strcmp(body, "hello"));
	snprintf(url, sizeof url, "%s/redirbad", base);
	TRY(http(url, NULL, NULL, NULL)); CHECK(failed && *errstr);
	snprintf(url, sizeof url, "%s/echo", base);
	CHECK((body = http(url, NULL, "a=b", &status)) && status == 200 && !strcmp(body, "a=b"));
	progress = cancelhook;
	snprintf(url, sizeof url, "%s/big", base);
	TRY(http(url, NULL, NULL, NULL)); CHECK(failed && !strcmp(errstr, "cancelled"));
	progress = NULL;

	for (i = 0; i < 100; i++) {
		s = strfmt("small-%d", i);
		dladd(&d, strfmt("%s/small/%d", base, i), strfmt("%s/s%03d.txt", dir, i),
		      hash("SHA1", s, strlen(s)), (long)strlen(s), 0);
	}
	snprintf(path, sizeof path, "%s/nosize.txt", dir);
	snprintf(url, sizeof url, "%s/ok", base);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "hello", 5), 0, 0);
	snprintf(path, sizeof path, "%s/skip.txt", dir);
	writefile(path, "cached", 6, 0644);
	dladd(&d, "http://127.0.0.1:1/bad", xstrdup(path), NULL, 6, 0);
	snprintf(path, sizeof path, "%s/dup.txt", dir);
	dladd(&d, xstrdup(url), xstrdup(path), NULL, 5, 1);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "hello", 5), 0, 1);
	snprintf(path, sizeof path, "%s/exec.txt", dir);
	writefile(path, "hello", 5, 0644);
	dladd(&d, "http://127.0.0.1:1/bad", xstrdup(path), "00", 5, 1);
	TRY(dlrun(&d, "test")); CHECK(!failed);
	for (i = 0; i < 100; i++) {
		snprintf(path, sizeof path, "%s/s%03d.txt", dir, i);
		snprintf(want, sizeof want, "small-%d", i);
		checkcontent(path, want);
	}
	CHECK(stat(strfmt("%s/dup.txt", dir), &st) == 0 && (st.st_mode & 0777) == 0755);
	checkcontent(strfmt("%s/dup.txt", dir), "hello");
	CHECK(stat(strfmt("%s/exec.txt", dir), &st) == 0 && (st.st_mode & 0777) == 0755);
	checkcontent(strfmt("%s/nosize.txt", dir), "hello");
	checkcontent(strfmt("%s/skip.txt", dir), "cached");
	CHECK(!exists(strfmt("%s/nosize.txt.part", dir)));
	d = (Dls){ 0 };

	/* duplicates merge their fields; progress counts every unique file once and ends at done == total */
	snprintf(path, sizeof path, "%s/pre.txt", dir);
	writefile(path, "hello", 5, 0644);
	dladd(&d, "http://127.0.0.1:1/bad", xstrdup(path), NULL, 5, 0);
	snprintf(path, sizeof path, "%s/merge.txt", dir);
	dladd(&d, strfmt("%s/small/1", base), xstrdup(path), hash("SHA1", "small-1", 7), 0, 0);
	dladd(&d, strfmt("%s/missing", base), xstrdup(path), NULL, 7, 1);
	snprintf(path, sizeof path, "%s/p0.txt", dir);
	dladd(&d, strfmt("%s/small/0", base), xstrdup(path), hash("SHA1", "small-0", 7), 7, 0);
	progcalls = 0;
	progress = recordhook;
	TRY(dlrun(&d, "prog")); CHECK(!failed);
	progress = NULL;
	CHECK(progcalls > 0 && firstprogt == 3 && progd == 3 && progt == 3);
	checkcontent(strfmt("%s/pre.txt", dir), "hello");
	checkcontent(strfmt("%s/p0.txt", dir), "small-0");
	checkcontent(strfmt("%s/merge.txt", dir), "small-1");
	CHECK(stat(strfmt("%s/merge.txt", dir), &st) == 0 && (st.st_mode & 0777) == 0755);
	d = (Dls){ 0 };

	snprintf(url, sizeof url, "%s/gone", base);
	snprintf(path, sizeof path, "%s/gone.txt", dir);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "second", 6), 6, 0);
	TRY(dlrun(&d, "gone")); CHECK(failed && strstr(errstr, url) && strstr(errstr, "404"));
	CHECK(!exists(path) && !exists(strfmt("%s.part", path)));
	d = (Dls){ 0 };

	snprintf(url, sizeof url, "%s/flaky", base);
	snprintf(path, sizeof path, "%s/retry.txt", dir);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "second", 6), 6, 0);
	CHECK(gettimeofday(&t0, NULL) == 0);
	TRY(dlrun(&d, "retry")); CHECK(!failed);
	CHECK(gettimeofday(&t1, NULL) == 0);
	CHECK((t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_usec - t0.tv_usec) >= 100000);
	checkcontent(path, "second");
	d = (Dls){ 0 };

	snprintf(url, sizeof url, "%s/ok", base);
	snprintf(path, sizeof path, "%s/mismatch.txt", dir);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "wrong", 5), 0, 0);
	TRY(dlrun(&d, "bad")); CHECK(failed && strstr(errstr, url) && strstr(errstr, "checksum"));
	CHECK(!exists(path) && !exists(strfmt("%s.part", path)));
	d = (Dls){ 0 };

	snprintf(path, sizeof path, "%s/isdir", dir);
	CHECK(mkdir(path, 0755) == 0);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "hello", 5), 5, 0);
	TRY(dlrun(&d, "rename")); CHECK(failed);
	CHECK(!exists(strfmt("%s.part", path)));
	d = (Dls){ 0 };

	snprintf(path, sizeof path, "%s/cancel.txt", dir);
	dladd(&d, xstrdup(url), xstrdup(path), hash("SHA1", "hello", 5), 5, 0);
	progress = cancelhook;
	TRY(dlrun(&d, "cancel")); CHECK(failed && !strcmp(errstr, "cancelled"));
	progress = NULL;
	CHECK(!exists(path) && !exists(strfmt("%s.part", path)));
	d = (Dls){ 0 };

	snprintf(url, sizeof url, "%s/json", base);
	snprintf(path, sizeof path, "%s/corrupt.json", dir);
	writefile(path, "{bad", 4, 0644);
	CHECK((j = fetch(url, path, 3600)) && streq(jstr(j, "x"), "hello"));
	checkcontent(path, "{\"x\":\"hello\"}");
	snprintf(path, sizeof path, "%s/cache.json", dir);
	CHECK((j = fetch(url, path, 0)) && streq(jstr(j, "x"), "hello"));
	checkcontent(path, "{\"x\":\"hello\"}");
	snprintf(url, sizeof url, "%s/missing", base);
	TRY(fetch(url, strfmt("%s/nocache.json", dir), 0)); CHECK(failed && *errstr);
	snprintf(url, sizeof url, "%s/json", base);
	CHECK(kill(pid, SIGTERM) == 0 && waitpid(pid, &st2, 0) == pid);
	tv[0].tv_sec = time(NULL) - 7200;
	tv[0].tv_usec = 0;
	tv[1] = tv[0];
	CHECK(utimes(path, tv) == 0);
	CHECK((j = fetch(url, path, 3600)) && streq(jstr(j, "x"), "hello"));
	tv[0].tv_sec = time(NULL);
	tv[1] = tv[0];
	CHECK(utimes(path, tv) == 0);
	CHECK((j = fetch(url, path, 3600)) && streq(jstr(j, "x"), "hello"));
	TRY(rmrf(dir)); CHECK(!failed);
	return 0;
}
