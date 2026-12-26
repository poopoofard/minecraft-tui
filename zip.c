/* See LICENSE file for copyright and license details. */
#include <archive.h>
#include <archive_entry.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mctui.h"

#define ZIPMAX (64 * 1024 * 1024)

static struct archive *rd, *wr; /* the ones of a failed call are freed by the next */

static void
check(struct archive *a, int r, const char *path)
{
	if (r < 0)
		err("%s: %s", path, archive_error_string(a));
}

static void
openread(const char *path)
{
	archive_read_free(rd);
	rd = archive_read_new();
	archive_read_support_filter_all(rd);
	archive_read_support_format_all(rd);
	if (!*path) /* that would be stdin */
		err("no archive");
	check(rd, archive_read_open_filename(rd, path, 65536), path);
}

static struct archive_entry *
next(const char *path)
{
	struct archive_entry *e;
	int r = archive_read_next_header(rd, &e);

	if (r == ARCHIVE_EOF)
		return NULL;
	check(rd, r == ARCHIVE_WARN ? 0 : r, path); /* that is about character sets */
	if (!safepath(archive_entry_pathname(e)))
		err("%s: unsafe path", path);
	return e;
}

static int
excluded(const char *name, const char *const *excl)
{
	for (; excl && *excl; excl++)
		if (!strncmp(name, *excl, strlen(*excl)))
			return 1;
	return 0;
}

/* what is left of an entry name, or NULL if it is not wanted */
static const char *
mapname(const char *name, const char *prefix, const char *const *excl, int strip)
{
	if (!safepath(name) || excluded(name, excl) || strncmp(name, prefix, strlen(prefix)))
		return NULL;
	for (name += strlen(prefix); strip > 0; strip--) {
		if (!(name = strchr(name, '/')))
			return NULL;
		name++;
	}
	return safepath(name) ? name : NULL;
}

/* whether a symlink stays inside the directory name is relative to */
static int
safelink(const char *name, const char *target)
{
	char *s = strfmt("%s/../%s", name, target), *p;
	int depth = 0;

	while ((p = strsep(&s, "/")) && depth >= 0)
		depth += !strcmp(p, "..") ? -1 : *p && strcmp(p, ".");
	return depth >= 0 && *target && *target != '/';
}

void
unzip(const char *archive, const char *dst, const char *prefix, const char *const *excl, int strip)
{
	struct archive_entry *e;
	const char *name, *link;
	void *mark;

	mkdirs(dst);
	dst = abspath(dst);
	openread(archive);
	archive_write_free(wr);
	wr = archive_write_disk_new();
	archive_write_disk_set_options(wr, ARCHIVE_EXTRACT_PERM | ARCHIVE_EXTRACT_TIME |
	                               ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS);
	while ((e = next(archive))) {
		if (!(name = mapname(archive_entry_pathname(e), prefix, excl, strip)))
			continue;
		mark = memmark();
		if ((link = archive_entry_symlink(e)) && !safelink(name, link))
			err("%s: unsafe link %s", archive, name);
		if ((link = archive_entry_hardlink(e))) {
			if (!(link = mapname(link, prefix, NULL, strip)))
				err("%s: unsafe link %s", archive, name);
			archive_entry_set_hardlink(e, strfmt("%s/%s", dst, link));
		}
		if (!(archive_entry_perm(e) & 0777))
			archive_entry_set_perm(e, archive_entry_filetype(e) == AE_IFDIR ? 0755 : 0644);
		archive_entry_set_pathname(e, strfmt("%s/%s", dst, name));
		check(rd, archive_read_extract2(rd, e, wr), archive);
		memfree(mark);
	}
	check(wr, archive_write_close(wr), archive);
}

char *
zipread(const char *archive, const char *name)
{
	struct archive_entry *e;
	char *buf = NULL;
	size_t n = 0;
	la_ssize_t r;

	openread(archive);
	do {
		if (!(e = next(archive)))
			return NULL;
	} while (strcmp(archive_entry_pathname(e), name));
	do {
		buf = xrealloc(buf, n * 2 + 4096);
		if ((r = archive_read_data(rd, buf + n, n + 4095)) < 0)
			check(rd, (int)r, archive);
		if ((n += (size_t)MAX(r, 0)) > ZIPMAX)
			err("%s: %s too large", archive, name);
	} while (r > 0);
	buf[n] = '\0';
	return buf;
}

static void
addtree(const char *archive, const char *dir, const char *rel, const char *const *excl)
{
	struct archive_entry *e;
	struct stat st, self;
	Strv names = { 0 };
	char *path, *name, *buf, link[4096] = "";
	void *mark;
	size_t i, len;
	int r;

	if (stat(archive, &self) < 0)
		syserr(archive);
	listdir(&names, strfmt("%s/%s", dir, rel));
	for (i = 0; i < names.n; i++) {
		mark = memmark();
		name = strfmt("%s%s", rel, names.v[i]);
		path = strfmt("%s/%s", dir, name);
		if (lstat(path, &st) < 0)
			syserr(path);
		if (excluded(name, excl) || (st.st_dev == self.st_dev && st.st_ino == self.st_ino))
			continue;
		if (S_ISDIR(st.st_mode)) {
			addtree(archive, dir, strfmt("%s/", name), excl);
		} else if (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
			e = archive_entry_new();
			archive_entry_copy_stat(e, &st);
			archive_entry_set_pathname(e, name);
			if (S_ISLNK(st.st_mode) && readlink(path, link, sizeof link - 1) > 0) {
				archive_entry_set_symlink(e, link);
				memset(link, 0, sizeof link);
			}
			r = archive_write_header(wr, e);
			check(wr, r == ARCHIVE_WARN ? 0 : r, archive);
			archive_entry_free(e);
			if (S_ISREG(st.st_mode) && (buf = readfile(path, &len)))
				check(wr, (int)MIN(archive_write_data(wr, buf, len), 0), archive);
		}
		memfree(mark);
	}
}

void
zipdir(const char *archive, const char *dir, const char *const *excl)
{
	mkparent(archive);
	archive_write_free(wr);
	wr = archive_write_new();
	archive_write_set_format_zip(wr);
	check(wr, archive_write_open_filename(wr, archive), archive);
	addtree(archive, dir, "", excl);
	check(wr, archive_write_close(wr), archive);
}

void
zipmerge(const char *out, char *const *srcs)
{
	static const char *const meta[] = { "META-INF/", NULL };
	char *tmp = strfmt("%s.tmp", out);
	size_t i;

	rmrf(tmp);
	for (i = 0; srcs[i]; i++)
		unzip(srcs[i], tmp, "", i ? NULL : meta, 0);
	zipdir(out, tmp, NULL);
	rmrf(tmp);
}
