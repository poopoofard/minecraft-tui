/* See LICENSE file for copyright and license details. */
typedef struct {
	char *path;     /* the java binary */
	char *version;  /* "21.0.5" */
	int major;      /* 8, 17, 21 ... */
} Java;

typedef struct {
	Java *v;
	size_t n;
} Javas;

/* scan $JAVA_HOME, $PATH, /usr/lib/jvm, ~/.jdks, ~/.sdkman, datadir/java and probe each; dedup by realpath */
int javalist(Javas *js);
void javasfree(Javas *js);
int javaprobe(Java *j, const char *path);
/* malloc'd path to a java for the profile: an already installed match or, failing that and
 * if autojava (config.h), a runtime downloaded by javainstall(). */
char *javafind(const Profile *p);
/* download runtime for major version from meta uid net.minecraft.java into datadir/java/<runtime name>; returns java path */
char *javainstall(int major);
