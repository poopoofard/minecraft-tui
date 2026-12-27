/* See LICENSE file for copyright and license details. */
#include <archive.h>
#include <archive_entry.h>
#include <stdlib.h>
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

	while ((p = strtoken(&s, "/")) && depth >= 0)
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
		if (archive_entry_filetype(e) != AE_IFREG && archive_entry_filetype(e) != AE_IFDIR &&
		    archive_entry_filetype(e) != AE_IFLNK && !archive_entry_hardlink(e))
			err("%s: %s is a special file", archive, name);
		if ((link = archive_entry_symlink(e)) && !safelink(name, link))
			err("%s: unsafe link %s", archive, name);
		if ((link = archive_entry_hardlink(e))) {
			if (!(link = mapname(link, prefix, NULL, strip)))
				err("%s: unsafe link %s", archive, name);
			archive_entry_set_hardlink(e, strfmt("%s/%s", dst, link));
		}
		if (!(archive_entry_perm(e) & 0777))
			archive_entry_set_perm(e, archive_entry_filetype(e) == AE_IFDIR ? 0755 : 0644);
		if (archive_entry_filetype(e) == AE_IFDIR) /* else nothing can be added or deleted later */
			archive_entry_set_perm(e, archive_entry_perm(e) | 0700);
		archive_entry_set_pathname(e, strfmt("%s/%s", dst, name));
		check(rd, archive_read_extract2(rd, e, wr), archive);
		memfree(mark);
	}
	check(wr, archive_write_close(wr), archive);
}

/* what is in the current entry */
static char *
readentry(const char *archive, const char *name)
{
	char *buf = NULL;
	size_t n = 0, cap;
	la_ssize_t r;

	do {
		cap = n * 2 + 4096;
		if (cap > ZIPMAX + 2)
			cap = ZIPMAX + 2;
		buf = xrealloc(buf, cap);
		if ((r = archive_read_data(rd, buf + n, cap - n - 1)) < 0)
			check(rd, (int)r, archive);
		if ((n += (size_t)MAX(r, 0)) > ZIPMAX)
			err("%s: %s too large", archive, name);
	} while (r > 0);
	buf[n] = '\0';
	return buf;
}

void
zipreads(const char *archive, const char *const *names, char **out)
{
	struct archive_entry *e;
	size_t i, j, left;

	for (left = 0; names[left]; left++)
		out[left] = NULL;
	openread(archive);
	while (left && !out[0] && (e = next(archive)))
		for (i = 0; names[i]; i++)
			if (!out[i] && !strcmp(archive_entry_pathname(e), names[i])) {
				out[i] = readentry(archive, names[i]);
				for (j = 0; names[j]; j++)
					if (!out[j] && !strcmp(names[j], names[i])) {
						out[j] = out[i];
						left--;
					}
				break;
			}
}

char *
zipread(const char *archive, const char *name)
{
	char *out;

	zipreads(archive, (const char *const[]){ name, NULL }, &out);
	return out;
}

static void
addfile(const char *archive, const char *path)
{
	static char buf[65536];
	FILE *f = fopen(path, "rb");
	la_ssize_t r;
	size_t n;
	int e;

	if (!f)
		syserr(path);
	while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
		if ((r = archive_write_data(wr, buf, n)) < 0) {
			e = errno;
			fclose(f);
			errno = e;
			check(wr, (int)r, archive);
			break;
		}
		if ((size_t)r < n) /* the file grew past its stat size */
			break;
	}
	e = errno;
	if (ferror(f)) {
		fclose(f);
		errno = e;
		syserr(path);
	}
	if (fclose(f) < 0)
		syserr(path);
}

