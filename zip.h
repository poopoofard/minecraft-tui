/* See LICENSE file for copyright and license details. */
/* Archive helpers over libarchive. Every entry name goes through safepath();
 * unsafe entries make the call fail. Symlinks escaping dst are refused. */

/* Extract entries whose name starts with prefix ("" = all) into dst with the
 * prefix stripped. excl: NULL or NULL-terminated list of name prefixes to skip.
 * strip: number of leading path components to drop (after prefix handling). */
int unzip(const char *archive, const char *dst, const char *prefix, char *const *excl, int strip);
/* Read one member into memory; NULL + seterr if missing. */
char *zipread(const char *archive, const char *name, size_t *len);
/* append all member names */
int ziplist(Strv *sv, const char *archive);
/* Create zip from the contents of dir (names relative to dir, under prefix),
 * skipping relative names starting with any excl entry. */
int zipdir(const char *archive, const char *dir, const char *prefix, char *const *excl);
/* Merge: write out = entries of every archive in srcs; later archives override
 * earlier ones, META-INF/ entries of srcs[0] are dropped. For legacy jar mods. */
int zipmerge(const char *out, char *const *srcs);
