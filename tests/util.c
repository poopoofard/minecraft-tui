/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <sys/stat.h>
const char *__asan_default_options(void) { return "detect_leaks=0:detect_stack_use_after_return=0"; }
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
	CHECK(hassuffix("a.zip", ".zip") && hassuffix("A.ZIP", ".zip") && !hassuffix("zip", ".zip"));
	CHECK(!streq(NULL, NULL) && streq("a", "a") && !streq("a", "b"));
	CHECK(!strcmp(urlencode("a b/\xc3\xa9~"), "a%20b%2F%C3%A9~"));
	strvsplit(&v, "  a 'b c' \"d \\\"e\" f\\ g '' h\"i j\"k 'x\\y' ");
	CHECK(v.n == 7 && !v.v[7] && !strcmp(v.v[0], "a") && !strcmp(v.v[1], "b c"));
	CHECK(!strcmp(v.v[2], "d \"e") && !strcmp(v.v[3], "f g") && !*v.v[4] &&
	      !strcmp(v.v[5], "hi jk") && !strcmp(v.v[6], "x\\y") && strvhas(&v, "a"));
	CHECK(FAILS(strvsplit(&v, "'open")));
	CHECK(FAILS(strvsplit(&v, "end\\")) && v.n == 7);
	CHECK(safepath("a/b.c") && safepath("...") && safepath("a//b") && safepath("a/./b") && !safepath(""));
	CHECK(!safepath(NULL) && !safepath("/a") && !safepath("a/../b") && !safepath("..") && !safepath("a/.."));
	CHECK(!safepath("a\\b") && !safepath("a\n") && !safepath("a\x1f") && !safepath("a\x7f") &&
	      safename("a") && !safename("a/b") && !safename(".a") && !safename(".") && !safename(""));
	CHECK(FAILS(err("%s!", "x")) && !strcmp(errstr, "x!"));
	CHECK(FAILS(err("(%s)", errstr)) && !strcmp(errstr, "(x!)"));
}
static void
testfiles(const char *dir)
{
	struct stat st, st2;
	Strv v = { 0 };
	size_t n;
	char *f = strfmt("%s/a/b/f", dir), *buf, *z = strfmt("%s/z", dir);

	writefile(f, "abc", 3, 0751);
	CHECK(stat(f, &st) == 0 && (st.st_mode & 0777) == 0751);
	buf = readfile(f, &n);
	CHECK(buf && n == 3 && !strcmp(buf, "abc"));
	CHECK(!readfile(strfmt("%s/missing", dir), NULL) && FAILS(readfile(dir, NULL)) && *errstr);
	CHECK(FAILS(mkdirp(f)));
	CHECK(!strcmp(hash("SHA1", "abc", 3), "a9993e364706816aba3e25717850c26c9cd0d89d"));
	CHECK(!strcmp(hash("MD5", "abc", 3), "900150983cd24fb0d6963f7d28e17f72"));
	CHECK(symlink("/nope", strfmt("%s/a/link", dir)) == 0 && symlink(dir, strfmt("%s/a/up", dir)) == 0);
	CHECK(FAILS(cprf(strfmt("%s/a", dir), strfmt("%s/a/b/c", dir))));
	cprf(strfmt("%s/a", dir), z);
	CHECK(exists(strfmt("%s/b/f", z)) && stat(strfmt("%s/b/f", z), &st2) == 0 && (st2.st_mode & 0777) == 0751);
	CHECK(lstat(strfmt("%s/link", z), &st2) == 0 && S_ISLNK(st2.st_mode));
	rmrf(z);
	CHECK(exists(f) && !exists(z));
	rmrf(strfmt("%s/no/such", dir));
	mkdirp(strfmt("%s/B//c/", dir));
	listdir(&v, dir);
	CHECK(v.n == 2 && !strcmp(v.v[1], "B") && !v.v[2]);
	initdirs(strfmt("%s/./data/", dir));
	CHECK(!strcmp(datapath("x%d", 1), strfmt("%s/data/x1", dir)));
}
int
main(void)
{
	char tmpl[] = "tmp/util.XXXXXX", *dir;
	mkdirp("tmp");
	CHECK((dir = mkdtemp(tmpl)) && (dir = abspath(dir)));
	setenv("HOME", dir, 1); setenv("XDG_DATA_HOME", dir, 1); setenv("MCTUI_DIR", dir, 1);
	testmem(); teststr(); testfiles(dir);
	rmrf(dir);
	CHECK(!exists(dir));
	return 0;
}
