/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <archive.h>
#include <archive_entry.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>

static void
failmerge(const char *out, const char *a, const char *b)
{
	char *srcs[] = { (char *)a, (char *)b, NULL };

	TRY(zipmerge(out, srcs));
	CHECK(failed);
}

static void
eq(const char *path, const char *want)
{
	char *s = readfile(path, NULL);

	CHECK(s && !strcmp(s, want));
}

static void
ziphas(const char *arc, const char *name, const char *want)
{
	char *s = zipread(arc, name);

	CHECK(want ? s && !strcmp(s, want) : !s);
}

static void
testatomic(const char *d)
{
	char *sdir = strfmt("%s/atomic_src", d), *adir = strfmt("%s/atomic_out", d);
	char *zip = strfmt("%s/out.zip", adir);
	char big[8192];
	Strv left = { 0 };
	struct rlimit rl, oldlim;
	void (*oldsig)(int);
	unsigned x = 1;
	size_t i;

	mkdirs(sdir);
	mkdirs(adir);
	writefile(strfmt("%s/a.txt", sdir), "old", 3, 0644);
	zipdir(zip, sdir, NULL);
	writefile(strfmt("%s/a.txt", sdir), "new", 3, 0644);
	for (i = 0; i < sizeof big; i++) {
		x = x * 1103515245u + 12345u;
		big[i] = (char)(x >> 16);
	}
	writefile(strfmt("%s/big.bin", sdir), big, sizeof big, 0644);
	CHECK(getrlimit(RLIMIT_FSIZE, &oldlim) == 0);
	rl = oldlim;
	rl.rlim_cur = 256;
	oldsig = signal(SIGXFSZ, SIG_IGN);
	CHECK(setrlimit(RLIMIT_FSIZE, &rl) == 0);
	TRY(zipdir(zip, sdir, NULL));
	CHECK(setrlimit(RLIMIT_FSIZE, &oldlim) == 0);
	signal(SIGXFSZ, oldsig);
	CHECK(failed);
	ziphas(zip, "a.txt", "old");
	ziphas(zip, "big.bin", NULL);
	listdir(&left, adir);
	CHECK(left.n == 1 && !strcmp(left.v[0], "out.zip"));
}

static void
linkis(const char *path, const char *want)
{
	char buf[64];
	ssize_t n = readlink(path, buf, sizeof buf - 1);

	CHECK(n >= 0);
	buf[n] = 0;
	CHECK(!strcmp(buf, want));
}

static struct archive *
mkarc(const char *path, int kind)
{
	struct archive *a = archive_write_new();

	CHECK(a);
	if (!kind)
		CHECK(archive_write_set_format_zip(a) == ARCHIVE_OK);
	else {
		CHECK(archive_write_set_format_pax_restricted(a) == ARCHIVE_OK);
		if (kind == 2)
			CHECK(archive_write_add_filter_gzip(a) == ARCHIVE_OK);
	}
	CHECK(archive_write_open_filename(a, path) == ARCHIVE_OK);
	return a;
}

static void
add(struct archive *a, const char *name, const char *data, mode_t mode,
    const char *sym, const char *hl)
{
	struct archive_entry *e = archive_entry_new();
	size_t n = data ? strlen(data) : 0;

	archive_entry_set_pathname(e, name);
	archive_entry_set_filetype(e, sym ? AE_IFLNK : AE_IFREG);
	archive_entry_set_perm(e, mode);
	archive_entry_set_size(e, n);
	if (sym)
		archive_entry_set_symlink(e, sym);
	if (hl)
		archive_entry_set_hardlink(e, hl);
	CHECK(archive_write_header(a, e) == ARCHIVE_OK);
	if (n)
		CHECK(archive_write_data(a, data, n) == (la_ssize_t)n);
	CHECK(archive_write_finish_entry(a) == ARCHIVE_OK);
	archive_entry_free(e);
}

static void
adddir(struct archive *a, const char *name, mode_t mode)
{
	struct archive_entry *e = archive_entry_new();

	archive_entry_set_pathname(e, name);
	archive_entry_set_filetype(e, AE_IFDIR);
	archive_entry_set_perm(e, mode);
	CHECK(archive_write_header(a, e) == ARCHIVE_OK);
	CHECK(archive_write_finish_entry(a) == ARCHIVE_OK);
	archive_entry_free(e);
}

static void
endarc(struct archive *a)
{
	CHECK(archive_write_close(a) == ARCHIVE_OK);
	archive_write_free(a);
}

