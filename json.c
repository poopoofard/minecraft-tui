/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include "mctui.h"

static int
hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static unsigned
hex4(const char **s)
{
	const char *p = *s;
	unsigned v = 0;
	int i, d;

	for (i = 0; i < 4; i++) {
		if ((d = hexval(p[i])) < 0)
			err("json: invalid escape");
		v = v << 4 | (unsigned)d;
	}
	*s = p + 4;
	return v;
}

static char *
parsestr(const char **sp)
{
	static const char esc[] = "\"\\/bfnrt", chr[] = "\"\\/\b\f\n\r\t";
	const char *s = *sp + 1, *t;
	char *buf, *o;
	unsigned cp;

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
				const char *p = s + 2;
				unsigned lo = 0;
				int i, d;

				for (i = 0; i < 4 && (d = hexval(p[i])) >= 0; i++)
					lo = lo << 4 | (unsigned)d;
				if (i == 4 && lo >= 0xdc00 && lo < 0xe000) {
					s = p + 4;
					cp = 0x10000 + ((cp - 0xd800) << 10) + lo - 0xdc00;
				} else
					cp = 0;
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
put(Buf *b, const char *s)
{
	bufadd(b, s, strlen(s));
}

static void
dumpstr(Buf *b, const char *s)
{
	size_t n;

	put(b, "\"");
	for (;; s++) {
		for (n = 0; (unsigned char)s[n] >= 0x20 && s[n] != '"' && s[n] != '\\'; n++)
			;
		bufadd(b, s, n);
		if (!*(s += n))
			break;
		put(b, strfmt((unsigned char)*s < 0x20 ? "\\u%04x" : "\\%c", *s));
	}
	put(b, "\"");
}

static void
newline(Buf *b, int depth)
{
	put(b, "\n");
	while (depth--)
		put(b, "    ");
}

static void
dump(Buf *b, const Json *j, int depth)
{
	const Json *it;

	if (j->type == JLIT) {
		put(b, j->str);
	} else if (j->type == JSTR) {
		dumpstr(b, j->str);
	} else {
		put(b, j->type == JOBJ ? "{" : "[");
		jforeach(it, j) {
			newline(b, depth + 1);
			if (j->type == JOBJ) {
				dumpstr(b, it->key);
				put(b, ": ");
			}
			dump(b, it, depth + 1);
			if (it->next)
				put(b, ",");
		}
		if (j->child)
			newline(b, depth);
		put(b, j->type == JOBJ ? "}" : "]");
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
	Buf b = { 0 };

	dump(&b, j, 0);
	return b.v;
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

	if (arr->type != JARR)
		err("json: not an array");
	while (*p)
		p = &(*p)->next;
	return *p = val;
}

Json *
jset(Json *obj, const char *key, Json *val)
{
	Json **p = &obj->child;

	if (obj->type != JOBJ)
		err("json: not an object");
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
