/* See LICENSE file for copyright and license details. */
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "util.h"
#include "zip.h"

#define ZIPMAX ((size_t)64 * 1024 * 1024)

typedef struct {
	struct archive *a;
	struct archive_entry *ae;
	const char *arc;
	const char *name;
} Zip;

static const char *
aerr(struct archive *a)
{
	return archive_error_string(a) ?
	       archive_error_string(a) : "archive error";
}

static int
archok(struct archive *a, int e, const char *path)
{
	if (e == ARCHIVE_OK || e == ARCHIVE_WARN)
		return 0;
	return seterr("%s: %s", path, aerr(a));
}

static struct archive *
readopen(const char *path)
{
	struct archive *a = archive_read_new();

	if (!a)
		die("out of memory");
	archive_read_support_filter_all(a);
	archive_read_support_format_all(a);
	if (archok(a, archive_read_open_filename(a, path, 65536), path) < 0) {
		archive_read_free(a);
		return NULL;
	}
	return a;
}

static int
zipnext(Zip *z)
{
	struct archive_entry *ae;
	int e;

	if (z->ae && archok(z->a, archive_read_data_skip(z->a), z->arc) < 0)
		return -1;
	e = archive_read_next_header(z->a, &ae);
	if (e == ARCHIVE_EOF)
		return 0;
	if (archok(z->a, e, z->arc) < 0)
		return -1;
	z->ae = ae;
	z->name = archive_entry_pathname(ae);
	if (!z->name || !safepath(z->name))
		return seterr("%s: unsafe path %s", z->arc,
		              z->name ? z->name : "(null)");
	return 1;
}

static int
excluded(const char *rel, char *const *excl, int isdir)
{
	size_t i, n;

	for (i = 0; excl && excl[i]; i++) {
		n = strlen(excl[i]);
		if (n && (!strncmp(rel, excl[i], n) ||
		    (isdir && excl[i][n - 1] == '/' &&
		     !strncmp(rel, excl[i], n - 1) && !rel[n - 1])))
			return 1;
	}
	return 0;
}

static int
relname(const char *name, const char *prefix, char *const *excl, int isdir,
        const char **out)
{
	size_t plen;
	const char *p;

	if (excluded(name, excl, isdir))
		return 0;
	p = name;
	if (prefix && *prefix) {
		plen = strlen(prefix);
		if (strncmp(name, prefix, plen) != 0)
			return 0;
		p = name + plen;
		if (prefix[plen - 1] != '/' && *p == '/')
			p++;
	}
	if (!*p)
		return 0;
	if (!safepath(p))
		return -1;
	if (excluded(p, excl, isdir))
		return 0;
	*out = p;
	return 1;
}

static const char *
stripcomp(const char *p, int strip)
{
	while (strip-- > 0) {
		p = strchr(p, '/');
		if (!p)
			return NULL;
		while (*++p == '/')
			;
	}
	return *p ? p : NULL;
}

static int
symlinkok(const char *rel, const char *target)
{
	const char *p, *q;
	int depth = 0;

	if (!target || !*target || *target == '/')
		return 0;
	p = rel;
	while ((q = strchr(p, '/'))) {
		if (q > p && !(q - p == 1 && *p == '.'))
			depth++;
		p = q + 1;
	}
	p = target;
	for (;;) {
		q = strchr(p, '/');
		if (!q)
			q = p + strlen(p);
		if (q > p && !(q - p == 1 && *p == '.')) {
			if (q - p == 2 && *p == '.' && p[1] == '.') {
				if (!depth--)
					return 0;
			} else {
				depth++;
			}
		}
		if (!*q)
			return 1;
		p = q + 1;
	}
}

