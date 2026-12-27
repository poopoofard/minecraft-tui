/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
static void
testmem(void)
{
	void *a = memmark(), *b;
	char *s = xstrdup("outer"), *t = (b = memmark(), xrealloc(NULL, 10));
	s = xrealloc(s, 100000); /* keeps its place below b */
	CHECK(xrealloc(t, 200000));
	memfree(b);
	CHECK(!strcmp(s, "outer"));
	xcalloc(10, 10);
	memfree(a);
	xcalloc(1, 1);
}
static void
teststr(void)
{
	Strv v = { 0 };

	CHECK(!strcmp(strrepl("a.b..c", ".", "::"), "a::b::::c") && !strcmp(strrepl("x", "y", "z"), "x"));
	CHECK(!strcmp(strrepl("abc", "", "x"), "abc") && !strcmp(strrepl("abc", "b", ""), "ac"));
	CHECK(hassuffix("a.zip", ".zip") && hassuffix("A.ZIP", ".zip") && !hassuffix("zip", ".zip"));
	CHECK(!streq(NULL, NULL) && streq("a", "a") && !streq("a", "b"));
	CHECK(!strcmp(urlencode("a b/\xc3\xa9~"), "a%20b%2F%C3%A9~"));
	strvsplit(&v, "  a 'b c' \"d \\\"e\" f\\ g '' h\"i j\"k 'x\\y' ");
	CHECK(v.n == 7 && !v.v[7] && !strcmp(v.v[0], "a") && !strcmp(v.v[1], "b c"));
	CHECK(!strcmp(v.v[2], "d \"e") && !strcmp(v.v[3], "f g") && !*v.v[4] &&
	      !strcmp(v.v[5], "hi jk") && !strcmp(v.v[6], "x\\y") && strvhas(&v, "a"));
	TRY(strvsplit(&v, "'open")); CHECK(failed);
	TRY(strvsplit(&v, "end\\")); CHECK(failed && v.n == 7);
	CHECK(safepath("a/b.c") && safepath("...") && safepath("a//b") && safepath("a/./b") && !safepath(""));
	CHECK(!safepath(NULL) && !safepath("/a") && !safepath("a/../b") && !safepath("..") && !safepath("a/.."));
	CHECK(!safepath("a\\b") && !safepath("a\n") && !safepath("a\x1f") && !safepath("a\x7f") &&
	      safename("a") && !safename("a/b") && !safename(".a") && !safename(".") && !safename(""));
	TRY(err("%s!", "x")); CHECK(failed && !strcmp(errstr, "x!"));
	TRY(err("(%s)", errstr)); CHECK(failed && !strcmp(errstr, "(x!)"));
}
static void
testtoken(void)
{
	char a[] = ":x::y:", *p = a;
	char b[] = "", *q = b;
	char c[] = "abc", *r = c;
	char *none = NULL;

	CHECK(!strcmp(strtoken(&p, ":"), "") && streq(p, "x::y:"));
	CHECK(!strcmp(strtoken(&p, ":"), "x") && streq(p, ":y:"));
	CHECK(!strcmp(strtoken(&p, ":"), "") && streq(p, "y:"));
	CHECK(!strcmp(strtoken(&p, ":"), "y") && streq(p, ""));
	CHECK(!strcmp(strtoken(&p, ":"), "") && !p);
	CHECK(!strtoken(&p, ":"));
	CHECK(!strcmp(strtoken(&q, ":"), "") && !q && !strtoken(&q, ":"));
	CHECK(!strcmp(strtoken(&r, ""), "abc") && !r);
	CHECK(!strtoken(&none, ":"));
}
static void
testbuf(void)
{
	Buf b = { 0 }, z = { 0 };
	char data[5000], raw[] = { 'a', '\0', 'b' };
	size_t i;

	CHECK(!b.v && !b.n && !b.size);
	bufadd(&b, "abc", 3);
	CHECK(b.v && b.n == 3 && !strcmp(b.v, "abc") && b.v[3] == 0);
	bufadd(&b, "def", 3);
	CHECK(b.n == 6 && !strcmp(b.v, "abcdef"));
	bufadd(&b, raw, sizeof raw);
	CHECK(b.n == 9 && b.v[6] == 'a' && b.v[7] == 0 && b.v[8] == 'b' && b.v[9] == 0);
	for (i = 0; i < sizeof data; i++)
		data[i] = (char)(i * 37 + 11);
	bufadd(&b, data, sizeof data);
	CHECK(b.n == 9 + sizeof data && b.v[b.n] == 0 && !memcmp(b.v + 9, data, sizeof data));
	bufadd(&b, "", 0);
	CHECK(b.n == 9 + sizeof data && b.v[b.n] == 0);
	bufadd(&z, "", 0);
	CHECK(z.v && z.n == 0 && z.v[0] == 0);
}
static void
testrun(void)
{
	static const int masks[] = { 1, 2, 4, 3, 5, 6, 7 };
	char *out;
	int save[3], fd, failed_run;
	volatile int i;

	for (i = 0; i < 3; i++)
		CHECK((save[i] = dup(i)) >= 0);
	for (i = 0; i < (int)LEN(masks); i++) {
		for (fd = 0; fd < 3; fd++)
			if (masks[i] & (1 << fd))
				close(fd);
		out = NULL;
		TRY(run((char *[]){ "sh", "-c", "echo out; echo err >&2", NULL }, &out));
		failed_run = failed;
		for (fd = 0; fd < 3; fd++)
			dup2(save[fd], fd);
		CHECK(!failed_run && out && strlen(out) == 8 &&
		      strstr(out, "out") && strstr(out, "err"));
	}
	for (fd = 0; fd < 3; fd++)
		close(save[fd]);
}
static void
testforkfail(void)
{
#ifdef RLIMIT_NPROC
	struct rlimit old, lim;
	char *out = NULL;
	int p, leaked;

	if (getrlimit(RLIMIT_NPROC, &old) < 0)
		return;
	if ((p = open("/dev/null", O_RDONLY)) < 0)
		return;
	close(p);
	lim = old;
	lim.rlim_cur = 0;
	if (setrlimit(RLIMIT_NPROC, &lim) < 0)
		return;
	TRY(run((char *[]){ "true", NULL }, &out));
	CHECK(setrlimit(RLIMIT_NPROC, &old) == 0);
	if (!failed)
		return;
	leaked = fcntl(p, F_GETFD) >= 0;
	CHECK(!leaked);
#endif
}
static void
testfiles(const char *dir)
{
	struct stat st, st2;
	Strv v = { 0 }, o = { 0 }, wl = { 0 };
	size_t n, i;
	char *f = strfmt("%s/a/b/f", dir), *buf, *z = strfmt("%s/z", dir);
	char *od, *rd, *wt, *tgt, *big;
	static const size_t sizes[] = { 0, 1, 4095, 4096, 4097, 70000 };

	writefile(f, "abc", 3, 0751);
	CHECK(stat(f, &st) == 0 && (st.st_mode & 0777) == 0751);
	buf = readfile(f, &n);
	CHECK(buf && n == 3 && !strcmp(buf, "abc"));
	CHECK(!readfile(strfmt("%s/missing", dir), NULL));
	TRY(readfile(dir, NULL)); CHECK(failed && *errstr);
	TRY(mkdirs(f)); CHECK(failed);
	CHECK(!strcmp(hash("SHA1", "abc", 3), "a9993e364706816aba3e25717850c26c9cd0d89d"));
	CHECK(!strcmp(hash("MD5", "abc", 3), "900150983cd24fb0d6963f7d28e17f72"));
	CHECK(streq(hashfile("SHA1", f), hash("SHA1", "abc", 3)));
	CHECK(streq(hashfile("MD5", f), hash("MD5", "abc", 3)));
	CHECK(streq(hashfile("SHA256", f), hash("SHA256", "abc", 3)));
	CHECK(!hashfile("SHA1", strfmt("%s/missing", dir)));
	CHECK(symlink("/nope", strfmt("%s/a/link", dir)) == 0 && symlink(dir, strfmt("%s/a/up", dir)) == 0);
	TRY(cprf(strfmt("%s/a", dir), strfmt("%s/a/b/c", dir))); CHECK(failed);
	cprf(strfmt("%s/a", dir), z);
	CHECK(exists(strfmt("%s/b/f", z)) && stat(strfmt("%s/b/f", z), &st2) == 0 && (st2.st_mode & 0777) == 0751);
	CHECK(lstat(strfmt("%s/link", z), &st2) == 0 && S_ISLNK(st2.st_mode));
	rmrf(z);
	CHECK(exists(f) && !exists(z));
	rmrf(strfmt("%s/no/such", dir));
	mkdirs(strfmt("%s/B//c/", dir));
	listdir(&v, dir);
	CHECK(v.n == 2 && !strcmp(v.v[1], "B") && !v.v[2]);
	od = strfmt("%s/order", dir);
	mkdirs(od);
	writefile(strfmt("%s/b.txt", od), "1", 1, 0644);
	writefile(strfmt("%s/A.txt", od), "1", 1, 0644);
	writefile(strfmt("%s/c.txt", od), "1", 1, 0644);
	writefile(strfmt("%s/B2.txt", od), "1", 1, 0644);
	writefile(strfmt("%s/.hidden", od), "1", 1, 0644);
	listdir(&o, od);
	CHECK(o.n == 5 && !o.v[5] && !strcmp(o.v[0], ".hidden") &&
	      !strcmp(o.v[1], "A.txt") && !strcmp(o.v[2], "b.txt") &&
	      !strcmp(o.v[3], "B2.txt") && !strcmp(o.v[4], "c.txt"));
	listdir(&o, strfmt("%s/none", dir));
	CHECK(o.n == 5);
	TRY(listdir(&o, f)); CHECK(failed && o.n == 5);
	rd = strfmt("%s/read", dir);
	mkdirs(rd);
	for (i = 0; i < LEN(sizes); i++) {
		char *p = strfmt("%s/f%zu", rd, i);
		big = xcalloc(sizes[i] + 1, 1);
		for (n = 0; n < sizes[i]; n++)
			big[n] = (char)(n * 31 + i);
		writefile(p, big, sizes[i], 0644);
		buf = readfile(p, &n);
		CHECK(buf && n == sizes[i] && buf[n] == 0 && !memcmp(buf, big, n));
	}
	CHECK(streq(hashfile("SHA1", strfmt("%s/f0", rd)), hash("SHA1", "", 0)));
	big = xcalloc(70000, 1);
	for (i = 0; i < 70000; i++)
		big[i] = (char)(i * 31 + 7);
	writefile(strfmt("%s/big", rd), big, 70000, 0644);
	CHECK(streq(hashfile("SHA1", strfmt("%s/big", rd)), hash("SHA1", big, 70000)));
	CHECK(streq(hashfile("SHA256", strfmt("%s/big", rd)), hash("SHA256", big, 70000)));
	CHECK(!hashfile("SHA1", strfmt("%s/nope", rd)));
	CHECK(!hashfile("SHA1", rd));
	wt = strfmt("%s/wt", dir);
	tgt = strfmt("%s/t", wt);
	mkdirs(strfmt("%s/inner", tgt));
	TRY(writefile(tgt, "x", 1, 0644)); CHECK(failed);
	listdir(&wl, wt);
	CHECK(wl.n == 1 && !strcmp(wl.v[0], "t") && !wl.v[1]);
	initdirs(strfmt("%s/./data/", dir));
	CHECK(!strcmp(datapath("x%d", 1), strfmt("%s/data/x1", dir)));
}
int
main(void)
{
	char tmpl[] = "tmp/util.XXXXXX", *dir;
	mkdirs("tmp");
	CHECK((dir = tempdir(tmpl)) && (dir = abspath(dir)));
	setenv("HOME", dir, 1); setenv("XDG_DATA_HOME", dir, 1); setenv("MCTUI_DIR", dir, 1);
	testmem(); teststr(); testtoken(); testbuf(); testfiles(dir); testrun(); testforkfail();
	rmrf(dir);
	CHECK(!exists(dir));
	return 0;
}
