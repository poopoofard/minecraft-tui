/* See LICENSE file for copyright and license details. */
/* Files the user manages inside an instance. */
enum { CMODS, CRESOURCE, CSHADER, CWORLD, CSCREEN, CLAST };
extern const char *contentdir[CLAST];  /* "mods", "resourcepacks", "shaderpacks", "saves", "screenshots" */

typedef struct {
	char *file;    /* entry name in the directory, including ".disabled" */
	char *name;    /* display: mod name from metadata if known, else file name without .disabled */
	char *version; /* or NULL */
	int enabled;
	long size;
	long mtime;
} Content;

typedef struct {
	Content *v;
	size_t n;
} Contents;

/* list, sorted by name (screenshots and worlds: newest first). For CMODS the metadata is read from
 * fabric.mod.json, quilt.mod.json, META-INF/mods.toml, META-INF/neoforge.mods.toml or mcmod.info. A missing dir is an empty list. */
int contentlist(Contents *cs, const Inst *in, int kind);
void contentsfree(Contents *cs);
int contenttoggle(const Inst *in, int kind, const Content *c); /* add/remove ".disabled" suffix */
int contentdelete(const Inst *in, int kind, const Content *c);
int contentadd(const Inst *in, int kind, const char *path);    /* copy local file in; worlds may be dirs or zips */
