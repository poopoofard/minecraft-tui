/* See LICENSE file for copyright and license details. */
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "util.h"
#include "net.h"

static int
writestr(int fd, const char *s)
{
	size_t n = strlen(s);
	ssize_t w;

	while (n) {
		w = write(fd, s, n);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		s += w;
		n -= (size_t)w;
	}
	return 0;
}

static void
respondn(int fd, int code, const char *body, size_t len)
{
	char hdr[256];
	ssize_t n;

	n = snprintf(hdr, sizeof hdr,
	             "HTTP/1.1 %d %s\r\nContent-Length: %zu\r\n"
	             "Connection: close\r\n\r\n",
	             code, code == 200 ? "OK" : "Error", len);
	if (n > 0)
		writestr(fd, hdr);
	if (len)
		writestr(fd, body);
	close(fd);
}

static void
respond(int fd, int code, const char *body)
{
	respondn(fd, code, body, strlen(body));
}

static void
serve(int lfd)
{
	static int flaky;
	char req[8192], path[512], method[32], body[512], hdr[128];
	char *hend, *cl, *p;
	size_t got, hlen, have, want;
	long clen;
	ssize_t n;
	int fd, i;

	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		fd = accept(lfd, NULL, NULL);
		if (fd < 0) {
			if (errno == EINTR)
				continue;
			_exit(0);
		}
		got = 0;
		req[0] = '\0';
		while (got < sizeof req - 1) {
			n = read(fd, req + got, sizeof req - 1 - got);
			if (n <= 0)
				break;
			got += (size_t)n;
			req[got] = '\0';
			if (strstr(req, "\r\n\r\n"))
				break;
		}
		if (got == 0) {
			close(fd);
			continue;
		}
		path[0] = '\0';
		method[0] = '\0';
		sscanf(req, "%31s %511s", method, path);
		clen = 0;
		have = 0;
		hlen = 0;
		want = 0;
		hend = strstr(req, "\r\n\r\n");
		if (hend) {
			hlen = (size_t)(hend + 4 - req);
			have = got - hlen;
			cl = strstr(req, "Content-Length: ");
			if (cl && cl < hend)
				clen = strtol(cl + 16, NULL, 10);
			if (clen < 0)
				clen = 0;
			want = (size_t)clen;
			while (have < want && got < sizeof req - 1) {
				n = read(fd, req + got,
				         sizeof req - 1 - got);
				if (n <= 0)
					break;
				got += (size_t)n;
				have += (size_t)n;
				req[got] = '\0';
			}
		}
		if (strcmp(path, "/ok") == 0) {
			respond(fd, 200, "hello");
		} else if (strcmp(path, "/missing") == 0) {
			respond(fd, 404, "nope");
		} else if (strcmp(path, "/redirect") == 0) {
			writestr(fd, "HTTP/1.1 302 Found\r\nLocation: /ok\r\n"
			         "Content-Length: 0\r\nConnection: close\r\n\r\n");
			close(fd);
		} else if (strcmp(path, "/flaky") == 0) {
			flaky++;
			if (flaky == 1)
				respond(fd, 500, "server error");
			else
				respond(fd, 200, "second");
		} else if (strncmp(path, "/small/", 7) == 0) {
			i = atoi(path + 7);
			snprintf(body, sizeof body, "small-%d", i);
			respond(fd, 200, body);
		} else if (strcmp(path, "/echo") == 0) {
			p = req + hlen;
			if (want > sizeof body)
				want = sizeof body;
			if (have > want)
				have = want;
			memcpy(body, p, have);
			respondn(fd, 200, body, have);
		} else if (strcmp(path, "/big") == 0) {
			snprintf(hdr, sizeof hdr,
			         "HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\n"
			         "Connection: close\r\n\r\n");
			if (writestr(fd, hdr) == 0) {
				memset(body, 'x', sizeof body);
				for (i = 0; i < 2048; i++)
					if (writestr(fd, body) < 0)
						break;
			}
			close(fd);
		} else {
			respond(fd, 404, "unknown");
		}
	}
}

static int
cancelhook(const char *what, long done, long total)
{
	return 1;
}

static void
checkcontent(const char *path, const char *want)
{
	char *s;

	s = readfile(path, NULL);
	assert(s != NULL);
	assert(strcmp(s, want) == 0);
	free(s);
}

