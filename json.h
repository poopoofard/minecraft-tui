/* See LICENSE file for copyright and license details. */
/* Small mutable JSON tree. Objects keep insertion order. Include <stddef.h> first. */
enum { JNULL, JBOOL, JNUM, JSTR, JARR, JOBJ };

typedef struct Json Json;
struct Json {
	int type;
	char *key;    /* set when member of an object */
	char *str;    /* JSTR value (UTF-8); JNUM: original number text */
	double num;   /* JNUM; JBOOL 0/1 */
	Json *child;  /* first element/member of JARR/JOBJ */
	Json *next;   /* next sibling */
};

#define jforeach(it, parent) for ((it) = (parent) ? (parent)->child : NULL; (it); (it) = (it)->next)

Json *jparse(const char *s);        /* whole document, depth limited; NULL + seterr on error */
Json *jparsefile(const char *path); /* NULL + seterr */
void jfree(Json *j);                /* NULL ok; frees j and its children (not siblings) */
char *jdump(const Json *j);         /* pretty printed, 4 spaces, malloc'd */
int jwritefile(const char *path, const Json *j, unsigned mode);

/* accessors: all accept j == NULL and wrong types, returning NULL / the default */
Json *jget(const Json *j, const char *key);         /* object member */
Json *jpath(const Json *j, const char *path);       /* dotted path "downloads.artifact"; keys containing '.' not supported */
const char *jstr(const Json *j, const char *key);   /* string member or NULL; borrowed */
double jnum(const Json *j, const char *key, double def);
int jbool(const Json *j, const char *key, int def);
size_t jlen(const Json *j);

/* builders */
Json *jnew(int type);
Json *jnewstr(const char *s);
Json *jnewnum(double n);  /* integers are printed without exponent or fraction */
Json *jnewbool(int b);
Json *jcopy(const Json *j);
Json *jadd(Json *arr, Json *val);                     /* append; takes ownership; returns val */
Json *jset(Json *obj, const char *key, Json *val);    /* add or replace in place; takes ownership; returns val */
void jdel(Json *obj, const char *key);
void jremove(Json *parent, Json *child);              /* unlink and free */
