/* See LICENSE file for copyright and license details. */
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

/* util.c */
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#ifndef MAX /* some systems have them in <sys/param.h> */
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifdef __GNUC__
#define NORETURN __attribute__((noreturn))
#else
#define NORETURN
#endif
/* append an item to any zero-initialised struct { T *v; size_t n; } */
#define PUSH(a, ...) ((a)->v = (a)->n & ((a)->n + 1) ? (a)->v : \
	xrealloc((a)->v, ((a)->n + 1) * 2 * sizeof *(a)->v), \
	(a)->v[(a)->n++] = (__VA_ARGS__))

/* growable NULL-terminated string vector; zero-initialise before use */
typedef struct {
	char **v;
	size_t n;
} Strv;

/* growable bytes with a NUL after them; zero-initialise before use, v is NULL until the first bufadd() */
typedef struct {
	char *v;
	size_t n, size;
} Buf;

/* Errors: err() formats errstr and jumps back to the innermost try(), which then returns -1.
 * Outside of any try() it prints the message and exits. So no function has to pass errors on;
 * the few that hold something besides memory use try() to clean up. */
extern char errstr[512];
NORETURN void err(const char *fmt, ...);
#define syserr(what) err("%s: %s", what, strerror(errno))
int try(void (*fn)(void *), void *arg);

/* Memory is never freed piecemeal. Everything this program allocates goes on one
 * stack: memfree() releases all that was allocated since the matching memmark().
 * The UI does this around every key, so nothing may be kept across keys. */
void *memmark(void);
void memfree(void *mark);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t size); /* p keeps its place on the stack */
char *xstrdup(const char *s); /* NULL -> NULL */
char *substrdup(const char *s, size_t n);

char *strfmt(const char *fmt, ...);
char *strtoken(char **s, const char *delim); /* strsep(), which is not in POSIX */
char *strrepl(const char *s, const char *from, const char *to); /* all occurrences */
int hassuffix(const char *s, const char *suffix); /* ignores case */
int streq(const char *a, const char *b); /* 0 if either is NULL */
char *urlencode(const char *s);
char *pututf8(char *o, unsigned cp); /* writes 1-4 bytes, returns the end; no NUL */

void bufadd(Buf *b, const void *p, size_t n);
void strvpush(Strv *sv, const char *s); /* keeps v[n] == NULL; does not copy */
void strvadd(Strv *sv, const char *const *more); /* NULL-terminated */
#define ADD(sv, ...) strvadd(sv, (const char *[]){ __VA_ARGS__, NULL })
int strvhas(const Strv *sv, const char *s);
void strvsplit(Strv *sv, const char *s); /* append shell-like words of s; handles '' "" and \ ; no expansion */

int exists(const char *path);
int isdir(const char *path);
char *abspath(const char *path); /* without symlinks; it must exist */
void mkdirs(const char *path); /* mkdir -p */
void mkparent(const char *path); /* mkdir -p on dirname of path */
char *readfile(const char *path, size_t *len); /* NUL-terminated, NULL if there is no such file; len may be NULL */
void writefile(const char *path, const void *buf, size_t len, mode_t mode); /* atomic; creates parents */
void rmrf(const char *path);
void cprf(const char *src, const char *dst); /* keeps modes and symlinks */
void listdir(Strv *sv, const char *path); /* append entry names sorted by strcasecmp, none if there is no such directory */
/* a relative path from an untrusted archive or index is safe if it is not empty, not absolute
 * and has no "..", backslash or control characters */
int safepath(const char *rel);
int safename(const char *s); /* safepath without slashes and leading dot */

char *hash(const char *alg, const void *buf, size_t len); /* lowercase hex; alg: "SHA1", "SHA256", "MD5" */
char *hashfile(const char *alg, const char *path); /* the same of a file, NULL if it cannot be read */
int ishex(const char *s, size_t n); /* exactly n hex digits */

int run(char *const *argv, char **out); /* wait for a program; its exit status and all output */
int detach(void); /* returns twice: 0 here, 1 in a new process leading its own session */

/* data directory, set up by initdirs(). Layout is Prism Launcher compatible. */
extern char *datadir;
/* dir (from -d, or NULL) or $MCTUI_DIR or $XDG_DATA_HOME/minecraft-tui or ~/.local/share/minecraft-tui */
void initdirs(const char *dir);
#define datapath(...) strfmt("%s/%s", datadir, strfmt(__VA_ARGS__))

/* json.c */
/* Small mutable JSON tree. Objects keep insertion order. */
enum { JLIT, JSTR, JARR, JOBJ };

