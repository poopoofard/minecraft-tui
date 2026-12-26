/* See LICENSE file for copyright and license details. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "util.h"
#include "json.h"

typedef struct {
	const char *s;
} Parser;

static void *
jerr(const char *msg)
{
	return seterr("json: %s", msg), NULL;
}

static void
skipws(Parser *p)
{
	p->s += strspn(p->s, " \t\n\r");
}

static int
parsehex4(Parser *p)
{
	char hex[5] = { 0 };

	strncpy(hex, p->s, 4);
	if (strspn(hex, "0123456789abcdefABCDEF") != 4)
		return -1;
	p->s += 4;
	return (int)strtol(hex, NULL, 16);
}

static char *
parsestr(Parser *p)
{
	static const char esc[] = "\"\\/bfnrt", map[] = "\"\\/\b\f\n\r\t";
	const char *s, *end, *t, *save;
	char *buf, *o;
	int cp, lo;
	char c;

	s = p->s + 1;
	for (end = s; *end && *end != '"'; end++)
		if (*end == '\\' && end[1])
			end++;
	if (!*end)
		return jerr("unterminated string");
	buf = xcalloc((size_t)(end - s) + 1, 1);
	o = buf;
	for (p->s = s; p->s < end;) {
		c = *p->s++;
		if (c == '\\') {
			c = *p->s++;
			if (c != 'u') {
				if (!(t = strchr(esc, c)))
					goto fail;
				*o++ = map[t - esc];
				continue;
			}
		} else {
			if ((unsigned char)c < 0x20)
				goto fail;
			*o++ = c;
			continue;
		}
		cp = parsehex4(p);
		if (cp >= 0xD800 && cp <= 0xDBFF && p->s[0] == '\\' && p->s[1] == 'u') {
			save = p->s;
			p->s += 2;
			lo = parsehex4(p);
			if (lo >= 0xDC00 && lo <= 0xDFFF)
				cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
			else {
				p->s = save;
				cp = 0xFFFD;
			}
		} else if (cp >= 0xD800 && cp <= 0xDFFF)
			cp = 0xFFFD;
		if (cp <= 0)
			goto fail;
		o = pututf8(o, (unsigned)cp);
	}
	*o = '\0';
	p->s = end + 1;
	return buf;
fail:
	free(buf);
	return jerr("invalid string");
}

static Json *
parsenum(Parser *p)
{
	const char *start = p->s, *s = start, *q;
	Json *v;
	char *end;
	double d;

	if (*s == '-')
		s++;
	if (*s < '0' || *s > '9' || (*s == '0' && s[1] >= '0' && s[1] <= '9'))
		return jerr("invalid number");
	d = strtod(start, &end);
	if (strspn(start, "0123456789.eE+-") != (size_t)(end - start) ||
	    ((q = memchr(start, '.', (size_t)(end - start))) &&
	     (q + 1 == end || q[1] < '0' || q[1] > '9')))
		return jerr("invalid number");
	v = jnew(JNUM);
	v->num = d;
	v->str = xcalloc((size_t)(end - start) + 1, 1);
	memcpy(v->str, start, (size_t)(end - start));
	p->s = end;
	return v;
}

static Json *
parseval(Parser *p, int depth)
{
	static const struct {
		const char *s;
		int type, val;
	} lit[] = {
		{ "true", JBOOL, 1 }, { "false", JBOOL, 0 }, { "null", JNULL, 0 }
	};

	Json *v, *c = NULL, **tail;
	char *key = NULL;
	int i, obj;
	skipws(p);
	if ((*p->s == '{' || *p->s == '[') && depth >= 256)
		return jerr("too deep");
	switch (*p->s) {
	case '{':
	case '[':
		obj = *p->s++ == '{';
		c = jnew(obj ? JOBJ : JARR);
		tail = &c->child;
		skipws(p);
		if (*p->s == (obj ? '}' : ']')) {
			p->s++;
			return c;
		}
		for (;;) {
			if (obj) {
				skipws(p);
				if (*p->s != '"' || !(key = parsestr(p)))
					goto fail;
				skipws(p);
				if (*p->s++ != ':')
					goto fail;
			}
			if (!(v = parseval(p, depth + 1)))
				goto fail;
			v->key = key;
			key = NULL;
			*tail = v;
			tail = &v->next;
			skipws(p);
			if (*p->s == ',')
				p->s++;
			else if (*p->s == (obj ? '}' : ']')) {
				p->s++;
				return c;
			} else
				goto fail;
		}
	case '"':
		v = jnew(JSTR);
		if ((v->str = parsestr(p)))
			return v;
		jfree(v);
		return NULL;
	}
	if (*p->s == '-' || (*p->s >= '0' && *p->s <= '9'))
		return parsenum(p);
	for (i = 0; i < 3; i++)
		if (!strncmp(p->s, lit[i].s, strlen(lit[i].s))) {
			p->s += strlen(lit[i].s);
			v = jnew(lit[i].type);
			v->num = lit[i].val;
			return v;
		}
	return jerr("invalid token");
fail:
	free(key);
	jfree(c);
	return jerr("bad container");
}

Json *
jparse(const char *s)
{
	Parser p = { s };
	Json *v = parseval(&p, 0);

	if (!v)
		return NULL;
	skipws(&p);
	if (!*p.s)
		return v;
	jfree(v);
	return jerr("trailing data");
}

Json *
jparsefile(const char *path)
{
	char *s = readfile(path, NULL);
	Json *j = s ? jparse(s) : NULL;

	free(s);
	return j;
}

void
jfree(Json *j)
{
	if (!j)
		return;
	while (j->child)
		jremove(j, j->child);
	free(j->key);
	free(j->str);
	free(j);
}

static void
dumpstr(FILE *f, const char *s)
{
	static const char esc[] = "\"\\\b\f\n\r\t";
	static const char code[] = "\"\\bfnrt";
	const unsigned char *p;
	const char *t;

	if (!s)
		s = "";
	fputc('"', f);
	for (p = (const unsigned char *)s; *p; p++) {
		if ((t = strchr(esc, *p)))
			fprintf(f, "\\%c", code[t - esc]);
		else if (*p < 0x20)
			fprintf(f, "\\u%04x", *p);
		else
			fputc(*p, f);
	}
	fputc('"', f);
}

static void
dumpval(const Json *j, FILE *f, int depth)
{
	Json *it;

	if (!j || j->type == JNULL) {
		fputs("null", f);
		return;
	}
	switch (j->type) {
	case JBOOL:
		fputs(j->num ? "true" : "false", f);
		break;
	case JNUM:
		if (j->str && *j->str)
			fputs(j->str, f);
		else if (j->num != j->num || j->num - j->num != 0)
			fputs("null", f);
		else if (j->num >= 4503599627370496.0 || j->num <= -4503599627370496.0)
			fprintf(f, "%.0f", j->num);
		else
			fprintf(f, "%.17g", j->num);
		break;
	case JSTR:
		dumpstr(f, j->str);
		break;
	case JARR:
	case JOBJ:
		if (!j->child) {
			fputs(j->type == JOBJ ? "{}" : "[]", f);
			break;
		}
		fputs(j->type == JOBJ ? "{\n" : "[\n", f);
		for (it = j->child; it; it = it->next) {
			fprintf(f, "%*s", (depth + 1) * 4, "");
			if (j->type == JOBJ) {
				dumpstr(f, it->key);
				fputs(": ", f);
			}
			dumpval(it, f, depth + 1);
			fputs(it->next ? ",\n" : "\n", f);
		}
		fprintf(f, "%*s", depth * 4, "");
		fputc(j->type == JOBJ ? '}' : ']', f);
		break;
	}
}

char *
jdump(const Json *j)
{
	char *s;
	size_t n;
	FILE *f = open_memstream(&s, &n);

	if (!f)
		die("open_memstream:");
	dumpval(j, f, 0);
	if (fclose(f) != 0)
		die("open_memstream:");
	return s;
}

int
jwritefile(const char *path, const Json *j, unsigned mode)
{
	char *s = jdump(j);
	int r = writefile(path, s, strlen(s), (mode_t)mode);

	free(s);
	return r;
}

Json *
jget(const Json *j, const char *key)
{
	Json *it;

	if (!j || j->type != JOBJ || !key)
		return NULL;
	for (it = j->child; it; it = it->next)
		if (it->key && !strcmp(it->key, key))
			return it;
	return NULL;
}

Json *
jpath(const Json *j, const char *path)
{
	char *copy, *p, *key;
	Json *cur = (Json *)j;

	if (!j || !path)
		return NULL;
	copy = p = *path ? xstrdup(path) : NULL;
	while ((key = strsep(&p, "."))) {
		if (!(cur = jget(cur, key)))
			break;
	}
	free(copy);
	return cur;
}

const char *
jstr(const Json *j, const char *key)
{
	Json *v = jget(j, key);

	return v && v->type == JSTR ? v->str : NULL;
}

double
jnum(const Json *j, const char *key, double def)
{
	Json *v = jget(j, key);

	return v && v->type == JNUM ? v->num : def;
}

int
jbool(const Json *j, const char *key, int def)
{
	Json *v = jget(j, key);

	return v && v->type == JBOOL ? v->num != 0 : def;
}

size_t
jlen(const Json *j)
{
	Json *it;
	size_t n = 0;

	jforeach(it, j) n++;
	return n;
}

Json *
jnew(int type)
{
	Json *j = xcalloc(1, sizeof(Json));

	j->type = type;
	return j;
}

Json *
jnewstr(const char *s)
{
	Json *j = xcalloc(1, sizeof(Json));

	*j = (Json){ JSTR, NULL, xstrdup(s), 0, NULL, NULL };
	return j;
}

Json *
jnewnum(double n)
{
	Json *j = xcalloc(1, sizeof(Json));

	*j = (Json){ JNUM, NULL, NULL, n, NULL, NULL };
	return j;
}

Json *
jnewbool(int b)
{
	Json *j = xcalloc(1, sizeof(Json));

	*j = (Json){ JBOOL, NULL, NULL, b ? 1 : 0, NULL, NULL };
	return j;
}

Json *
jcopy(const Json *j)
{
	Json *c, *it, **tail;

	if (!j)
		return NULL;
	c = xcalloc(1, sizeof(Json));
	*c = (Json){ j->type, xstrdup(j->key), xstrdup(j->str), j->num, NULL, NULL };
	tail = &c->child;
	for (it = j->child; it; it = it->next) {
		*tail = jcopy(it);
		tail = &(*tail)->next;
	}
	return c;
}

Json *
jadd(Json *arr, Json *val)
{
	Json **p = &arr->child;

	while (*p)
		p = &(*p)->next;
	*p = val;
	val->next = NULL;
	return val;
}

Json *
jset(Json *obj, const char *key, Json *val)
{
	Json **pp;
	char *k;

	if (!obj || !key)
		return val;
	if (!val)
		return jdel(obj, key), NULL;
	k = xstrdup(key);
	for (pp = &obj->child; *pp; pp = &(*pp)->next)
		if ((*pp)->key && !strcmp((*pp)->key, k))
			break;
	val->next = *pp ? (*pp)->next : NULL;
	if (*pp)
		jfree(*pp);
	*pp = val;
	free(val->key);
	val->key = k;
	return val;
}

void
jdel(Json *obj, const char *key)
{
	Json *v;

	while ((v = jget(obj, key)))
		jremove(obj, v);
}

void
jremove(Json *parent, Json *child)
{
	Json **pp;

	for (pp = &parent->child; *pp; pp = &(*pp)->next)
		if (*pp == child) {
			*pp = child->next;
			jfree(child);
			return;
		}
}
