/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <sys/stat.h>
#include <time.h>
static Json *find(const Json *as, const char *t, const char *u)
{
	Json *a;
	jforeach(a, as) if (streq(jstr(a, "type"), t) && streq(jstr(a, "uuid"), u)) return a;
	return NULL;
}
static int cnt(const Json *as, const char *key)
{
	Json *a;
	int n = 0;
	jforeach(a, as) n += key ? jbool(a, key) : 1;
	return n;
}
static Json *nth(const Json *as, size_t i)
{
	Json *a;
	jforeach(a, as) if (!i--) return a;
	return NULL;
}
static Json *g_as, *g_exp;
static const char *g_path, *g_name;
static void fail_offline(void) { acctoffline(g_as, g_name); }
static void fail_import(void) { acctimport(g_as, g_path); }
static void fail_refresh(void) { acctrefresh(g_as, g_exp); }
int main(void)
{
	static const char *id1 = "11111111111111111111111111111111", *id2 = "22222222222222222222222222222222";
	static const char *id3 = "33333333333333333333333333333333", *id4 = "44444444444444444444444444444444";
	static const char *id5 = "55555555555555555555555555555555", *suuid = "5627dd98e6be3c21b8a8e92344183641";
	static const char *badnames[] = { "", "abcdefghijklmnopq", "bad-name", "bad name",
		"bad.name", "bad/name", NULL };
	char tmpl[] = "tmp/auth-XXXXXX";
	char *dir, *prism, *store, *fixture;
	Json *as, *loaded, *corr, *a1, *a4, *offacc, *u, *orig, *got, *offacct, *expacct, *valacct;
	struct stat st;
	volatile size_t i;
	size_t n;
	long now;
	int k;
	mkdir("tmp", 0755);
	CHECK(isdir("tmp"));
	dir = tempdir(tmpl);
	CHECK(dir);
	setenv("HOME", dir, 1); setenv("XDG_DATA_HOME", dir, 1); setenv("MCTUI_DIR", dir, 1);
	initdirs(dir);
	prism = strfmt("%s/prism-accounts.json", dir);
	store = datapath("mctui-accounts.json");
	as = acctload();
	CHECK(cnt(as, NULL) == 0 && !acctactive(as));
	g_as = as; g_name = "Steve"; errstr[0] = '\0';
	acctoffline(as, "Steve"); /* needs no other account */
	CHECK(cnt(as, NULL) == 1 && acctactive(as) == find(as, "offline", suuid));
	acctremove(as, acctactive(as));
	CHECK(cnt(as, NULL) == 0 && !acctactive(as));
	now = (long)time(NULL);
	fixture = strfmt(
		"{\"formatVersion\":3,\"accounts\":[{\"type\":\"MSA\",\"active\":true,"
		"\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"FakePlayerOne\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-1\",\"exp\":%ld,\"iat\":%ld},"
		"\"msa\":{\"refresh_token\":\"fake-prism-refresh-1\"}},"
		"{\"type\":\"MSA\",\"active\":false,\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"ExpiredPlayer\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-2\",\"exp\":%ld,\"iat\":%ld}},"
		"{\"type\":\"MSA\",\"active\":false,\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":false},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"NoPlayPlayer\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-3\",\"exp\":%ld,\"iat\":%ld}},"
		"{\"type\":\"MSA\",\"active\":false,\"entitlement\":{\"ownsMinecraft\":false,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"GamePassPlayer\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-4\",\"exp\":%ld,\"iat\":%ld}},"
		"{\"type\":\"offline\",\"active\":false,\"profile\":{\"id\":\"%s\",\"name\":\"OfflineFromPrism\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-5\",\"exp\":%ld,\"iat\":%ld}}]}",
		id1, now + 3600, now, id2, now - 3600, now - 7200,
		id3, now + 3600, now, id4, now + 3600, now, id5, now + 3600, now);
	writefile(prism, fixture, strlen(fixture), 0600);
	acctimport(as, prism);
	a1 = find(as, "MSA", id1); a4 = find(as, "MSA", id4);
	CHECK(cnt(as, NULL) == 2 && a1 && a4);
	CHECK(!find(as, "MSA", id2) && !find(as, "MSA", id3) && !find(as, "offline", id5));
	CHECK(streq(jstr(a1, "name"), "FakePlayerOne") && streq(jstr(a1, "token"), "fake-ygg-token-1"));
	CHECK(jnum(a1, "expires") == now + 3600 && !jstr(a1, "refresh") && jbool(a1, "active"));
	CHECK(streq(jstr(a4, "name"), "GamePassPlayer") && streq(jstr(a4, "token"), "fake-ygg-token-4"));
	CHECK(jnum(a4, "expires") == now + 3600 && !jstr(a4, "refresh") && !jbool(a4, "active"));
	CHECK(cnt(as, "active") == 1 && acctactive(as) == a1);
	jsets(a1, "name", "OldName"); jsets(a1, "token", "old-token");
	jset(a1, "expires", jnew(JLIT, strfmt("%ld", now - 10)));
	jsets(a1, "refresh", "fake-our-refresh-1");
	acctimport(as, prism);
	a1 = find(as, "MSA", id1);
	CHECK(cnt(as, NULL) == 2 && streq(jstr(a1, "name"), "FakePlayerOne"));
	CHECK(streq(jstr(a1, "token"), "fake-ygg-token-1") && jnum(a1, "expires") == now + 3600);
	CHECK(streq(jstr(a1, "refresh"), "fake-our-refresh-1"));
	CHECK(cnt(as, "active") == 1 && acctactive(as) == a1);
	a4 = find(as, "MSA", id4); acctactivate(as, a4); acctimport(as, prism);
	CHECK(cnt(as, NULL) == 2 && cnt(as, "active") == 1 && acctactive(as) == find(as, "MSA", id4));
	fixture = strfmt(
		"{\"formatVersion\":3,\"accounts\":[{\"type\":\"MSA\",\"active\":true,"
		"\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"ExpiredOnly\"},"
		"\"ygg\":{\"token\":\"fake-expired-token\",\"exp\":%ld,\"iat\":%ld}}]}",
		id1, now - 3600, now - 7200);
	writefile(prism, fixture, strlen(fixture), 0600); g_as = as; g_path = prism; errstr[0] = '\0';
	TRY(fail_import()); CHECK(failed && strstr(errstr, "Prism") && strstr(errstr, "renew"));
	CHECK(cnt(as, NULL) == 2);
	fixture = "{\"formatVersion\":2,\"accounts\":[]}";
	writefile(prism, fixture, strlen(fixture), 0600); errstr[0] = '\0';
	TRY(fail_import()); CHECK(failed && errstr[0] && cnt(as, NULL) == 2);
	g_as = as; n = cnt(as, NULL);
	for (i = 0; badnames[i]; i++) {
		g_name = badnames[i]; errstr[0] = '\0';
		TRY(fail_offline()); CHECK(failed && errstr[0] && (size_t)cnt(as, NULL) == n);
	}
	acctoffline(as, "Steve");
	offacc = find(as, "offline", suuid);
	CHECK((size_t)cnt(as, NULL) == n + 1 && offacc && streq(jstr(offacc, "name"), "Steve"));
	CHECK(!jstr(offacc, "token") && !jstr(offacc, "refresh") && jnum(offacc, "expires") == 0);
	CHECK(jbool(offacc, "active") && cnt(as, "active") == 1 && acctactive(as) == offacc);
	acctactivate(as, as->child); acctoffline(as, "Steve");
	CHECK((size_t)cnt(as, NULL) == n + 1 && cnt(as, "active") == 1);
	CHECK(acctactive(as) == find(as, "offline", suuid));
	acctoffline(as, "abcdefghijklmnop");
	offacc = find(as, "offline", "9dc76558520f356086b0b5c7c500848b");
	CHECK(offacc && streq(jstr(offacc, "name"), "abcdefghijklmnop"));
	CHECK(acctactive(as) == offacc && cnt(as, "active") == 1);
	acctoffline(as, "A_b9");
	CHECK(streq(jstr(acctactive(as), "type"), "offline") && streq(jstr(acctactive(as), "name"), "A_b9"));
	CHECK(cnt(as, "active") == 1);
	acctoffline(as, "A");
	CHECK(streq(jstr(acctactive(as), "type"), "offline") && streq(jstr(acctactive(as), "name"), "A"));
	CHECK(cnt(as, "active") == 1);
	acctactivate(as, find(as, "MSA", id1));
	CHECK(stat(store, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0600 && st.st_size > 0);
	loaded = acctload();
	CHECK(cnt(loaded, NULL) == cnt(as, NULL));
	jforeach(orig, as) {
		got = find(loaded, jstr(orig, "type"), jstr(orig, "uuid"));
		CHECK(got && streq(jstr(got, "name"), jstr(orig, "name")));
		CHECK(jnum(got, "expires") == jnum(orig, "expires"));
		CHECK((!jstr(got, "token")) == (!jstr(orig, "token")));
		if (jstr(orig, "token"))
			CHECK(streq(jstr(got, "token"), jstr(orig, "token")));
		CHECK((!jstr(got, "refresh")) == (!jstr(orig, "refresh")));
		if (jstr(orig, "refresh"))
			CHECK(streq(jstr(got, "refresh"), jstr(orig, "refresh")));
		CHECK(jbool(got, "active") == jbool(orig, "active"));
	}
	CHECK(cnt(loaded, "active") == 1 && acctactive(loaded) == find(loaded, "MSA", id1));
	CHECK(streq(jstr(find(loaded, "MSA", id1), "refresh"), "fake-our-refresh-1"));
	acctactivate(loaded, NULL);
	CHECK(cnt(loaded, "active") == 1 && acctactive(loaded) == loaded->child);
	acctactivate(loaded, as->child);
	CHECK(cnt(loaded, "active") == 1 && acctactive(loaded) == loaded->child);
	u = nth(loaded, 1); acctactivate(loaded, u); k = cnt(loaded, NULL);
	acctremove(loaded, as->child);
	CHECK(cnt(loaded, NULL) == k && cnt(loaded, "active") == 1 && acctactive(loaded) == u);
	acctremove(loaded, u);
	CHECK(cnt(loaded, NULL) == k - 1 && cnt(loaded, "active") == 1 && acctactive(loaded));
	u = nth(loaded, 0); acctactivate(loaded, u); acctremove(loaded, nth(loaded, 1));
	CHECK(cnt(loaded, "active") == 1 && acctactive(loaded) == u);
	while (cnt(loaded, NULL)) {
		acctremove(loaded, loaded->child);
		CHECK(cnt(loaded, "active") == (cnt(loaded, NULL) ? 1 : 0));
	}
	CHECK(!acctactive(loaded));
	acctactivate(loaded, NULL); corr = acctload();
	CHECK(cnt(corr, NULL) == 0 && !acctactive(corr));
	writefile(store, "{\"accounts\":{}}", strlen("{\"accounts\":{}}"), 0600); errstr[0] = '\0';
	TRY(acctload()); CHECK(failed && errstr[0]);
	writefile(store, "{\"accounts\":[[],\"x\"]}", strlen("{\"accounts\":[[],\"x\"]}"), 0600);
	errstr[0] = '\0';
	TRY(acctload()); CHECK(failed && errstr[0]);
	writefile(store, "not json", 8, 0600); errstr[0] = '\0';
	TRY(acctload()); CHECK(failed && errstr[0]);
	offacct = jparse(strfmt("{\"type\":\"offline\",\"name\":\"Offline\",\"uuid\":\"%s\","
		"\"active\":true}", id1));
	acctrefresh(corr, offacct);
	now = (long)time(NULL);
	expacct = jparse(strfmt("{\"type\":\"MSA\",\"name\":\"Expired\",\"uuid\":\"%s\","
		"\"token\":\"SECRET-MC-TOKEN\",\"expires\":%ld,\"active\":true}", id1, now + 10));
	errstr[0] = '\0'; g_as = corr; g_exp = expacct;
	TRY(fail_refresh()); CHECK(failed);
	CHECK(strstr(errstr, "Expired") && strstr(errstr, "expired, log in again"));
	CHECK(!strstr(errstr, "SECRET-MC-TOKEN") && streq(jstr(expacct, "token"), "SECRET-MC-TOKEN"));
	valacct = jparse(strfmt("{\"type\":\"MSA\",\"name\":\"Valid\",\"uuid\":\"%s\","
		"\"token\":\"valid-token\",\"expires\":%ld,\"refresh\":\"valid-refresh\","
		"\"active\":true}", id1, now + 3600));
	acctrefresh(corr, valacct);
	CHECK(streq(jstr(valacct, "token"), "valid-token"));
	CHECK(streq(jstr(valacct, "refresh"), "valid-refresh"));
	{
		Devcode dc = { .devicecode = "bad-device-code", .interval = 5,
			.next = 0, .expires = time(NULL) + 3600 };

		setenv("MCTUI_CLIENT_ID", "test", 1);
		setenv("https_proxy", "http://127.0.0.1:1", 1);
		setenv("HTTPS_PROXY", "http://127.0.0.1:1", 1);
		unsetenv("no_proxy"); unsetenv("NO_PROXY");
		now = (long)time(NULL);
		CHECK(msapoll(&dc, corr) == 1);
		CHECK(dc.interval == 10 && dc.next > now);
		unsetenv("MCTUI_CLIENT_ID");
		unsetenv("https_proxy"); unsetenv("HTTPS_PROXY");
	}
	rmrf(dir);
	CHECK(!exists(dir));
	return 0;
}