typedef struct Json Json;
struct Json {
	int type;
	char *key;    /* set when member of an object */
	char *str;    /* JSTR: value (UTF-8); JLIT: text of a number, true, false or null */
	Json *child;  /* first element/member of JARR/JOBJ */
	Json *next;   /* next sibling */
};

/* parent may be NULL */
#define jforeach(it, parent) for ((it) = (parent) ? (parent)->child : NULL; (it); (it) = (it)->next)

Json *jparse(const char *s);       /* whole document */
Json *jload(const char *path);     /* NULL if there is no such file */
Json *jloadobj(const char *path);  /* an empty object if there is no such file */
char *jdump(const Json *j);        /* pretty printed, 4 spaces */
void jsave(const char *path, const Json *j, unsigned mode);

/* accessors: all accept j == NULL and wrong types, returning NULL / 0 */
Json *jget(const Json *j, const char *key);
const char *jstr(const Json *j, const char *key);   /* NULL if missing, not a string OR EMPTY */
double jnum(const Json *j, const char *key);
int jbool(const Json *j, const char *key);

/* builders; a node may be in one tree only */
Json *jnew(int type, const char *str);
Json *jadd(Json *arr, Json *val);        /* append; returns val */
Json *jset(Json *obj, const char *key, Json *val); /* add or replace; val NULL deletes; returns val */
Json *jsets(Json *obj, const char *key, const char *s); /* set a string, nothing if s is NULL */

/* net.c */
/* One file to fetch. */
typedef struct {
	const char *url, *path, *sum; /* path absolute, sum SHA-1 or SHA-256 or NULL */
	long size;                     /* expected or 0 */
	int exec, tries;               /* exec: chmod 755; the rest is for dlrun() */
	void *easy;
	FILE *fp;
} Dl;

typedef struct {
	Dl *v;
	size_t n;
} Dls;

/* hook called during transfers; nonzero return cancels. total 0 = unknown */
extern int (*progress)(const char *what, long done, long total);

/* GET, or POST if post is set. hdrs is a NULL-terminated array of "Name: value" or NULL.
 * Without status any status >= 400 is an error, otherwise the body is returned whatever it is. */
char *http(const char *url, const char **hdrs, const char *post, long *status);
/* Get and parse JSON. If path is set a copy is kept there, used without asking the
 * server for maxage seconds and after that whenever the request fails. */
Json *fetch(const char *url, const char *path, long maxage);

/* does not copy its strings; duplicate paths are allowed and dropped by dlrun */
void dladd(Dls *d, const char *url, const char *path, const char *sum, long size, int exec);
/* Fetch everything not already present and valid, maxconns (config.h) in parallel, retrying each
 * file 3 times, verifying them, writing "<path>.part" then renaming. Existing files are valid if
 * the size matches, or the sum when the size is unknown. */
void dlrun(Dls *d, const char *what);

/* zip.c */
/* Archive helpers over libarchive. Unsafe entry names and symlinks leaving dst are errors. */

/* Extract entries whose name starts with prefix ("" = all) into dst with the
 * prefix stripped. excl: NULL or NULL-terminated list of name prefixes to skip.
 * strip: number of leading path components to drop (after prefix handling). */
void unzip(const char *archive, const char *dst, const char *prefix, const char *const *excl, int strip);
char *zipread(const char *archive, const char *name); /* one member, or NULL if there is none */
/* Several at once, which is a lot faster. names is NULL-terminated, out[i] gets what zipread() returns
 * for names[i]. It is done as soon as it has names[0], the others may be NULL then. */
void zipreads(const char *archive, const char *const *names, char **out);
/* Create zip from the contents of dir, skipping relative names starting with any excl entry. */
void zipdir(const char *archive, const char *dir, const char *const *excl);
/* Merge the archives in srcs; later ones win, META-INF/ of srcs[0] is dropped. For legacy jar mods. */
void zipmerge(const char *out, char *const *srcs);

/* inst.c */
/* Instances, on-disk compatible with Prism Launcher:
 *   datadir/instances/<id>/{instance.cfg,mmc-pack.json,minecraft/ or .minecraft/}
 *   datadir/instgroups.json */
typedef struct {
	const char *uid;   /* meta uid */
	const char *name;  /* "Fabric" */
	const char *slug;  /* modrinth loader name "fabric" */
} Loader;
extern const Loader loaders[]; /* fabric, quilt, forge, neoforge; terminated by {0} */
const Loader *loaderby(const char *s); /* by uid or slug, or NULL */

typedef struct {
	const char *id;       /* directory name */
	const char *dir;      /* absolute */
	const char *gamedir;  /* dir/.minecraft if it exists, else dir/minecraft */
	const char *name;
	const char *group;    /* or NULL */
	const char *mcver;    /* net.minecraft component version, or NULL */
	const Loader *loader; /* or NULL */
	const char *loaderver;
	long played;          /* seconds */
} Inst;

