/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "util.h"

static int
testhook(const char *what, long done, long total)
{
	if (what && !strcmp(what, "w") && done == 1 && total == 2)
		return 7;
	return 0;
}

static void
teststrings(void)
{
	char *s;

	s = strfmt("%s=%d", "x", 42);
	assert(s && !strcmp(s, "x=42"));
	free(s);
	s = strrepl("a-b-a", "a", "xy");
	assert(s && !strcmp(s, "xy-b-xy"));
	free(s);
	s = strrepl("abc", "", "-");
	assert(s && !strcmp(s, "abc"));
	free(s);
	s = strrepl("aaaa", "aa", "b");
	assert(s && !strcmp(s, "bb"));
	free(s);
	assert(xstrdup(NULL) == NULL);
	assert(hassuffix("foo.tar.gz", ".gz"));
	assert(!hassuffix("foo", ".gz"));
	assert(hassuffix("x", ""));
	assert(!hassuffix("", "x"));
	assert(seterr("e%d", 5) == -1);
	assert(!strcmp(errstr, "e5"));
}

static void
teststrv(void)
{
	Strv sv = { NULL, 0 };
	Strv w = { NULL, 0 };
	char *s;
	size_t i;

	for (i = 0; i < 300; i++) {
		s = strfmt("w%zu", i);
		strvpush(&sv, s);
		assert(sv.v[sv.n] == NULL);
	}
	assert(sv.n == 300);
	for (i = 0; i < 300; i++) {
		s = strfmt("w%zu", i);
		assert(!strcmp(sv.v[i], s));
		free(s);
	}
	strvfree(&sv);
	assert(sv.v == NULL && sv.n == 0);
	strvfree(&sv);

	assert(strvsplit(&w, "  a 'b c' \"d e\" f\\ g \"\" h\"i j\"k  ") == 0);
	assert(w.n == 6);
	assert(!strcmp(w.v[0], "a"));
	assert(!strcmp(w.v[1], "b c"));
	assert(!strcmp(w.v[2], "d e"));
	assert(!strcmp(w.v[3], "f g"));
	assert(!strcmp(w.v[4], ""));
	assert(!strcmp(w.v[5], "hi jk"));
	assert(w.v[6] == NULL);
	strvfree(&w);
	assert(strvsplit(&w, "\"a\\\"b\" \"x\\\\y\" 'a\\b'") == 0);
	assert(w.n == 3);
	assert(!strcmp(w.v[0], "a\"b"));
	assert(!strcmp(w.v[1], "x\\y"));
	assert(!strcmp(w.v[2], "a\\b"));
	strvfree(&w);
	assert(strvsplit(&w, "ok 'unclosed") == -1);
	assert(w.n == 1 && !strcmp(w.v[0], "ok"));
	strvfree(&w);
}

static void
testfiles(const char *dir)
{
	char *sub, *f, *buf, *sec, *deep, *parent, *bad;
	size_t len;
	struct stat st;
	Strv ls = { NULL, 0 };

	sub = strfmt("%s/a/b/c", dir);
	assert(!exists(sub));
	assert(mkdirp(sub) == 0);
	assert(mkdirp(sub) == 0);
	assert(isdir(sub) && exists(sub));
	f = strfmt("%s/a/b/c/txt", dir);
	assert(writefile(f, "hello", 5, 0640) == 0);
	assert(exists(f) && !isdir(f));
	assert(stat(f, &st) == 0 && (st.st_mode & 07777) == 0640);
	len = 999;
	buf = readfile(f, &len);
	assert(buf && len == 5 && !memcmp(buf, "hello", 5) && buf[5] == '\0');
	free(buf);
	sec = strfmt("%s/a/sec", dir);
	assert(writefile(sec, "secret", 6, 0600) == 0);
	assert(stat(sec, &st) == 0 && (st.st_mode & 07777) == 0600);
	assert(writefile(sec, "new", 3, 0660) == 0);
	assert(stat(sec, &st) == 0 && (st.st_mode & 07777) == 0660);
	buf = readfile(sec, &len);
	assert(buf && len == 3 && !strcmp(buf, "new"));
	free(buf);
	assert(mkdirp(f) == -1);
	buf = readfile(f, NULL);
	assert(buf != NULL);
	free(buf);
	free(f);
	bad = strfmt("%s/empty", dir);
	assert(writefile(bad, "", 0, 0600) == 0);
	buf = readfile(bad, &len);
	assert(buf && len == 0 && buf[0] == '\0');
	free(buf);
	free(bad);
	bad = strfmt("%s/missing", dir);
	assert(readfile(bad, &len) == NULL);
	free(bad);
	deep = strfmt("%s/x/y/z.txt", dir);
	assert(mkparent(deep) == 0);
	parent = strfmt("%s/x/y", dir);
	assert(isdir(parent));
	assert(!exists(deep));
	free(parent);
	free(deep);
	parent = strfmt("%s/dlist", dir);
	assert(mkdirp(parent) == 0);
	f = strfmt("%s/b", parent);
	assert(writefile(f, "1", 1, 0644) == 0);
	free(f);
	f = strfmt("%s/A", parent);
	assert(writefile(f, "1", 1, 0644) == 0);
	free(f);
	f = strfmt("%s/c", parent);
	assert(writefile(f, "1", 1, 0644) == 0);
	free(f);
	assert(listdir(&ls, parent) == 0);
	assert(ls.n == 3 && !strcmp(ls.v[0], "A") &&
	       !strcmp(ls.v[1], "b") && !strcmp(ls.v[2], "c"));
	assert(ls.v[3] == NULL);
	strvfree(&ls);
	bad = strfmt("%s/nothere", dir);
	assert(listdir(&ls, bad) == -1);
	free(bad);
	free(parent);
	free(sec);
	free(sub);
}

