/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "util.h"
#include "json.h"

struct tbuf {
	char *s;
	size_t n;
	size_t cap;
};

static void
tadd(struct tbuf *b, const char *s)
{
	size_t k = strlen(s);

	if (b->n + k + 1 > b->cap) {
		b->cap = b->cap ? b->cap * 2 : 1024;
		while (b->cap < b->n + k + 1)
			b->cap *= 2;
		b->s = xrealloc(b->s, b->cap);
	}
	memcpy(b->s + b->n, s, k);
	b->n += k;
	b->s[b->n] = '\0';
}

static Json *
mustparse(const char *s)
{
	Json *j = jparse(s);

	assert(j != NULL);
	return j;
}

static void
testbasics(void)
{
	Json *j, *v;
	const char *bad[] = {
		"", " ", "{", "[", "{\"a\"}", "{\"a\":}", "[1,]", "[,1]",
		"{\"a\":1,}", "01", "-", "1.", ".1", "+1", "1e", "1e+",
		"truex", "nullx", "tru", "[1 2]", "[01]", "{\"a\" 1}",
		"\"unterminated", "\"bad\x01\"", "\"\\x\"", "\"\\u12\"",
		"\"\\uZZZZ\"", "1 2", "{} x", "\"a\"\"b\""
	};
	size_t i;

	j = mustparse("{\"a\": true, \"b\": false, \"c\": null, "
		      "\"n\": 123, \"f\": -1.5e2, \"s\": \"hi\"}");
	assert(j->type == JOBJ && jlen(j) == 6);
	assert(jbool(j, "a", 0) == 1);
	assert(jbool(j, "b", 1) == 0);
	assert(jbool(j, "missing", 1) == 1);
	assert(jbool(j, "n", 5) == 5);
	assert(jnum(j, "n", 0) == 123);
	assert(jnum(j, "f", 0) == -150);
	assert(jnum(j, "s", 7) == 7);
	assert(jnum(j, "missing", 9) == 9);
	assert(jnum(NULL, "x", 4) == 4);
	assert(!strcmp(jstr(j, "s"), "hi"));
	assert(jstr(j, "n") == NULL);
	assert(jstr(j, "missing") == NULL);
	assert(jstr(NULL, "x") == NULL);
	assert(jbool(NULL, "x", 2) == 2);
	assert(jget(j, "c") && jget(j, "c")->type == JNULL);
	assert(jget(NULL, "a") == NULL);
	assert(jget(j, "nope") == NULL);
	jfree(j);

	j = mustparse("[1, \"two\", [true], {\"x\": 3}, null]");
	assert(j->type == JARR && jlen(j) == 5);
	v = j->child;
	assert(v && v->type == JNUM && v->num == 1);
	v = v->next;
	assert(v && v->type == JSTR && !strcmp(v->str, "two"));
	v = v->next;
	assert(v && v->type == JARR && jlen(v) == 1);
	v = v->next;
	assert(v && v->type == JOBJ && jnum(v, "x", 0) == 3);
	assert(jpath(j, "x") == NULL);
	jfree(j);

	j = mustparse("[]");
	assert(jlen(j) == 0 && j->child == NULL);
	free(jdump(j));
	jfree(j);
	j = mustparse("\"x\"");
	assert(jlen(j) == 0);
	assert(jpath(j, "") == j);
	jfree(j);
	j = mustparse("\"\"");
	assert(j->str && !*j->str);
	jfree(j);

	j = mustparse("{\"a\":{\"b\":{\"c\":[10,20]}}}");
	assert(jpath(j, "a.b.c") != NULL);
	assert(jpath(j, "a.b.c")->type == JARR);
	assert(jpath(j, "a.b.x") == NULL);
	assert(jpath(j, "a.b.c.d") == NULL);
	assert(jpath(j, "a.") == NULL);
	assert(jpath(NULL, "a") == NULL);
	jfree(j);

	for (i = 0; i < LEN(bad); i++) {
		j = jparse(bad[i]);
		assert(j == NULL);
		assert(errstr[0] != '\0');
	}
}

static void
testdepth(void)
{
	char *s;
	Json *j;
	int i, n;

	n = 256;
	s = xcalloc(2 * n + 2, 1);
	for (i = 0; i < n; i++)
		s[i] = '[';
	s[n] = '0';
	for (i = 0; i < n; i++)
		s[n + 1 + i] = ']';
	j = jparse(s);
	assert(j != NULL);
	jfree(j);
	free(s);

	n = 257;
	s = xcalloc(2 * n + 2, 1);
	for (i = 0; i < n; i++)
		s[i] = '[';
	s[n] = '0';
	for (i = 0; i < n; i++)
		s[n + 1 + i] = ']';
	assert(jparse(s) == NULL);
	free(s);
}