int
main(void)
{
	struct sockaddr_in a;
	struct timeval tv[2];
	char tmpl[] = "tmp/net.XXXXXX";
	char base[128], url[256], path[512], part[600], want[64], sha[41];
	char *dir, *body;
	socklen_t alen;
	Dls d;
	pid_t pid;
	int lfd, one = 1, st, i, port;
	long status;

	assert(netinit() == 0);
	assert(mkdir("tmp", 0755) == 0 || errno == EEXIST);
	dir = mkdtemp(tmpl);
	assert(dir != NULL);

	lfd = socket(AF_INET, SOCK_STREAM, 0);
	assert(lfd >= 0);
	assert(setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one,
	                  sizeof one) == 0);
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = 0;
	assert(bind(lfd, (struct sockaddr *)&a, sizeof a) == 0);
	assert(listen(lfd, 128) == 0);
	alen = sizeof a;
	assert(getsockname(lfd, (struct sockaddr *)&a, &alen) == 0);
	port = ntohs(a.sin_port);
	pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		alarm(60);
		serve(lfd);
		_exit(0);
	}
	close(lfd);
	snprintf(base, sizeof base, "http://127.0.0.1:%d", port);

	snprintf(url, sizeof url, "%s/ok", base);
	body = httpget(url, NULL, NULL);
	assert(body != NULL && strcmp(body, "hello") == 0);
	free(body);

	snprintf(url, sizeof url, "%s/missing", base);
	body = httpget(url, NULL, NULL);
	assert(body == NULL);
	assert(strstr(errstr, url) != NULL);
	assert(strstr(errstr, "404") != NULL);

	body = httpget(url, NULL, &status);
	assert(body != NULL && status == 404 && strcmp(body, "nope") == 0);
	free(body);

	snprintf(url, sizeof url, "%s/redirect", base);
	body = httpget(url, NULL, &status);
	assert(body != NULL && status == 200 && strcmp(body, "hello") == 0);
	free(body);

	snprintf(url, sizeof url, "%s/echo", base);
	body = httppost(url, NULL, "a=b", &status);
	assert(body != NULL && status == 200 && strcmp(body, "a=b") == 0);
	free(body);

	progresshook = cancelhook;
	snprintf(url, sizeof url, "%s/big", base);
	body = httpget(url, NULL, NULL);
	assert(body == NULL);
	assert(strcmp(errstr, "cancelled") == 0);
	progresshook = NULL;

	memset(&d, 0, sizeof d);
	for (i = 0; i < 200; i++) {
		snprintf(want, sizeof want, "small-%d", i);
		sha1buf(want, strlen(want), sha);
		snprintf(url, sizeof url, "%s/small/%d", base, i);
		snprintf(path, sizeof path, "%s/s%03d.txt", dir, i);
		dladd(&d, url, path, sha, (long)strlen(want), 0);
	}
	snprintf(url, sizeof url, "%s/ok", base);
	snprintf(path, sizeof path, "%s/nosize.txt", dir);
	sha1buf("hello", 5, sha);
	dladd(&d, url, path, sha, 0, 0);
	snprintf(path, sizeof path, "%s/skip.txt", dir);
	assert(writefile(path, "cached", 6, 0644) == 0);
	dladd(&d, "http://127.0.0.1:1/bad", path, NULL, 6, 0);
	assert(dlrun(&d, "test") == 0);
	for (i = 0; i < 200; i++) {
		snprintf(want, sizeof want, "small-%d", i);
		snprintf(path, sizeof path, "%s/s%03d.txt", dir, i);
		checkcontent(path, want);
	}
	snprintf(path, sizeof path, "%s/nosize.txt", dir);
	checkcontent(path, "hello");
	snprintf(path, sizeof path, "%s/skip.txt", dir);
	checkcontent(path, "cached");
	snprintf(part, sizeof part, "%s/nosize.txt.part", dir);
	assert(!exists(part));
	dlfree(&d);

	memset(&d, 0, sizeof d);
	snprintf(url, sizeof url, "%s/flaky", base);
	snprintf(path, sizeof path, "%s/retry.txt", dir);
	sha1buf("second", 6, sha);
	dladd(&d, url, path, sha, 6, 0);
	assert(dlrun(&d, "retry") == 0);
	checkcontent(path, "second");
	dlfree(&d);

	memset(&d, 0, sizeof d);
	snprintf(url, sizeof url, "%s/ok", base);
	snprintf(path, sizeof path, "%s/mismatch.txt", dir);
	sha1buf("wrong", 5, sha);
	dladd(&d, url, path, sha, 0, 0);
	assert(dlrun(&d, "bad") < 0);
	assert(strstr(errstr, url) != NULL);
	assert(strstr(errstr, "sha1") != NULL);
	assert(!exists(path));
	snprintf(part, sizeof part, "%s/mismatch.txt.part", dir);
	assert(!exists(part));
	dlfree(&d);

	memset(&d, 0, sizeof d);
	snprintf(path, sizeof path, "%s/cancel.txt", dir);
	sha1buf("hello", 5, sha);
	dladd(&d, url, path, sha, 5, 0);
	progresshook = cancelhook;
	assert(dlrun(&d, "cancel") < 0);
	assert(strcmp(errstr, "cancelled") == 0);
	progresshook = NULL;
	assert(!exists(path));
	snprintf(part, sizeof part, "%s/cancel.txt.part", dir);
	assert(!exists(part));
	dlfree(&d);

	snprintf(url, sizeof url, "%s/ok", base);
	snprintf(path, sizeof path, "%s/cache.json", dir);
	body = httpcached(url, path, 0);
	assert(body != NULL && strcmp(body, "hello") == 0);
	free(body);
	checkcontent(path, "hello");

	snprintf(part, sizeof part, "%s/nocache.json", dir);
	assert(kill(pid, SIGTERM) == 0);
	assert(waitpid(pid, &st, 0) == pid);

	tv[0].tv_sec = time(NULL) - 7200;
	tv[0].tv_usec = 0;
	tv[1] = tv[0];
	assert(utimes(path, tv) == 0);
	body = httpcached(url, path, 3600);
	assert(body != NULL && strcmp(body, "hello") == 0);
	free(body);

	tv[0].tv_sec = time(NULL);
	tv[1] = tv[0];
	assert(utimes(path, tv) == 0);
	body = httpcached(url, path, 3600);
	assert(body != NULL && strcmp(body, "hello") == 0);
	free(body);

	body = httpcached(url, part, 0);
	assert(body == NULL);
	assert(errstr[0] != '\0');

	assert(rmrf(dir) == 0);
	netfree();
	return 0;
}