typedef struct {
	Inst *v;
	size_t n;
} Insts;

/* every directory with an instance.cfg, sorted by group (NULL last) then name, strcasecmp */
void instlist(Insts *is);
void instload(Inst *in, const char *id);
/* the id is derived from the name: filesystem safe, made unique with -1, -2... */
void instcreate(Inst *in, const char *name, const char *mcver, const Loader *loader, const char *loaderver);
void instcopy(const Inst *in, const char *newname);
void instdelete(const Inst *in);
void instsetgroup(const Inst *in, const char *group); /* NULL or "" for none */
/* rewrite the components in mmc-pack.json; loader NULL = vanilla. Unknown extra components are kept,
 * the ones that depend on the version (lwjgl, intermediary) dropped so they are resolved again. */
void instsetversion(const Inst *in, const char *mcver, const Loader *loader, const char *loaderver);

/* instance.cfg [General] keys; NULL when unset or empty. Other lines are preserved. */
char *instget(const Inst *in, const char *key);
int insttrue(const Inst *in, const char *key); /* value is "true" */
void instset(const Inst *in, const char *key, const char *val); /* val NULL or "" removes */

/* Prism/MultiMC zip: instance.cfg, mmc-pack.json and game dir at the root, or for import one dir deep */
void instexport(const Inst *in, const char *zippath);
void instimport(const char *zippath);

/* content.c */
/* Files the user manages inside an instance. */
enum { CMODS, CRESOURCE, CSHADER, CWORLD, CSCREEN, CLAST };
extern const char *const contentdir[CLAST];  /* "mods", "resourcepacks", "shaderpacks", "saves", "screenshots" */

typedef struct {
	const char *file;    /* entry name in the directory, including ".disabled" */
	const char *name;    /* mod name from metadata if known, else file name without .disabled */
	const char *version; /* or NULL */
	int enabled;
	time_t mtime;
} Content;

typedef struct {
	Content *v;
	size_t n;
} Contents;

/* sorted by name, screenshots and worlds newest first */
void contentlist(Contents *cs, const Inst *in, int kind);
char *contentpath(const Inst *in, int kind, const char *file);
void contenttoggle(const Inst *in, int kind, const char *file); /* add/remove ".disabled" suffix */
void contentadd(const Inst *in, int kind, const char *path);    /* copy local file in; worlds may be dirs or zips */

/* meta.c */
/* Version metadata from metaurl (config.h), Prism Launcher's v1 format. */
typedef struct {
	const char *version;
	const char *type;     /* release, snapshot, old_beta, ... or NULL */
	const char *date;     /* YYYY-MM-DD */
	int recommended;
} Ver;

typedef struct {
	Ver *v;
	size_t n;
} Vers;

/* Versions of a component, newest first as served. If mcver is set keep only versions whose
 * "requires" entry for net.minecraft (if any) equals it. */
void metaversions(Vers *vs, const char *uid, const char *mcver);

/* All components of an instance resolved and merged, ready to launch. */
typedef struct {
	const char *mcver, *mctype;  /* type: release, snapshot ... */
	const char *mainclass;
	const char *mcargs;          /* minecraftArguments template */
	const char *assetid;
	const Json *javamajors;      /* array, preferred first */
	Strv jvmargs, tweakers, traits;
	Strv classpath, natives, jarmods; /* absolute paths; natives are to be extracted */
	const char *mainjar;         /* the minecraft client jar */
	const char *forgeinstaller;  /* the *-installer.jar in mavenFiles, or NULL */
	Dls dls;                     /* everything above */
} Profile;

/* Reads the instance's mmc-pack.json (and patches/<uid>.json overrides), resolves missing
 * requirements, fetches metadata and merges in "order". */
void metaresolve(Profile *p, const Inst *in);
/* Downloads the assets, after p->dls. Returns the path for ${game_assets}: before 1.7 that
 * is a directory where they have their real names. */
char *metaassets(const Profile *p, const Inst *in);

/* java.c */
typedef struct {
	const char *path;     /* the java binary */
	const char *version;  /* "21.0.5", or NULL if it does not work */
	int major;            /* 8, 17, 21 ... */
} Java;

typedef struct {
	Java *v;
	size_t n;
} Javas;

Java javaprobe(const char *path);
/* all in datadir/java, /usr/lib/jvm, /usr/jdk/instances, /usr/local (FreeBSD), ~/.jdks, ~/.sdkman, $JAVA_HOME and $PATH */
void javalist(Javas *js);
/* one for the first of the majors (JSON array) there is one for. Failing that, and
 * if autojava (config.h) is set, a runtime downloaded by javainstall(). */
