/* See LICENSE file for copyright and license details. */
/* Instances, on-disk compatible with Prism Launcher:
 *   datadir/instances/<id>/{instance.cfg,mmc-pack.json,minecraft/ or .minecraft/}
 *   datadir/instgroups.json */
typedef struct {
	char *id;       /* directory name */
	char *dir;      /* absolute */
	char *gamedir;  /* dir/.minecraft if it exists, else dir/minecraft */
	char *name;
	char *group;    /* or NULL */
	char *mcver;    /* net.minecraft component version, or NULL */
	char *loader;   /* uid of the loader component, or NULL */
	char *loaderver;
	long played;    /* seconds */
	long lastplayed;/* unix time, 0 = never */
} Inst;

typedef struct {
	Inst *v;
	size_t n;
} Insts;

typedef struct {
	const char *uid;   /* meta uid */
	const char *name;  /* "Fabric" */
	const char *slug;  /* modrinth loader name "fabric" */
} Loader;
extern const Loader loaders[]; /* fabric, quilt, forge, neoforge; terminated by {0} */
const Loader *loaderbyuid(const char *uid);
const Loader *loaderbyslug(const char *slug);

/* every directory with an instance.cfg, sorted by group (NULL last) then name, strcasecmp */
int instlist(Insts *is);
void instsfree(Insts *is);
int instload(Inst *in, const char *id);
void instfree(Inst *in);

/* creates; loader/loaderver/group may be NULL. Loaded result in *out. id is derived from
 * name (filesystem safe, uniquified with -1, -2...). */
int instcreate(Inst *out, const char *name, const char *group, const char *mcver, const char *loader, const char *loaderver);
int instrename(Inst *in, const char *name);          /* display name only */
int instsetgroup(Inst *in, const char *group);       /* NULL or "" removes */
int instcopy(const Inst *in, const char *newname);
int instdelete(const Inst *in);                      /* also drops it from instgroups.json */
/* rewrite mmc-pack.json components; loader NULL = vanilla. Unknown extra components are kept,
 * stale dependencyOnly ones (lwjgl, intermediary) dropped so they are re-resolved. */
int instsetversion(Inst *in, const char *mcver, const char *loader, const char *loaderver);

/* instance.cfg [General] keys; returns malloc'd unescaped value or NULL when unset. */
char *instget(const Inst *in, const char *key);
int instset(const Inst *in, const char *key, const char *val); /* val NULL removes; other lines/sections preserved verbatim */

int instexport(const Inst *in, const char *zippath); /* Prism style zip: instance.cfg, mmc-pack.json, game dir at the root */
int instimport(const char *zippath, const char *name); /* Prism/MultiMC zip, instance.cfg at root or one dir deep */