int
unzip(const char *archive, const char *dst, const char *prefix,
      char *const *excl, int strip)
{
	struct archive *w = NULL;
	Zip z = { NULL, NULL, archive, NULL };
	char *rdst, *full;
	const char *p, *hl, *sym, *hp;
	mode_t perm;
	int e, ft, r = -1;

	if (mkdirp(dst) < 0)
		return -1;
	rdst = realpath(dst, NULL);
	if (!rdst)
		return seterr("%s: %s", dst, strerror(errno));
	z.a = readopen(archive);
	if (!z.a)
		goto out;
	w = archive_write_disk_new();
	if (!w)
		die("out of memory");
	archive_write_disk_set_options(w, ARCHIVE_EXTRACT_PERM |
	                               ARCHIVE_EXTRACT_TIME |
	                               ARCHIVE_EXTRACT_SECURE_SYMLINKS |
	                               ARCHIVE_EXTRACT_SECURE_NODOTDOT);
	while ((e = zipnext(&z)) > 0) {
		ft = archive_entry_filetype(z.ae);
		e = relname(z.name, prefix, excl, ft == AE_IFDIR, &p);
		if (e < 0) {
			seterr("%s: unsafe path %s", archive, z.name);
			goto out;
		}
		if (e == 0)
			continue;
		p = stripcomp(p, strip);
		if (!p)
			continue;
		if (excluded(p, excl, ft == AE_IFDIR))
			continue;
		hl = archive_entry_hardlink(z.ae);
		sym = archive_entry_symlink(z.ae);
		if (hl) {
			if (!safepath(hl) ||
			    relname(hl, prefix, NULL, 0, &hp) <= 0 ||
			    !(hp = stripcomp(hp, strip))) {
				seterr("%s: unsafe hard link %s", archive, hl);
				goto out;
			}
			full = !strcmp(rdst, "/") ? strfmt("/%s", hp) :
			       strfmt("%s/%s", rdst, hp);
			archive_entry_set_hardlink(z.ae, full);
			free(full);
		} else if (sym && !symlinkok(p, sym)) {
			seterr("%s: unsafe symlink %s", archive, z.name);
			goto out;
		}
		perm = archive_entry_perm(z.ae) & 0777;
		if (!perm)
			perm = ft == AE_IFDIR ? 0755 :
			       ft == AE_IFLNK ? 0777 : 0644;
		archive_entry_set_perm(z.ae, perm);
		full = !strcmp(rdst, "/") ? strfmt("/%s", p) :
		       strfmt("%s/%s", rdst, p);
		archive_entry_set_pathname(z.ae, full);
		free(full);
		if (archive_read_extract2(z.a, z.ae, w) != ARCHIVE_OK) {
			seterr("%s: %s", archive, aerr(z.a));
			goto out;
		}
	}
	if (e < 0)
		goto out;
	if (archok(w, archive_write_close(w), archive) < 0)
		goto out;
	r = 0;
out:
	if (w)
		archive_write_free(w);
	if (z.a)
		archive_read_free(z.a);
	free(rdst);
	return r;
}

char *
zipread(const char *archive, const char *name, size_t *len)
{
	Zip z = { NULL, NULL, archive, NULL };
	char *buf = NULL;
	size_t cap = 0, n = 0;
	la_ssize_t r;
	la_int64_t esz;
	int e;

	if (len)
		*len = 0;
	if (!safepath(name)) {
		seterr("%s: unsafe path %s", archive, name);
		return NULL;
	}
	z.a = readopen(archive);
	if (!z.a)
		return NULL;
	while ((e = zipnext(&z)) > 0)
		if (!strcmp(z.name, name))
			break;
	if (e < 0)
		goto fail;
	if (e == 0) {
		seterr("%s: %s: not found", archive, name);
		goto fail;
	}
	esz = archive_entry_size(z.ae);
	if (esz > (la_int64_t)ZIPMAX)
		goto too;
	cap = esz > 0 ? (size_t)esz + 1 : 1;
	buf = xcalloc(cap, 1);
	for (;;) {
		if (n == cap) {
			if (cap > ZIPMAX)
				goto too;
			cap = MIN(cap * 2, ZIPMAX + 1);
			buf = xrealloc(buf, cap);
		}
		r = archive_read_data(z.a, buf + n, cap - n);
		if (r < 0) {
			seterr("%s: %s", archive, aerr(z.a));
			goto fail;
		}
		if (r == 0)
			break;
		n += (size_t)r;
	}
	buf[n] = '\0';
	archive_read_free(z.a);
	if (len)
		*len = n;
	return buf;
too:
	seterr("%s: %s too large", archive, name);
fail:
	free(buf);
	archive_read_free(z.a);
	return NULL;
}

int
ziplist(Strv *sv, const char *archive)
{
	Zip z = { NULL, NULL, archive, NULL };
	int e;

	z.a = readopen(archive);
	if (!z.a)
		return -1;
	while ((e = zipnext(&z)) > 0)
		strvpush(sv, xstrdup(z.name));
	archive_read_free(z.a);
	return e < 0 ? -1 : 0;
}