int
main(void)
{
	char tmpl[] = "tmp/zip.XXXXXX", *d, *p, *src, *zip, *out, *a1, *m1, *m2;
	char *z1, *z2, *mout, *srcs[3];
	const char *const excl[] = { "pre/skip/", NULL }, *const excl2[] = { "pre/sub/", NULL };
	struct archive *a;
	struct stat st, st2;
	int bad, esc;

	mkdirs("tmp");
	CHECK((d = tempdir(tmpl)));
	src = strfmt("%s/src", d);
	writefile(strfmt("%s/pre/a.txt", src), "hello", 5, 0644);
	writefile(strfmt("%s/pre/bin/run.sh", src), "#!/bin/sh\n", 10, 0755);
	writefile(strfmt("%s/pre/sub/b.txt", src), "world", 5, 0644);
	writefile(strfmt("%s/pre/skip/secret.txt", src), "secret", 6, 0644);
	CHECK(symlink("a.txt", strfmt("%s/pre/link", src)) == 0);
	zip = strfmt("%s/out.zip", d);
	zipdir(zip, src, excl);
	ziphas(zip, "pre/a.txt", "hello");
	ziphas(zip, "pre/bin/run.sh", "#!/bin/sh\n");
	ziphas(zip, "pre/sub/b.txt", "world");
	ziphas(zip, "pre/skip/secret.txt", NULL);
	ziphas(zip, "pre/nope.txt", NULL);
	ziphas(zip, "../x", NULL);

	out = strfmt("%s/out", d);
	unzip(zip, out, "pre/", NULL, 0);
	eq(strfmt("%s/a.txt", out), "hello");
	p = strfmt("%s/bin/run.sh", out);
	eq(p, "#!/bin/sh\n");
	CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0755);
	p = strfmt("%s/link", out);
	CHECK(lstat(p, &st) == 0 && S_ISLNK(st.st_mode));
	linkis(p, "a.txt");
	CHECK(!exists(strfmt("%s/skip", out)));

	out = strfmt("%s/out2", d);
	unzip(zip, out, "pre/", NULL, 1);
	eq(strfmt("%s/run.sh", out), "#!/bin/sh\n");
	eq(strfmt("%s/b.txt", out), "world");
	CHECK(!exists(strfmt("%s/a.txt", out)));

	p = strfmt("%s/t.tar.gz", d);
	a = mkarc(p, 2);
	add(a, "a.txt", "alpha", 0644, NULL, NULL);
	add(a, "run.sh", "#!/bin/sh\n", 0755, NULL, NULL);
	add(a, "sym", NULL, 0777, "a.txt", NULL);
	endarc(a);
	ziphas(p, "a.txt", "alpha");
	out = strfmt("%s/tout", d);
	unzip(p, out, "", NULL, 0);
	eq(strfmt("%s/a.txt", out), "alpha");
	p = strfmt("%s/run.sh", out);
	CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0755);
	linkis(strfmt("%s/sym", out), "a.txt");

	p = strfmt("%s/hl.tar", d);
	a = mkarc(p, 1);
	add(a, "a.txt", "alpha", 0644, NULL, NULL);
	add(a, "b.txt", NULL, 0644, NULL, "a.txt");
	endarc(a);
	out = strfmt("%s/hout", d);
	unzip(p, out, "", NULL, 0);
	eq(strfmt("%s/a.txt", out), "alpha");
	CHECK(stat(strfmt("%s/a.txt", out), &st) == 0);
	CHECK(stat(strfmt("%s/b.txt", out), &st2) == 0 && st.st_ino == st2.st_ino);

	p = strfmt("%s/evil.tar", d);
	a = mkarc(p, 1);
	add(a, "../evil", "boom", 0644, NULL, NULL);
	add(a, "ok.txt", "ok", 0644, NULL, NULL);
	endarc(a);
	a = mkarc(strfmt("%s/fifo.tar", d), 1);
	{
		struct archive_entry *fe = archive_entry_new();

		archive_entry_set_pathname(fe, "instance.cfg");
		archive_entry_set_filetype(fe, AE_IFIFO);
		archive_entry_set_perm(fe, 0644);
		CHECK(archive_write_header(a, fe) == ARCHIVE_OK);
		archive_entry_free(fe);
	}
	endarc(a);
	TRY(unzip(strfmt("%s/fifo.tar", d), strfmt("%s/fout", d), "", NULL, 0));
	CHECK(failed && strstr(errstr, "special file") && !exists(strfmt("%s/fout/instance.cfg", d)));
	TRY(unzip(p, strfmt("%s/eout", d), "", NULL, 0)); CHECK(failed);
	CHECK(*errstr && !exists(strfmt("%s/evil", d)));
	TRY(zipread(p, "ok.txt")); CHECK(failed);

	p = strfmt("%s/symesc.tar", d);
	a = mkarc(p, 1);
	add(a, "ok.txt", "ok", 0644, NULL, NULL);
	add(a, "link", NULL, 0777, "../../outside", NULL);
	endarc(a);
	out = strfmt("%s/sout", d);
	TRY(unzip(p, out, "", NULL, 0)); CHECK(failed);
	CHECK(lstat(strfmt("%s/link", out), &st) < 0);

	p = strfmt("%s/hlesc.tar", d);
	a = mkarc(p, 1);
	add(a, "a.txt", "alpha", 0644, NULL, NULL);
	add(a, "hl", NULL, 0644, NULL, "../../outside");
	endarc(a);
	out = strfmt("%s/hlout", d);
	TRY(unzip(p, out, "", NULL, 0)); CHECK(failed);
	CHECK(lstat(strfmt("%s/hl", out), &st) < 0);

	/* a read-only directory does not keep later files out */
	p = strfmt("%s/rod1.tar", d);
	a = mkarc(p, 1);
	adddir(a, "ro/", 0555);
	add(a, "ro/a.txt", "old", 0444, NULL, NULL);
	endarc(a);
	zip = strfmt("%s/rod2.tar", d);
	a = mkarc(zip, 1);
	add(a, "ro/b.txt", "new", 0644, NULL, NULL);
	endarc(a);
	out = strfmt("%s/roout", d);
	unzip(p, out, "", NULL, 0);
	TRY(unzip(zip, out, "", NULL, 0));
	CHECK(!failed);
	eq(strfmt("%s/ro/b.txt", out), "new");
	CHECK(stat(strfmt("%s/ro", out), &st) == 0 && (st.st_mode & 0777) == 0755);

	/* merging read-only directory entries works */
	srcs[0] = p;
	srcs[1] = zip;
	srcs[2] = NULL;
	zipmerge(p = strfmt("%s/romerge.zip", d), srcs);
	ziphas(p, "ro/a.txt", "old");
	ziphas(p, "ro/b.txt", "new");

	p = strfmt("%s/outside", d);
	mkdirs(p);
	out = strfmt("%s/dsym", d);
	mkdirs(out);
	CHECK(symlink("../outside", strfmt("%s/esc", out)) == 0);
	zip = strfmt("%s/zipsym.zip", d);
	a = mkarc(zip, 0);
	add(a, "esc/evil.txt", "bad", 0644, NULL, NULL);
	endarc(a);
	TRY(unzip(zip, out, "", NULL, 0)); esc = failed && !exists(strfmt("%s/evil.txt", p));

	out = strfmt("%s/realdst", d);
	mkdirs(out);
	p = strfmt("%s/linkdst", d);
	CHECK(symlink("realdst", p) == 0);
	zip = strfmt("%s/link.zip", d);
	a = mkarc(zip, 0);
	add(a, "hi.txt", "hi", 0644, NULL, NULL);
	endarc(a);
	unzip(zip, p, "", NULL, 0);
	eq(strfmt("%s/hi.txt", out), "hi");

	m1 = strfmt("%s/m1", d);
	m2 = strfmt("%s/m2", d);
	writefile(strfmt("%s/a.txt", m1), "one", 3, 0644);
	writefile(strfmt("%s/shared.txt", m1), "old", 3, 0644);
	writefile(strfmt("%s/META-INF/MANIFEST.MF", m1), "m1", 2, 0644);
	writefile(strfmt("%s/shared.txt", m2), "new", 3, 0644);
	writefile(strfmt("%s/b.txt", m2), "two", 3, 0644);
	writefile(strfmt("%s/META-INF/OTHER", m2), "keep", 4, 0644);
	z1 = strfmt("%s/z1.zip", d);
	z2 = strfmt("%s/z2.zip", d);
	zipdir(z1, m1, NULL);
	zipdir(z2, m2, NULL);
	mout = strfmt("%s/merged.zip", d);
	srcs[0] = z1;
	srcs[1] = z2;
	srcs[2] = NULL;
	zipmerge(mout, srcs);
	ziphas(mout, "shared.txt", "new");
	ziphas(mout, "a.txt", "one");
	ziphas(mout, "b.txt", "two");
	ziphas(mout, "META-INF/MANIFEST.MF", NULL);
	ziphas(mout, "META-INF/OTHER", "keep");
	srcs[1] = NULL;
	zipmerge(z1, srcs);
	ziphas(z1, "shared.txt", "old");
	ziphas(z1, "a.txt", "one");
	ziphas(z1, "META-INF/MANIFEST.MF", NULL);

	a1 = strfmt("%s/empty", d);
	mkdirs(a1);
	mkdirs(strfmt("%s/emptydir", a1));
	writefile(strfmt("%s/f", a1), "x", 1, 0644);
	zipdir(mout, a1, NULL);
	ziphas(mout, "f", "x");
	{
		const char *dn[] = { "f", "f", NULL };
		char *o2[2] = { NULL, NULL };

		zipreads(mout, dn, o2);
		CHECK(o2[0] && !strcmp(o2[0], "x"));
		CHECK(o2[1] && !strcmp(o2[1], "x"));
	}

	/* empty directories and mtimes survive a round trip */
	{
		char *sd = strfmt("%s/dirsrc", d), *od = strfmt("%s/dirout", d);
		struct stat st1, st2;

		mkdirs(strfmt("%s/empty", sd));
		mkdirs(strfmt("%s/ro", sd));
		writefile(strfmt("%s/ro/a", sd), "a", 1, 0444);
		CHECK(chmod(strfmt("%s/ro", sd), 0555) == 0);
		CHECK(stat(strfmt("%s/empty", sd), &st1) == 0);
		zip = strfmt("%s/dirs.zip", d);
		zipdir(zip, sd, NULL);
		unzip(zip, od, "", NULL, 0);
		CHECK(isdir(strfmt("%s/empty", od)));
		CHECK(stat(strfmt("%s/empty", od), &st2) == 0 && st1.st_mtime == st2.st_mtime);
		CHECK(stat(strfmt("%s/ro", od), &st2) == 0 && (st2.st_mode & 0777) == 0755);
		chmod(strfmt("%s/ro", sd), 0755);
	}

	/* replacing an existing read-only archive works */
	{
		char *sd = strfmt("%s/rosrc", d), *rz = strfmt("%s/ro.zip", d);

		mkdirs(sd);
		writefile(strfmt("%s/f", sd), "one", 3, 0644);
		zipdir(rz, sd, NULL);
		CHECK(chmod(rz, 0444) == 0);
		writefile(strfmt("%s/f", sd), "two", 3, 0644);
		zipdir(rz, sd, NULL);
		ziphas(rz, "f", "two");
		CHECK(stat(rz, &st) == 0 && (st.st_mode & 0777) == 0444);
		chmod(rz, 0644);
	}
	testatomic(d);

	/* the archive and its temporary file are never included */
	{
		char *sdir = strfmt("%s/selfdir", d), *sout = strfmt("%s/selfout", d);
		Strv names = { 0 };

		mkdirs(sdir);
		writefile(strfmt("%s/a.txt", sdir), "one", 3, 0644);
		zip = strfmt("%s/self.zip", sdir);
		zipdir(zip, sdir, NULL);
		ziphas(zip, "a.txt", "one");
		writefile(strfmt("%s/a.txt", sdir), "two", 3, 0644);
		zipdir(zip, sdir, NULL);
		ziphas(zip, "a.txt", "two");
		unzip(zip, sout, "", NULL, 0);
		listdir(&names, sout);
		CHECK(names.n == 1 && !strcmp(names.v[0], "a.txt"));
	}

	/* regular files are streamed in blocks, not read all at once */
	{
		size_t biglen = 200000, i;
		char *big = xcalloc(biglen, 1), *got, *bdir = strfmt("%s/bigdir", d);

		for (i = 0; i < biglen; i++)
			big[i] = (char)('a' + i % 26);
		mkdirs(bdir);
		writefile(strfmt("%s/big", bdir), big, biglen, 0644);
		writefile(strfmt("%s/empty", bdir), "", 0, 0644);
		zip = strfmt("%s/big.zip", d);
		zipdir(zip, bdir, NULL);
		got = zipread(zip, "big");
		CHECK(got && strlen(got) == biglen && !memcmp(got, big, biglen));
		ziphas(zip, "empty", "");
	}

	/* a failed merge keeps its output and removes the temporary directory */
	p = strfmt("%s/bad.zip", d);
	writefile(p, "not a zip", 9, 0644);
	failmerge(mout, z1, p);
	CHECK(!exists(strfmt("%s.tmp", mout)));
	ziphas(mout, "f", "x");
	ziphas(mout, "a.txt", NULL);

	out = strfmt("%s/out3", d);
	unzip(strfmt("%s/out.zip", d), out, "pre/", excl2, 0);
	eq(strfmt("%s/a.txt", out), "hello");
	p = strfmt("%s/sub", out);
	bad = exists(p);
	rmrf(d);
	CHECK(!exists(d));
	CHECK(!bad);
	CHECK(esc);
	return 0;
}