static void
teststrings(void)
{
	Json *j;

	j = mustparse("\"\\u00e9\\u20ac\"");
	assert(!strcmp(j->str, "\xc3\xa9\xe2\x82\xac"));
	jfree(j);
	j = mustparse("\"\\ud83d\\ude00\"");
	assert(!strcmp(j->str, "\xf0\x9f\x98\x80"));
	jfree(j);
	j = mustparse("\"\\uD83D\\uDE00\"");
	assert(!strcmp(j->str, "\xf0\x9f\x98\x80"));
	jfree(j);
	j = mustparse("\"\\ud800\"");
	assert(!strcmp(j->str, "\xef\xbf\xbd"));
	jfree(j);
	j = mustparse("\"\\udc00\"");
	assert(!strcmp(j->str, "\xef\xbf\xbd"));
	jfree(j);
	j = mustparse("\"\\ud800\\u0041\"");
	assert(!strcmp(j->str, "\xef\xbf\xbd" "A"));
	jfree(j);
	j = mustparse("\"\\ud800\\ud800\"");
	assert(!strcmp(j->str, "\xef\xbf\xbd\xef\xbf\xbd"));
	jfree(j);
	j = mustparse("\"a\\/b\\b\\f\\n\\r\\t\\\\\\\"\"");
	assert(!strcmp(j->str, "a/b\b\f\n\r\t\\\""));
	jfree(j);
	j = mustparse("\"h\xc3\xa9\"");
	assert(!strcmp(j->str, "h\xc3\xa9"));
	jfree(j);
	assert(jparse("\"\\u0000\"") == NULL);
}

static void
testnumbers(void)
{
	Json *j, *big, *copy;
	char *d, *d2;

	j = mustparse("{\"big\": 9007199254740993}");
	big = jget(j, "big");
	assert(big && big->type == JNUM && big->str);
	assert(!strcmp(big->str, "9007199254740993"));
	d = jdump(j);
	assert(strstr(d, "9007199254740993") != NULL);
	copy = mustparse(d);
	assert(!strcmp(jget(copy, "big")->str, "9007199254740993"));
	d2 = jdump(copy);
	assert(!strcmp(d, d2));
	free(d);
	free(d2);
	jfree(copy);
	jfree(j);

	j = mustparse("123456789012345678901234567890");
	assert(j->type == JNUM && !strcmp(j->str, "123456789012345678901234567890"));
	d = jdump(j);
	assert(strstr(d, "123456789012345678901234567890") != NULL);
	free(d);
	jfree(j);

	j = jnewnum(3.0);
	d = jdump(j);
	assert(!strcmp(d, "3"));
	free(d);
	jfree(j);
	j = jnewnum(-4.0);
	d = jdump(j);
	assert(!strcmp(d, "-4"));
	free(d);
	jfree(j);
	j = jnewnum(1.5);
	d = jdump(j);
	assert(!strcmp(d, "1.5"));
	free(d);
	jfree(j);
	j = jnewnum(1e20);
	d = jdump(j);
	assert(strchr(d, 'e') == NULL && strchr(d, '.') == NULL);
	free(d);
	jfree(j);
}