static int
ziptree(struct archive *w, const char *archive, const char *root,
        const char *prefix, char *const *excl, const char *self)
{
	struct archive *d = archive_read_disk_new();
	struct archive_entry *ae;
	char *mname, buf[65536];
	const char *path, *rel;
	size_t rootlen = strlen(root);
	la_ssize_t n;
	int e, ret = -1, ft;

	if (!d)
		die("out of memory");
	archive_read_disk_set_symlink_physical(d);
	archive_read_disk_set_behavior(d, ARCHIVE_READDISK_NO_ACL |
	                               ARCHIVE_READDISK_NO_XATTR |
	                               ARCHIVE_READDISK_NO_FFLAGS);
	if (archok(d, archive_read_disk_open(d, root), archive) < 0)
		goto out;
	while ((e = archive_read_next_header(d, &ae)) != ARCHIVE_EOF) {
		if (archok(d, e, archive) < 0)
			goto out;
		path = archive_entry_pathname(ae);
		ft = archive_entry_filetype(ae);
		rel = path + rootlen + (path[rootlen] == '/');
		if (*rel && (!strcmp(path, self) ||
		            excluded(rel, excl, 0)))
			continue;
		if (*rel && !safepath(rel)) {
			seterr("%s: unsafe path %s", archive, rel);
			goto out;
		}
		if (ft == AE_IFDIR) {
			if (archok(d, archive_read_disk_descend(d),
			           archive) < 0)
				goto out;
			continue;
		}
		if (!*rel || (ft != AE_IFREG && ft != AE_IFLNK))
			continue;
		mname = !prefix || !*prefix ? xstrdup(rel) :
		        strfmt(hassuffix(prefix, "/") ? "%s%s" : "%s/%s",
		               prefix, rel);
		archive_entry_set_pathname(ae, mname);
		free(mname);
		archive_entry_set_perm(ae, ft == AE_IFLNK ? 0777 :
		                       archive_entry_perm(ae) & 0777);
		if (ft == AE_IFLNK)
			archive_entry_set_size(ae, 0);
		if (archok(w, archive_write_header(w, ae), archive) < 0)
			goto out;
		if (ft == AE_IFREG) {
			while ((n = archive_read_data(d, buf, sizeof buf)) > 0)
				if (archive_write_data(w, buf, (size_t)n) != n) {
					seterr("%s: %s", archive, aerr(w));
					goto out;
				}
			if (n < 0) {
				seterr("%s: %s", archive, aerr(d));
				goto out;
			}
		}
		if (archok(w, archive_write_finish_entry(w), archive) < 0)
			goto out;
	}
	ret = 0;
out:
	archive_read_free(d);
	return ret;
}

int
zipdir(const char *archive, const char *dir, const char *prefix,
       char *const *excl)
{
	struct archive *w = NULL;
	char *root, *self;
	int r = -1;

	if (prefix && *prefix && !safepath(prefix))
		return seterr("%s: unsafe prefix %s", archive, prefix);
	if (mkparent(archive) < 0)
		return -1;
	root = realpath(dir, NULL);
	if (!root)
		return seterr("%s: %s", dir, strerror(errno));
	w = archive_write_new();
	if (!w)
		die("out of memory");
	if (archive_write_set_format_zip(w) != ARCHIVE_OK ||
	    archive_write_open_filename(w, archive) != ARCHIVE_OK) {
		seterr("%s: %s", archive, aerr(w));
		goto out;
	}
	self = realpath(archive, NULL);
	if (!self)
		self = xstrdup(archive);
	r = ziptree(w, archive, root, prefix, excl, self);
	free(self);
	if (r == 0 && archok(w, archive_write_close(w), archive) < 0)
		r = -1;
	if (r < 0)
		unlink(archive);
out:
	free(root);
	if (w)
		archive_write_free(w);
	return r;
}

int
zipmerge(const char *out, char *const *srcs)
{
	char *tmp, *excl[] = { "META-INF/", NULL };
	size_t i;
	int r = -1;

	if (mkparent(out) < 0)
		return -1;
	tmp = strfmt("%s.XXXXXX", out);
	if (!mkdtemp(tmp)) {
		seterr("%s: %s", tmp, strerror(errno));
		free(tmp);
		return -1;
	}
	for (i = 0; srcs[i]; i++)
		if (unzip(srcs[i], tmp, "", i == 0 ? excl : NULL, 0) < 0)
			goto out;
	r = zipdir(out, tmp, "", NULL);
out:
	if (rmrf(tmp) < 0 && r == 0)
		r = -1;
	free(tmp);
	return r;
}
