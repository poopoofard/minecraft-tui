/* See LICENSE file for copyright and license details. */
typedef struct {
	char *id, *slug, *title, *desc, *author;
	long downloads;
} Hit;

typedef struct {
	Hit *v;
	size_t n;
	long total;
} Hits;

typedef struct {
	char *id, *projectid, *name, *number, *type; /* type: release, beta, alpha */
	char *date;     /* YYYY-MM-DD */
	char *url, *file, *sha1; /* primary file; file is a validated plain file name */
	long size;
	Strv deps;      /* required dependencies: project ids or "version:<version id>" */
} Mver;

typedef struct {
	Mver *v;
	size_t n;
} Mvers;

/* type: "mod", "resourcepack", "shader", "modpack". mcver and loader slug may be NULL.
 * loader only applies to mods and modpacks. An empty query sorts by downloads. */
int mrsearch(Hits *hs, const char *type, const char *query, const char *mcver, const char *loader, int offset);
void hitsfree(Hits *hs);
int mrversions(Mvers *ms, const char *project, const char *mcver, const char *loader);
void mversfree(Mvers *ms);
/* Download into contentdir[kind] of the instance; for mods also newest compatible required dependencies,
 * recursively, skipping projects already installed. Records in <instdir>/mctui-mods.json:
 * { "<project id>": { "file": ..., "version": <version id>, "kind": <int> } } */
int mrinstall(const Inst *in, int kind, const Mver *mv);
/* Update every recorded, still present and enabled project of kind to the newest compatible version
 * (delete the old file only after the new one is in place). *n = number updated. */
int mrupdate(const Inst *in, int kind, int *n);
/* .mrpack: creates the instance (name NULL = name from the index), downloads files, applies overrides/ then client-overrides/ */
int mrpackimport(const char *path, const char *name);
int mrpackinstall(const Mver *mv, const char *name); /* download pack to a temp file, import, unlink */