static void
testtree(const char *dir)
{
	char *outside, *tree, *ln, *dangling, *src, *sub, *file, *link, *dst;
	char *dsub, *dfile, *dlink, *inside, *dotdot, *cpfile, *cpdir, *content;
	char buf[32];
	ssize_t n;
	struct stat st;

	outside = strfmt("%s/outside", dir);
	assert(writefile(outside, "keep", 4, 0600) == 0);
	tree = strfmt("%s/tree", dir);
	assert(mkdirp(tree) == 0);
	file = strfmt("%s/a", tree);
	assert(writefile(file, "x", 1, 0640) == 0);
	ln = strfmt("%s/link", tree);
	assert(symlink(outside, ln) == 0);
	dangling = strfmt("%s/dangling", tree);
	assert(symlink("missing", dangling) == 0);
	assert(rmrf(tree) == 0);
	assert(!exists(tree));
	assert(exists(outside));
	assert(rmrf(tree) == 0);
	free(file);
	free(ln);
	free(dangling);
	free(tree);

	src = strfmt("%s/src", dir);
	assert(mkdirp(src) == 0);
	sub = strfmt("%s/sub", src);
	assert(mkdir(sub, 0750) == 0);
	file = strfmt("%s/f", sub);
	assert(writefile(file, "data", 4, 0640) == 0);
	link = strfmt("%s/ln", sub);
	assert(symlink("f", link) == 0);
	dst = strfmt("%s/dst", dir);
	assert(cprf(src, dst) == 0);
	assert(isdir(dst));
	dsub = strfmt("%s/sub", dst);
	assert(isdir(dsub));
	assert(stat(dsub, &st) == 0 && (st.st_mode & 07777) == 0750);
	dfile = strfmt("%s/f", dsub);
	content = readfile(dfile, NULL);
	assert(content != NULL && !strcmp(content, "data"));
	free(content);
	assert(stat(dfile, &st) == 0 && (st.st_mode & 07777) == 0640);
	dlink = strfmt("%s/ln", dsub);
	assert(lstat(dlink, &st) == 0 && S_ISLNK(st.st_mode));
	n = readlink(dlink, buf, sizeof buf - 1);
	assert(n == 1 && buf[0] == 'f');
	buf[n] = '\0';
	inside = strfmt("%s/inside", src);
	assert(cprf(src, inside) < 0);
	assert(!exists(inside));
	assert(cprf(src, src) < 0);
	dotdot = strfmt("%s/../src/x", src);
	assert(cprf(src, dotdot) < 0);
	free(inside);
	free(dotdot);
	cpfile = strfmt("%s/cpfile", dir);
	assert(cprf(file, cpfile) == 0);
	assert(stat(cpfile, &st) == 0 && (st.st_mode & 07777) == 0640);
	free(cpfile);
	cpdir = strfmt("%s/cplink", dir);
	assert(cprf(link, cpdir) == 0);
	assert(lstat(cpdir, &st) == 0 && S_ISLNK(st.st_mode));
	free(cpdir);
	free(dlink);
	free(dfile);
	free(dsub);
	free(dst);
	free(link);
	free(file);
	free(sub);
	free(src);
	free(outside);
}

