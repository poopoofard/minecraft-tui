/* See LICENSE file for copyright and license details. */
#include <archive.h>
#include <archive_entry.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "util.h"
#include "zip.h"

static int
hasname(Strv *sv, const char *name)
{
	size_t i;

	for (i = 0; i < sv->n; i++)
		if (strcmp(sv->v[i], name) == 0)
			return 1;
	return 0;
}

static int
nametwice(Strv *sv, const char *name)
{
	size_t i;
	int c = 0;

	for (i = 0; i < sv->n; i++)
		if (strcmp(sv->v[i], name) == 0)
			c++;
	return c;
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

static void
checkzip(const char *archive, const char *name, const char *want)
{
	char *s;
	size_t len;

	s = zipread(archive, name, &len);
	if (!want) {
		assert(s == NULL);
		assert(errstr[0] != '\0');
		return;
	}
	assert(s != NULL);
	assert(len == strlen(want));
	assert(strcmp(s, want) == 0);
	free(s);
}

static void
checklink(const char *path, const char *want)
{
	char buf[512];
	ssize_t n;

	n = readlink(path, buf, sizeof buf - 1);
	assert(n >= 0);
	buf[n] = '\0';
	assert(strcmp(buf, want) == 0);
}

static struct archive *
mknew(const char *path, int kind)
{
	struct archive *a;

	a = archive_write_new();
	assert(a != NULL);
	if (kind == 0) {
		assert(archive_write_set_format_zip(a) == ARCHIVE_OK);
	} else {
		assert(archive_write_set_format_pax_restricted(a) == ARCHIVE_OK);
		if (kind == 1)
			assert(archive_write_add_filter_gzip(a) == ARCHIVE_OK);
	}
	assert(archive_write_open_filename(a, path) == ARCHIVE_OK);
	return a;
}

static void
mkadd(struct archive *a, const char *name, const char *data, mode_t mode)
{
	struct archive_entry *e;
	size_t n = strlen(data);

	e = archive_entry_new();
	assert(e != NULL);
	archive_entry_set_pathname(e, name);
	archive_entry_set_filetype(e, AE_IFREG);
	archive_entry_set_perm(e, mode);
	archive_entry_set_size(e, (la_int64_t)n);
	assert(archive_write_header(a, e) == ARCHIVE_OK);
	if (n)
		assert(archive_write_data(a, data, n) == (la_ssize_t)n);
	assert(archive_write_finish_entry(a) == ARCHIVE_OK);
	archive_entry_free(e);
}

static void
mksymlink(struct archive *a, const char *name, const char *target)
{
	struct archive_entry *e;

	e = archive_entry_new();
	assert(e != NULL);
	archive_entry_set_pathname(e, name);
	archive_entry_set_filetype(e, AE_IFLNK);
	archive_entry_set_perm(e, 0777);
	archive_entry_set_symlink(e, target);
	archive_entry_set_size(e, 0);
	assert(archive_write_header(a, e) == ARCHIVE_OK);
	assert(archive_write_finish_entry(a) == ARCHIVE_OK);
	archive_entry_free(e);
}

static void
mkhardlink(struct archive *a, const char *name, const char *target)
{
	struct archive_entry *e;

	e = archive_entry_new();
	assert(e != NULL);
	archive_entry_set_pathname(e, name);
	archive_entry_set_filetype(e, AE_IFREG);
	archive_entry_set_perm(e, 0644);
	archive_entry_set_hardlink(e, target);
	archive_entry_set_size(e, 0);
	assert(archive_write_header(a, e) == ARCHIVE_OK);
	assert(archive_write_finish_entry(a) == ARCHIVE_OK);
	archive_entry_free(e);
}

static void
mkclose(struct archive *a)
{
	assert(archive_write_close(a) == ARCHIVE_OK);
	archive_write_free(a);
}

int
main(void)
{
	struct archive *a;
	struct stat st, st2;
	Strv sv = {0};
	char tmpl[] = "tmp/zip.XXXXXX";
	char *dir = NULL, *srcdir = NULL, *zip = NULL, *out = NULL;
	char *out2 = NULL, *out3 = NULL, *tarpath = NULL, *tout = NULL;
	char *hlpath = NULL, *hout = NULL, *evil = NULL, *eout = NULL;
	char *symesc = NULL, *sout = NULL, *hlesc = NULL, *hlout = NULL;
	char *za = NULL, *dstsym = NULL, *outside = NULL, *realdst = NULL;
	char *linkdst = NULL, *m1 = NULL, *m2 = NULL, *z1 = NULL, *z2 = NULL;
	char *mout = NULL, *p = NULL;
	char *excl[] = { "skip/", NULL };
	char *excl2[] = { "sub/", NULL };
	char *srcs[3];
	assert(mkdir("tmp", 0755) == 0 || errno == EEXIST);
	dir = mkdtemp(tmpl);
	assert(dir != NULL);

	srcdir = strfmt("%s/src", dir);
	assert(mkdirp(srcdir) == 0);
	p = strfmt("%s/a.txt", srcdir);
	assert(writefile(p, "hello", 5, 0644) == 0);
	free(p);
	p = strfmt("%s/bin/run.sh", srcdir);
	assert(writefile(p, "#!/bin/sh\n", 10, 0755) == 0);
	free(p);
	p = strfmt("%s/sub/b.txt", srcdir);
	assert(writefile(p, "world", 5, 0644) == 0);
	free(p);
	p = strfmt("%s/skip/secret.txt", srcdir);
	assert(writefile(p, "secret", 6, 0644) == 0);
	free(p);
	p = strfmt("%s/link", srcdir);
	assert(symlink("a.txt", p) == 0);
	free(p);

	zip = strfmt("%s/out.zip", dir);
	assert(zipdir(zip, srcdir, "pre/", excl) == 0);
	assert(ziplist(&sv, zip) == 0);
	assert(hasname(&sv, "pre/a.txt"));
	assert(hasname(&sv, "pre/bin/run.sh"));
	assert(hasname(&sv, "pre/sub/b.txt"));
	assert(hasname(&sv, "pre/link"));
	assert(!hasname(&sv, "pre/skip/secret.txt"));
	assert(!hasname(&sv, "pre/skip"));
	assert(!hasname(&sv, "pre/skip/"));
	strvfree(&sv);
	checkzip(zip, "pre/a.txt", "hello");
	checkzip(zip, "pre/nope.txt", NULL);

	out = strfmt("%s/out", dir);
	assert(unzip(zip, out, "pre/", NULL, 0) == 0);
	p = strfmt("%s/a.txt", out);
	checkcontent(p, "hello");
	free(p);
	p = strfmt("%s/bin/run.sh", out);
	checkcontent(p, "#!/bin/sh\n");
	assert(stat(p, &st) == 0);
	assert((st.st_mode & 0777) == 0755);
	free(p);
	p = strfmt("%s/link", out);
	assert(lstat(p, &st) == 0);
	assert(S_ISLNK(st.st_mode));
	checklink(p, "a.txt");
	free(p);
	p = strfmt("%s/skip", out);
	assert(!exists(p));
	free(p);

	out2 = strfmt("%s/out2", dir);
	assert(unzip(zip, out2, "pre/", NULL, 1) == 0);
	p = strfmt("%s/run.sh", out2);
	checkcontent(p, "#!/bin/sh\n");
	free(p);
	p = strfmt("%s/b.txt", out2);
	checkcontent(p, "world");
	free(p);
	p = strfmt("%s/a.txt", out2);
	assert(!exists(p));
	free(p);

	out3 = strfmt("%s/out3", dir);
	assert(unzip(zip, out3, "pre/", excl2, 0) == 0);
	p = strfmt("%s/a.txt", out3);
	checkcontent(p, "hello");
	free(p);
	p = strfmt("%s/sub", out3);
	assert(!exists(p));
	free(p);

	tarpath = strfmt("%s/test.tar.gz", dir);
	a = mknew(tarpath, 1);
	mkadd(a, "a.txt", "alpha", 0644);
	mkadd(a, "run.sh", "#!/bin/sh\n", 0755);
	mksymlink(a, "sym", "a.txt");
	mkclose(a);
	assert(ziplist(&sv, tarpath) == 0);
	assert(hasname(&sv, "a.txt"));
	assert(hasname(&sv, "run.sh"));
	strvfree(&sv);
	checkzip(tarpath, "a.txt", "alpha");
	tout = strfmt("%s/tout", dir);
	assert(unzip(tarpath, tout, "", NULL, 0) == 0);
	p = strfmt("%s/a.txt", tout);
	checkcontent(p, "alpha");
	free(p);
	p = strfmt("%s/run.sh", tout);
	assert(stat(p, &st) == 0);
	assert((st.st_mode & 0777) == 0755);
	free(p);
	p = strfmt("%s/sym", tout);
	checklink(p, "a.txt");
	free(p);

	hlpath = strfmt("%s/hl.tar", dir);
	a = mknew(hlpath, 2);
	mkadd(a, "a.txt", "alpha", 0644);
	mkhardlink(a, "b.txt", "a.txt");
	mkclose(a);
	hout = strfmt("%s/hout", dir);
	assert(unzip(hlpath, hout, "", NULL, 0) == 0);
	p = strfmt("%s/b.txt", hout);
	checkcontent(p, "alpha");
	free(p);
	p = strfmt("%s/a.txt", hout);
	assert(stat(p, &st) == 0);
	free(p);
	p = strfmt("%s/b.txt", hout);
	assert(stat(p, &st2) == 0);
	free(p);
	assert(st.st_ino == st2.st_ino);

	evil = strfmt("%s/evil.tar", dir);
	a = mknew(evil, 2);
	mkadd(a, "../evil", "boom", 0644);
	mkadd(a, "ok.txt", "ok", 0644);
	mkclose(a);
	eout = strfmt("%s/eout", dir);
	assert(unzip(evil, eout, "", NULL, 0) == -1);
	assert(errstr[0] != '\0');
	p = strfmt("%s/evil", dir);
	assert(!exists(p));
	free(p);
	assert(ziplist(&sv, evil) == -1);
	strvfree(&sv);

	symesc = strfmt("%s/symesc.tar", dir);
	a = mknew(symesc, 2);
	mkadd(a, "ok.txt", "ok", 0644);
	mksymlink(a, "link", "../../outside");
	mkclose(a);
	sout = strfmt("%s/sout", dir);
	assert(unzip(symesc, sout, "", NULL, 0) == -1);
	p = strfmt("%s/link", sout);
	assert(lstat(p, &st) < 0);
	free(p);

	hlesc = strfmt("%s/hlesc.tar", dir);
	a = mknew(hlesc, 2);
	mkadd(a, "a.txt", "alpha", 0644);
	mkhardlink(a, "hl", "../../outside");
	mkclose(a);
	hlout = strfmt("%s/hlout", dir);
	assert(unzip(hlesc, hlout, "", NULL, 0) == -1);
	p = strfmt("%s/hl", hlout);
	assert(lstat(p, &st) < 0);
	free(p);

	outside = strfmt("%s/outside", dir);
	assert(mkdirp(outside) == 0);
	dstsym = strfmt("%s/dsym", dir);
	assert(mkdirp(dstsym) == 0);
	p = strfmt("%s/esc", dstsym);
	assert(symlink("../outside", p) == 0);
	free(p);
	za = strfmt("%s/zipsym.zip", dir);
	a = mknew(za, 0);
	mkadd(a, "esc/evil.txt", "bad", 0644);
	mkclose(a);
	assert(unzip(za, dstsym, "", NULL, 0) == -1);
	p = strfmt("%s/evil.txt", outside);
	assert(!exists(p));
	free(p);

	realdst = strfmt("%s/realdst", dir);
	assert(mkdirp(realdst) == 0);
	linkdst = strfmt("%s/linkdst", dir);
	assert(symlink("realdst", linkdst) == 0);
	free(za);
	za = strfmt("%s/link.zip", dir);
	a = mknew(za, 0);
	mkadd(a, "hi.txt", "hi", 0644);
	mkclose(a);
	assert(unzip(za, linkdst, "", NULL, 0) == 0);
	p = strfmt("%s/hi.txt", realdst);
	checkcontent(p, "hi");
	free(p);

	m1 = strfmt("%s/m1", dir);
	m2 = strfmt("%s/m2", dir);
	assert(mkdirp(m1) == 0);
	assert(mkdirp(m2) == 0);
	p = strfmt("%s/a.txt", m1);
	assert(writefile(p, "one", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/shared.txt", m1);
	assert(writefile(p, "old", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/META-INF/MANIFEST.MF", m1);
	assert(writefile(p, "m1", 2, 0644) == 0);
	free(p);
	p = strfmt("%s/shared.txt", m2);
	assert(writefile(p, "new", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/b.txt", m2);
	assert(writefile(p, "two", 3, 0644) == 0);
	free(p);
	p = strfmt("%s/META-INF/OTHER", m2);
	assert(writefile(p, "keep", 4, 0644) == 0);
	free(p);
	z1 = strfmt("%s/z1.zip", dir);
	z2 = strfmt("%s/z2.zip", dir);
	assert(zipdir(z1, m1, "", NULL) == 0);
	assert(zipdir(z2, m2, "", NULL) == 0);
	mout = strfmt("%s/merged.zip", dir);
	srcs[0] = z1;
	srcs[1] = z2;
	srcs[2] = NULL;
	assert(zipmerge(mout, srcs) == 0);
	checkzip(mout, "shared.txt", "new");
	checkzip(mout, "a.txt", "one");
	checkzip(mout, "b.txt", "two");
	checkzip(mout, "META-INF/MANIFEST.MF", NULL);
	checkzip(mout, "META-INF/OTHER", "keep");
	assert(ziplist(&sv, mout) == 0);
	assert(nametwice(&sv, "shared.txt") == 1);
	strvfree(&sv);

	srcs[0] = z1;
	srcs[1] = NULL;
	assert(zipmerge(z1, srcs) == 0);
	checkzip(z1, "shared.txt", "old");
	checkzip(z1, "a.txt", "one");
	checkzip(z1, "META-INF/MANIFEST.MF", NULL);

	assert(rmrf(dir) == 0);
	free(srcdir);
	free(zip);
	free(out);
	free(out2);
	free(out3);
	free(tarpath);
	free(tout);
	free(hlpath);
	free(hout);
	free(evil);
	free(eout);
	free(symesc);
	free(sout);
	free(hlesc);
	free(hlout);
	free(za);
	free(dstsym);
	free(outside);
	free(realdst);
	free(linkdst);
	free(m1);
	free(m2);
	free(z1);
	free(z2);
	free(mout);
	return 0;
}
