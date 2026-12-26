/* See LICENSE file for copyright and license details. */
#include "test.h"
const char *__asan_default_options(void) { return "detect_leaks=0:detect_stack_use_after_return=0"; }
int
main(void)
{
	static const char *const bad[] = {
		"", "{", "[", "[1,]", "{\"a\":1,}", "{\"a\" 1}", "{a:1}", "\"abc", "\"\\q\"", "\"\\u12\"",
		"\"\\ud8", "1 2", "[1 2]", "tru", "-", "nul", "\"a\nb\"", "{\"a\":}", "\"\\"
	};
	static const char src[] = "{\n    \"s\": \"q\\\"\\\\\\u0001\",\n    \"n\": 1.50,\n    \"a\": [\n"
		"        true,\n        null,\n        {}\n    ],\n    \"e\": []\n}";
	char deep[1001];
	Json *j, *a;
	size_t i;
	int nbad = 0;

	for (i = 0; i < LEN(bad); i++)
		nbad += FAILS(jparse(bad[i]));
	memset(deep, '[', 1000);
	deep[1000] = 0;
	CHECK(FAILS(jparse(deep)));
	j = jparse(src);
	CHECK(j && !strcmp(jdump(j), src));
	CHECK(jnum(j, "n") == 1.5 && jnum(j, "s") == 0 && !jstr(j, "n") && !jget(NULL, "x"));
	j = jparse(" {\"a\":{\"b\":\"\\u00e9\\ud83d\\ude00\\ud800\\/\\t\"},\"t\":true,\"e\":\"\"} ");
	a = jget(j, "a");
	CHECK(a && streq(jstr(a, "b"), "\xc3\xa9\xf0\x9f\x98\x80\xef\xbf\xbd/\t") && !jget(a, "c"));
	CHECK(jbool(j, "t") && !jbool(j, "a") && !jbool(j, "missing") && !jstr(j, "e"));
	jset(j, "t", jnew(JLIT, "1766000000"));
	jset(j, "a", NULL);
	jset(j, "e", NULL);
	jset(j, "nope", NULL);
	jadd(jset(j, "l", jnew(JARR, NULL)), jnew(JSTR, ""));
	jadd(jget(j, "l"), jnew(JLIT, "true"));
	CHECK(!strcmp(jdump(j), "{\n    \"t\": 1766000000,\n    \"l\": [\n        \"\",\n        true\n    ]\n}"));
	CHECK(nbad == (int)LEN(bad));
	return 0;
}