static void
addtree(const char *archive, const char *tmp, const char *dir, const char *rel,
	        const char *const *excl)
{
	struct archive_entry *e;
	struct stat st, self, old;
	Strv names = { 0 };
	char *path, *name, link[4096] = "";
	void *mark;
	size_t i;
	int r, haveold;

	if (stat(tmp, &self) < 0)
		syserr(tmp);
	haveold = stat(archive, &old) == 0;
	listdir(&names, strfmt("%s/%s", dir, rel));
	for (i = 0; i < names.n; i++) {
		mark = memmark();
		name = strfmt("%s%s", rel, names.v[i]);
		path = strfmt("%s/%s", dir, name);
		if (lstat(path, &st) < 0)
			syserr(path);
		if (excluded(name, excl) ||
		    (st.st_dev == self.st_dev && st.st_ino == self.st_ino) ||
		    (haveold && st.st_dev == old.st_dev && st.st_ino == old.st_ino)) {
			memfree(mark);
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			char *dn = strfmt("%s/", name);

			if (!excluded(dn, excl)) {
				e = archive_entry_new();
				archive_entry_copy_stat(e, &st);
				archive_entry_set_pathname(e, dn);
				archive_entry_set_size(e, 0);
				r = archive_write_header(wr, e);
				archive_entry_free(e);
				check(wr, r == ARCHIVE_WARN ? 0 : r, archive);
			}
			addtree(archive, tmp, dir, dn, excl);
		} else if (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
			e = archive_entry_new();
			archive_entry_copy_stat(e, &st);
			archive_entry_set_pathname(e, name);
			if (S_ISLNK(st.st_mode) && readlink(path, link, sizeof link - 1) > 0) {
				archive_entry_set_symlink(e, link);
				memset(link, 0, sizeof link);
			}
			r = archive_write_header(wr, e);
			archive_entry_free(e);
			check(wr, r == ARCHIVE_WARN ? 0 : r, archive);
			if (S_ISREG(st.st_mode))
				addfile(archive, path);
		}
		memfree(mark);
	}
}

typedef struct {
	const char *archive, *dir;
	char *tmp;
	const char *const *excl;
} Zipdir;

static void
zipwrite(void *arg)
{
	Zipdir *z = arg;

	archive_write_free(wr);
	wr = archive_write_new();
	archive_write_set_format_zip(wr);
	check(wr, archive_write_open_filename(wr, z->tmp), z->archive);
	addtree(z->archive, z->tmp, z->dir, "", z->excl);
	check(wr, archive_write_close(wr), z->archive);
}

void
zipdir(const char *archive, const char *dir, const char *const *excl)
{
	Zipdir z = { archive, dir, strfmt("%s.XXXXXX", archive), excl };
	struct stat st;
	mode_t mask, mode;
	int fd, e;

	mkparent(archive);
	if ((fd = mkstemp(z.tmp)) < 0)
		syserr(z.tmp);
	if (stat(archive, &st) == 0)
		mode = st.st_mode & 07777;
	else {
		mask = umask(0);
		umask(mask);
		mode = 0666 & ~mask;
	}
	if (close(fd) < 0) {
		e = errno;
		unlink(z.tmp);
		errno = e;
		syserr(z.tmp);
	}
	if (try(zipwrite, &z) < 0) {
		archive_write_free(wr);
		wr = NULL;
		unlink(z.tmp);
		err("%s", errstr);
	}
	if (chmod(z.tmp, mode) < 0) {
		e = errno;
		unlink(z.tmp);
		errno = e;
		syserr(z.tmp);
	}
	if (rename(z.tmp, archive) < 0) {
		e = errno;
		unlink(z.tmp);
		errno = e;
		syserr(archive);
	}
}

typedef struct {
	const char *out, *tmp;
	char *const *srcs;
} Merge;

static void
zipmerge1(void *arg)
{
	static const char *const meta[] = { "META-INF/", NULL };
	Merge *m = arg;
	size_t i;

	for (i = 0; m->srcs[i]; i++)
		unzip(m->srcs[i], m->tmp, "", i ? NULL : meta, 0);
	zipdir(m->out, m->tmp, NULL);
}

void
zipmerge(const char *out, char *const *srcs)
{
	Merge m = { out, strfmt("%s.tmp", out), srcs };
	char msg[sizeof errstr];

	rmrf(m.tmp);
	if (try(zipmerge1, &m) < 0) {
		strcpy(msg, errstr);
		rmrf(m.tmp);
		err("%s", msg);
	}
	rmrf(m.tmp);
}