static void
testhashes(const char *dir)
{
	unsigned char md[16];
	char hex[41];
	char *f;
	static const char longmsg[] =
		"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";

	sha1buf("", 0, hex);
	assert(!strcmp(hex, "da39a3ee5e6b4b0d3255bfef95601890afd80709"));
	sha1buf("abc", 3, hex);
	assert(!strcmp(hex, "a9993e364706816aba3e25717850c26c9cd0d89d"));
	sha1buf(longmsg, strlen(longmsg), hex);
	assert(!strcmp(hex, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
	{
		char *a = xcalloc(1000, 1);

		memset(a, 'a', 1000);
		sha1buf(a, 1000, hex);
		assert(!strcmp(hex, "291e9a6c66994949b57ba5e650361e98fc36b1ba"));
		free(a);
	}
	f = strfmt("%s/sha", dir);
	assert(writefile(f, "abc", 3, 0600) == 0);
	assert(sha1file(f, hex) == 0);
	assert(!strcmp(hex, "a9993e364706816aba3e25717850c26c9cd0d89d"));
	{
		char *missing = strfmt("%s/nope", dir);

		assert(sha1file(missing, hex) == -1);
		assert(hex[0] == '\0');
		free(missing);
	}
	free(f);

	md5buf("", 0, md);
	assert(!memcmp(md, "\xd4\x1d\x8c\xd9\x8f\x00\xb2\x04\xe9\x80\x09\x98"
			   "\xec\xf8\x42\x7e", 16));
	md5buf("abc", 3, md);
	assert(!memcmp(md, "\x90\x01\x50\x98\x3c\xd2\x4f\xb0\xd6\x96\x3f\x7d"
			   "\x28\xe1\x7f\x72", 16));
	md5buf("message digest", 14, md);
	assert(!memcmp(md, "\xf9\x6b\x69\x7d\x7c\xb7\x93\x8d\x52\x5a\x2f\x31"
			   "\xaa\xf1\x61\xd0", 16));
	md5buf("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
	       "0123456789", 62, md);
	assert(!memcmp(md, "\xd1\x74\xab\x98\xd2\x77\xd9\xf5\xa5\x61\x1c\x2c"
			   "\x9f\x41\x9d\x9f", 16));
}

static void
testmisc(void)
{
	char *s;

	assert(safepath("a/b.txt") == 1);
	assert(safepath(".") == 1);
	assert(safepath("a/./b") == 1);
	assert(safepath("a//b") == 1);
	assert(safepath("...") == 1);
	assert(safepath("") == 0);
	assert(safepath(NULL) == 0);
	assert(safepath("/a") == 0);
	assert(safepath("..") == 0);
	assert(safepath("../a") == 0);
	assert(safepath("a/../b") == 0);
	assert(safepath("a/..") == 0);
	assert(safepath("a\\b") == 0);
	assert(safepath("a\nb") == 0);
	assert(safepath("a\x1f") == 0);
	assert(safepath("a\x7f") == 0);

	s = urlencode("a b/c?d=e&f");
	assert(s && !strcmp(s, "a%20b%2Fc%3Fd%3De%26f"));
	free(s);
	s = urlencode("AZaz09-_.~");
	assert(s && !strcmp(s, "AZaz09-_.~"));
	free(s);
	s = urlencode("");
	assert(s && !strcmp(s, ""));
	free(s);
	s = urlencode("\xc3\xa9");
	assert(s && !strcmp(s, "%C3%A9"));
	free(s);
	assert(urlencode(NULL) == NULL);

	assert(progress("none", 1, 2) == 0);
	progresshook = testhook;
	assert(progress("w", 1, 2) == 7);
	assert(progress("x", 1, 2) == 0);
	progresshook = NULL;
}

static void
testdirs(const char *dir)
{
	char *ov, *want, *got;

	ov = strfmt("%s/data", dir);
	assert(initdirs(ov) == 0);
	free(ov);
	assert(datadir && datadir[0] == '/');
	assert(isdir(datadir));
	got = datapath("a/%d", 7);
	want = strfmt("%s/a/7", datadir);
	assert(!strcmp(got, want));
	free(got);
	free(want);
	assert(rmrf(datadir) == 0);
	free(datadir);
	datadir = NULL;
}

int
main(void)
{
	char dir[] = "tmp/util.XXXXXX";

	assert(mkdirp("tmp") == 0);
	assert(mkdtemp(dir) != NULL);
	teststrings();
	teststrv();
	testfiles(dir);
	testtree(dir);
	testhashes(dir);
	testmisc();
	testdirs(dir);
	assert(rmrf(dir) == 0);
	return 0;
}
