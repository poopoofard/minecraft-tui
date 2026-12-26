/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include "mctui.h"

static unsigned
hex4(const char **s)
{
	unsigned v;

	if (strspn(*s, "0123456789abcdefABCDEF") < 4 || sscanf(*s, "%4x", &v) != 1)
		err("json: invalid escape");
	*s += 4;
	return v;
}

static char *
parsestr(const char **sp)
{
	static const char esc[] = "\"\\/bfnrt", chr[] = "\"\\/\b\f\n\r\t";
	const char *s = *sp + 1, *t;
	char *buf, *o;
	unsigned cp, lo;

	for (t = s; *t && *t != '"'; t++)
		if (*t == '\\' && t[1])
			t++;
	buf = o = xcalloc((size_t)(t - s) + 1, 1);
	while (*s != '"') {
		if ((unsigned char)*s < 0x20)
			err("json: invalid string");
		if (*s != '\\') {
			*o++ = *s++;
		} else if (*++s != 'u') {
			if (!*s || !(t = strchr(esc, *s++)))
				err("json: invalid escape");
			*o++ = chr[t - esc];
		} else {
			s++;
			cp = hex4(&s);
			if (cp >= 0xd800 && cp < 0xdc00 && s[0] == '\\' && s[1] == 'u') {
				s += 2;
				lo = hex4(&s);
				cp = lo >= 0xdc00 && lo < 0xe000 ? 0x10000 + ((cp - 0xd800) << 10) + lo - 0xdc00 : 0;
			}
			o = pututf8(o, !cp || (cp >= 0xd800 && cp < 0xe000) ? 0xfffd : cp);
		}
	}
	*sp = s + 1;
	return buf;
}

static const char *
skipws(const char *s)
{
	return s + strspn(s, " \t\r\n");
}

static Json *
parseval(const char **sp, int depth)
{
	const char *s = skipws(*sp);
	Json *j, **tail;
	char *key = NULL, *end, close = *s == '{' ? '}' : ']';

	if (*s == '"') {
		j = jnew(JSTR, NULL);
		j->str = parsestr(&s);
	} else if (*s == '{' || *s == '[') {
		if (depth > 200)
			err("json: nested too deeply");
		j = jnew(*s == '{' ? JOBJ : JARR, NULL);
		tail = &j->child;
		s = skipws(s + 1);
		while (*s != close) {
			if (j->child && *s++ != ',')
				err("json: expected , or %c", close);
			s = skipws(s);
			if (j->type == JOBJ) {
				if (*s != '"' || !(key = parsestr(&s)) || *(s = skipws(s)) != ':')
					err("json: invalid object");
				s++;
			}
			*tail = parseval(&s, depth + 1);
			(*tail)->key = key;
			tail = &(*tail)->next;
			s = skipws(s);
		}
		s++;
	} else {
		j = jnew(JLIT, NULL);
		j->str = substrdup(s, strcspn(s, " \t\r\n,]}"));
		s += strlen(j->str);
		strtod(j->str, &end);
		if (strcmp(j->str, "true") && strcmp(j->str, "false") && strcmp(j->str, "null") &&
		    (*end || !*j->str || strspn(j->str, "0123456789+-.eE") != strlen(j->str)))
			err("json: invalid value");
	}
	*sp = s;
	return j;
}

Json *
jparse(const char *s)
{
	Json *j = parseval(&s, 0);

	if (*skipws(s))
		err("json: trailing data");
	return j;
}

Json *
jload(const char *path)
{
	char *s = readfile(path, NULL);

	return s ? jparse(s) : NULL;
}

static void
dumpstr(FILE *f, const char *s)
{
	fputc('"', f);
	for (; *s; s++)
		fprintf(f, *s == '"' || *s == '\\' ? "\\%c" : (unsigned char)*s < 0x20 ? "\\u%04x" : "%c", *s);
	fputc('"', f);
}

static void
dump(FILE *f, const Json *j, int depth)
{
	const Json *it;

	if (j->type == JLIT) {
		fputs(j->str, f);
	} else if (j->type == JSTR) {
		dumpstr(f, j->str);
	} else {
		fputc(j->type == JOBJ ? '{' : '[', f);
		jforeach(it, j) {
			fprintf(f, "\n%*s", (depth + 1) * 4, "");
			if (j->type == JOBJ) {
				dumpstr(f, it->key);
				fputs(": ", f);
			}
			dump(f, it, depth + 1);
			if (it->next)
				fputc(',', f);
		}
		if (j->child)
			fprintf(f, "\n%*s", depth * 4, "");
		fputc(j->type == JOBJ ? '}' : ']', f);
	}
}

Json *
jloadobj(const char *path)
{
	Json *j = jload(path);

	if (j && j->type != JOBJ)
		err("%s: not a JSON object", path);
	return j ? j : jnew(JOBJ, NULL);
}

char *
jdump(const Json *j)
{
	char *buf, *s;
	size_t n;
	FILE *f = open_memstream(&buf, &n);

	if (!f)
		err("out of memory");
	dump(f, j, 0);
	fclose(f);
	s = xstrdup(buf);
	free(buf);
	return s;
}

void
jsave(const char *path, const Json *j, unsigned mode)
{
	char *s = jdump(j);

	writefile(path, s, strlen(s), (mode_t)mode);
}

Json *
jget(const Json *j, const char *key)
{
	Json *it = NULL;

	if (j && j->type == JOBJ)
		jforeach(it, j)
			if (!strcmp(it->key, key))
				break;
	return it;
}

const char *
jstr(const Json *j, const char *key)
{
	Json *v = jget(j, key);

	return v && v->type == JSTR && *v->str ? v->str : NULL;
}

double
jnum(const Json *j, const char *key)
{
	Json *v = jget(j, key);

	return v && v->type == JLIT ? strtod(v->str, NULL) : 0;
}

int
jbool(const Json *j, const char *key)
{
	Json *v = jget(j, key);

	return v && v->type == JLIT && !strcmp(v->str, "true");
}

Json *
jnew(int type, const char *str)
{
	Json *j = xcalloc(1, sizeof *j);

	j->type = type;
	j->str = xstrdup(str);
	return j;
}

Json *
jadd(Json *arr, Json *val)
{
	Json **p = &arr->child;

	while (*p)
		p = &(*p)->next;
	return *p = val;
}

Json *
jset(Json *obj, const char *key, Json *val)
{
	Json **p = &obj->child;

	while (*p && strcmp((*p)->key, key))
		p = &(*p)->next;
	if (val) {
		val->key = xstrdup(key);
		val->next = *p ? (*p)->next : NULL;
		*p = val;
	} else if (*p) {
		*p = (*p)->next;
	}
	return val;
}

Json *
jsets(Json *obj, const char *key, const char *s)
{
	return s ? jset(obj, key, jnew(JSTR, s)) : NULL;
}