static void
testbuild(void)
{
	Json *obj, *v, *copy, *arr, *src, *last;
	char *d, *d2;
	const char *want =
		"{\n"
		"    \"a\": 1,\n"
		"    \"b\": \"replaced\",\n"
		"    \"c\": true,\n"
		"    \"d\": null\n"
		"}";
	int i;

	obj = jnew(JOBJ);
	assert(obj->type == JOBJ && obj->child == NULL);
	v = jnewnum(1.0);
	assert(jset(obj, "a", v) == v);
	assert(!strcmp(v->key, "a"));
	jset(obj, "b", jnewstr("two"));
	jset(obj, "c", jnewbool(1));
	jset(obj, "d", jnew(JNULL));
	assert(jlen(obj) == 4);
	assert(jnum(obj, "a", 0) == 1);
	assert(!strcmp(jstr(obj, "b"), "two"));
	assert(jbool(obj, "c", 0) == 1);
	jset(obj, "b", jnewstr("replaced"));
	assert(jlen(obj) == 4);
	assert(jget(obj, "b")->next == jget(obj, "c"));
	assert(!strcmp(jstr(obj, "b"), "replaced"));
	d = jdump(obj);
	assert(!strcmp(d, want));
	free(d);

	copy = jcopy(obj);
	d = jdump(obj);
	d2 = jdump(copy);
	assert(!strcmp(d, d2));
	free(d);
	free(d2);
	jset(copy, "a", jnewnum(99));
	assert(jnum(obj, "a", 0) == 1);
	assert(jnum(copy, "a", 0) == 99);
	jfree(copy);
	assert(jcopy(NULL) == NULL);

	jdel(obj, "c");
	assert(jlen(obj) == 3 && jget(obj, "c") == NULL);
	v = jget(obj, "b");
	jremove(obj, v);
	assert(jlen(obj) == 2 && jget(obj, "b") == NULL);
	jdel(obj, "a");
	assert(jlen(obj) == 1);
	jset(obj, "x", jnewnum(2));
	assert(jset(obj, "x", NULL) == NULL);
	assert(jlen(obj) == 1 && jget(obj, "x") == NULL);
	jfree(obj);

	arr = jnew(JARR);
	for (i = 0; i < 10; i++)
		jadd(arr, jnewnum(i));
	assert(jlen(arr) == 10);
	d = jdump(arr);
	src = mustparse(d);
	assert(jlen(src) == 10);
	last = src->child;
	while (last->next)
		last = last->next;
	assert(last->type == JNUM && last->num == 9);
	free(d);
	jfree(src);
	jfree(arr);

	src = mustparse("{\"x\": [1, {\"y\": \"z\"}], "
			"\"n\": 12345678901234567890}");
	copy = jcopy(src);
	assert(jlen(copy) == 2);
	assert(jstr(jpath(copy, "x"), "y") == NULL);
	assert(jpath(copy, "x")->child->next->type == JOBJ);
	jfree(src);
	jfree(copy);

	v = jnewstr("a\"b\\c\n\x01");
	d = jdump(v);
	assert(!strcmp(d, "\"a\\\"b\\\\c\\n\\u0001\""));
	free(d);
	jfree(v);
	v = jnewstr(NULL);
	d = jdump(v);
	assert(!strcmp(d, "\"\""));
	free(d);
	jfree(v);
	v = jnew(JNULL);
	d = jdump(v);
	assert(!strcmp(d, "null"));
	free(d);
	jfree(v);
}

static void
testfile(const char *dir)
{
	char *path, *missing, *bad;
	Json *doc, *loaded;
	char *d1, *d2;
	struct stat st;

	path = strfmt("%s/sub/obj.json", dir);
	doc = mustparse("{\"url\": \"https://x\", "
			"\"big\": 123456789012345678901234567890, "
			"\"arr\": [1, 2.5, true]}");
	assert(jwritefile(path, doc, 0600) == 0);
	assert(stat(path, &st) == 0 && (st.st_mode & 07777) == 0600);
	loaded = jparsefile(path);
	assert(loaded != NULL);
	d1 = jdump(doc);
	d2 = jdump(loaded);
	assert(!strcmp(d1, d2));
	free(d1);
	free(d2);
	jfree(loaded);
	jfree(doc);
	missing = strfmt("%s/nope.json", dir);
	assert(jparsefile(missing) == NULL);
	free(missing);
	bad = strfmt("%s/bad.json", dir);
	assert(writefile(bad, "{bad", 4, 0600) == 0);
	assert(jparsefile(bad) == NULL);
	free(bad);
	free(path);
}

static void
testlarge(void)
{
	struct tbuf b = { NULL, 0, 0 };
	Json *j, *last;
	char *entry;
	int i;

	tadd(&b, "{");
	for (i = 0; i < 5000; i++) {
		if (i)
			tadd(&b, ",");
		entry = strfmt("\"key%d\":{\"id\":%d,"
			       "\"name\":\"mod number %d with a description "
			       "long enough to make the document large\","
			       "\"sha1\":\"0123456789abcdef0123456789abcdef01234567\"}",
			       i, i, i);
		tadd(&b, entry);
		free(entry);
	}
	tadd(&b, "}");
	assert(b.n > 700000);
	j = jparse(b.s);
	assert(j != NULL);
	assert(j->type == JOBJ && jlen(j) == 5000);
	assert(jnum(jpath(j, "key4999"), "id", -1) == 4999);
	last = jpath(j, "key4999");
	assert(last && !strcmp(jstr(last, "sha1"),
			      "0123456789abcdef0123456789abcdef01234567"));
	jfree(j);
	free(b.s);
}

static void
testescape(void)
{
	Json *j;
	char *d;

	j = mustparse("{\"s\": \"line\\nquote\\\"back\\\\\"}");
	d = jdump(j);
	assert(strstr(d, "\"s\": \"line\\nquote\\\"back\\\\\"") != NULL);
	free(d);
	jfree(j);
}

int
main(void)
{
	char dir[] = "tmp/json.XXXXXX";

	assert(mkdirp("tmp") == 0);
	assert(mkdtemp(dir) != NULL);
	testbasics();
	testdepth();
	teststrings();
	testnumbers();
	testbuild();
	testescape();
	testfile(dir);
	testlarge();
	assert(rmrf(dir) == 0);
	return 0;
}
