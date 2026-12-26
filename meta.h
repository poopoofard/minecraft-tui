/* See LICENSE file for copyright and license details. */
/* Version metadata from metaurl (config.h), Prism Launcher's v1 format. */
typedef struct {
	char *version;
	char *type;     /* release, snapshot, old_beta, ... or NULL */
	char *date;     /* YYYY-MM-DD */
	int recommended;
} Ver;

typedef struct {
	Ver *v;
	size_t n;
} Vers;

/* Versions of a component, newest first as served. If mcver is set keep only versions whose
 * "requires" entry for net.minecraft (if any) equals it. */
int metaversions(Vers *vs, const char *uid, const char *mcver);
void versfree(Vers *vs);

/* All components of an instance resolved and merged, ready to launch. */
typedef struct {
	char *mcver;
	char *mctype;        /* release, snapshot ... */
	char *mainclass;
	char *mcargs;        /* minecraftArguments template */
	char *assetid, *asseturl, *assetsha1;
	long assetsize;
	char *javaname;      /* compatibleJavaName or NULL */
	int javamajors[16];  /* compatibleJavaMajors, 0 terminated */
	Strv jvmargs;        /* +jvmArgs, and agents as -javaagent:<path> */
	Strv tweakers;
	Strv traits;
	Strv classpath;      /* absolute library paths, no main jar */
	Strv natives;        /* absolute paths of jars to extract into the natives dir */
	Strv jarmods;        /* absolute paths */
	char *mainjar;       /* absolute path of the minecraft client jar */
	char *forgeinstaller;/* absolute path of the *-installer.jar in mavenFiles, or NULL */
	Dls dls;             /* everything to download: libraries, natives, mavenFiles, main jar, asset index */
} Profile;

/* Reads the instance's mmc-pack.json (and patches/<uid>.json overrides), resolves missing
 * requirements, fetches metadata and merges in "order". */
int metaresolve(Profile *p, const Inst *in);
void profilefree(Profile *p);
/* after the asset index has been downloaded: queue all objects. */
int metaassets(Dls *d, const Profile *p);
/* pre-1.7 layouts: copies objects of "virtual" / "map_to_resources" indexes to their named
 * location; *dir is malloc'd path for ${game_assets}. No-op otherwise (dir = datadir/assets). */
int metavirtual(const Profile *p, const Inst *in, char **dir);