Java javafind(const Json *majors);
char *javainstall(int major); /* download a runtime into datadir/java, returns the binary */

/* auth.c */
/* Accounts in datadir/mctui-accounts.json, mode 0600. (Not Prism's accounts.json, which is never written.)
 * [{ "type": "MSA" or "offline", "name", "uuid": 32 hex digits, "token": of minecraft,
 *    "expires": unix time of that, "refresh": microsoft token unless imported, "active" }] */
Json *acctload(void);
Json *acctactive(const Json *accts); /* or NULL */
/* these change the list and save it */
void acctactivate(Json *accts, const Json *a);
void acctremove(Json *accts, const Json *a);
/* offline profile, uuid = md5 of "OfflinePlayer:<name>" (version 3) */
void acctoffline(Json *accts, const char *name);
/* read-only import of accounts whose minecraft token has not expired from Prism's accounts.json (path) */
void acctimport(Json *accts, const char *path);
void acctrefresh(Json *accts, Json *a); /* make sure the token is usable */

/* Microsoft device code flow, needs msaclientid (config.h or $MCTUI_CLIENT_ID) */
typedef struct {
	const char *usercode, *url, *devicecode;
	time_t interval, next, expires; /* seconds between polls; unix times */
} Devcode;
void msabegin(Devcode *dc);
int msapoll(Devcode *dc, Json *accts); /* does nothing before next; 1 = pending, 0 = account added, made active and saved */

/* launch.c */
enum { LONLINE, LOFFLINE, LDEMO };

/* Download everything, extract natives and build the java command line. a may be NULL only
 * for LDEMO. world: directory name to quick play or NULL; server: "host[:port]" to join or NULL. */
void launchargv(Strv *argv, const Inst *in, const Json *a, int mode, const char *world, const char *server);
/* Run that with the pre-launch, wrapper and post-exit commands and count the time played. fg waits
 * for the game to exit, otherwise a new process does that, with the output in <instdir>/mctui.log. */
void launch(const Inst *in, const Json *a, int mode, const char *world, const char *server, int fg);
pid_t launchpid(const Inst *in); /* of the process looking after a running game, or 0 */
void launchkill(const Inst *in); /* ask it to quit, after killwait (config.h) seconds or the second time force it */

/* modrinth.c */
/* Lists as the API returns them. kind is one of the above or CLAST for modpacks. With in only
 * what fits the instance is returned. An empty query sorts by downloads. */
Json *mrsearch(int kind, const Inst *in, const char *query, int offset);
Json *mrversions(int kind, const Inst *in, const char *project);
/* Download into the instance; for mods also newest compatible required dependencies, recursively,
 * skipping projects already installed. Records in <instdir>/mctui-mods.json:
 * { "<project id>": { "file": ..., "version": <version id>, "kind": <int> } }
 * Returns the file name. */
const char *mrinstall(const Inst *in, int kind, const Json *version);
/* Update every recorded, still present and enabled project of kind to the newest compatible
 * version. Returns the number updated. */
int mrupdate(const Inst *in, int kind);
/* .mrpack: creates the instance, downloads files, applies overrides/ then client-overrides/ */
void mrpackimport(const char *path);
void mrpackinstall(const Json *version);

/* ui.c */
/* Curses widgets. Everything handles KEY_RESIZE and multibyte text. Colours come from config.h. */
enum { ColNorm, ColSel, ColTitle, ColDim, ColGood, ColBad, ColLast };

typedef struct {
	const char *text; /* what follows a tab is aligned right */
	int col;          /* one of the above; the cursor skips ColTitle */
	const void *data; /* for the caller, may be NULL */
} Row;

typedef struct {
	const char *title, *status; /* top bar, left and right */
	Row *v;             /* rebuilt by the caller, usually with PUSH() */
	size_t n;
	size_t cur, top;    /* kept by uilist() */
	char was[128];      /* the row the cursor was on, found again if it moves */
} List;

void uiinit(void);
void uiend(void);
/* Draw and wait for a key. Moving (j k ^D ^U g G and the usual keys) and searching (/ n) is handled
 * here. Returns any other key, Enter always as '\n', or ERR after uitimeout ms without one. */
int uilist(List *l);
void uimsg(int col, const char *fmt, ...); /* in the bottom bar until the next key */
/* These three fail with an empty message if the user changes their mind. */
char *uiprompt(const char *label, const char *init); /* one line of input, init may be NULL */
void uiconfirm(const char *fmt, ...);
const void *uimenu(List *l); /* pick a row, returns its data */
void uirun(const char *cmd, const char *arg); /* leave curses, run cmd with arg appended, come back */
int uiprogress(const char *what, long done, long total); /* returns 1 on Esc or ^C */
