/* See LICENSE file for copyright and license details. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "util.h"
#include "auth.h"

static Account *
find(Accounts *as, int type, const char *uuid)
{
	size_t i;

	for (i = 0; i < as->n; i++)
		if (as->v[i].type == type && !strcmp(as->v[i].uuid, uuid))
			return &as->v[i];
	return NULL;
}

static int
count(Accounts *as, int type, const char *uuid)
{
	size_t i;
	int n = 0;

	for (i = 0; i < as->n; i++)
		if (as->v[i].type == type && !strcmp(as->v[i].uuid, uuid))
			n++;
	return n;
}

static int
countactive(const Accounts *as)
{
	size_t i;
	int n = 0;

	for (i = 0; i < as->n; i++)
		if (as->v[i].active)
			n++;
	return n;
}

int
main(void)
{
	static const char *id1 = "11111111111111111111111111111111";
	static const char *id2 = "22222222222222222222222222222222";
	static const char *id3 = "33333333333333333333333333333333";
	static const char *id4 = "44444444444444444444444444444444";
	static const char *id5 = "55555555555555555555555555555555";
	static const char *id6 = "66666666666666666666666666666666";
	static const char *suuid = "5627dd98e6be3c21b8a8e92344183641";
	static const char *badnames[] = {
		"", "abcdefghijklmnopq", "bad-name", "bad name",
		"bad.name", "bad/name", NULL
	};
	const char *badfmt = "{\"formatVersion\":2,\"accounts\":[]}";
	char tmpl[] = "tmp/auth-XXXXXX";
	char *dir, *prism, *store, *fixture;
	Accounts as = {0}, empty = {0}, loaded = {0}, corr = {0};
	Account *a1, *a4, *got, *offacc;
	Account offacct, expacct, valacct;
	struct stat st;
	size_t i, n;
	long now;

	if (mkdir("tmp", 0755) < 0)
		assert(isdir("tmp"));
	dir = mkdtemp(tmpl);
	assert(dir);
	assert(initdirs(dir) == 0);
	prism = strfmt("%s/prism-accounts.json", dir);
	store = datapath("mctui-accounts.json");

	/* missing store is an empty list */
	assert(acctload(&as) == 0);
	assert(as.n == 0 && as.v == NULL);
	assert(acctactive(&as) == NULL);

	/* offline accounts need an owned Microsoft account first */
	errstr[0] = '\0';
	assert(acctoffline(&as, "Steve") == -1);
	assert(errstr[0] != '\0');
	assert(as.n == 0);

	now = (long)time(NULL);
	fixture = strfmt(
		"{\"formatVersion\":3,\"accounts\":["
		"{\"type\":\"MSA\",\"active\":true,"
		"\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"FakePlayerOne\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-1\",\"exp\":%ld,\"iat\":%ld},"
		"\"msa\":{\"refresh_token\":\"fake-prism-refresh-1\"}},"
		"{\"type\":\"MSA\",\"active\":false,"
		"\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"ExpiredPlayer\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-2\",\"exp\":%ld,\"iat\":%ld}},"
		"{\"type\":\"MSA\",\"active\":false,"
		"\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":false},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"NoPlayPlayer\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-3\",\"exp\":%ld,\"iat\":%ld}},"
		"{\"type\":\"MSA\",\"active\":false,"
		"\"entitlement\":{\"ownsMinecraft\":false,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"GamePassPlayer\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-4\",\"exp\":%ld,\"iat\":%ld}},"
		"{\"type\":\"offline\",\"active\":false,"
		"\"profile\":{\"id\":\"%s\",\"name\":\"OfflineFromPrism\"},"
		"\"ygg\":{\"token\":\"fake-ygg-token-5\",\"exp\":%ld,\"iat\":%ld}}"
		"]}",
		id1, now + 3600, now,
		id2, now - 3600, now - 7200,
		id3, now + 3600, now,
		id4, now + 3600, now,
		id5, now + 3600, now);
	assert(writefile(prism, fixture, strlen(fixture), 0600) == 0);
	free(fixture);

	assert(acctimport(&as, prism) == 0);
	assert(as.n == 2);
	a1 = find(&as, AMSA, id1);
	a4 = find(&as, AMSA, id4);
	assert(a1 && a4);
	assert(!find(&as, AMSA, id2));
	assert(!find(&as, AMSA, id3));
	assert(!find(&as, AOFFLINE, id5));
	assert(!strcmp(a1->name, "FakePlayerOne"));
	assert(!strcmp(a1->token, "fake-ygg-token-1"));
	assert(a1->expires == now + 3600);
	assert(a1->refresh == NULL);
	assert(a1->active);
	assert(!strcmp(a4->name, "GamePassPlayer"));
	assert(!strcmp(a4->token, "fake-ygg-token-4"));
	assert(a4->expires == now + 3600);
	assert(a4->refresh == NULL);
	assert(!a4->active);
	assert(countactive(&as) == 1);
	assert(acctactive(&as) == a1);

	/* reimport updates fields, keeps our refresh token, never duplicates */
	free(a1->name);
	a1->name = xstrdup("OldName");
	free(a1->token);
	a1->token = xstrdup("old-token");
	a1->expires = now - 10;
	free(a1->refresh);
	a1->refresh = xstrdup("fake-our-refresh-1");
	assert(acctimport(&as, prism) == 0);
	assert(as.n == 2);
	a1 = find(&as, AMSA, id1);
	assert(a1);
	assert(!strcmp(a1->name, "FakePlayerOne"));
	assert(!strcmp(a1->token, "fake-ygg-token-1"));
	assert(a1->expires == now + 3600);
	assert(a1->refresh && !strcmp(a1->refresh, "fake-our-refresh-1"));
	assert(countactive(&as) == 1);
	assert(acctactive(&as) == a1);

	/* existing active account is kept */
	a4 = find(&as, AMSA, id4);
	acctactivate(&as, (size_t)(a4 - as.v));
	assert(acctimport(&as, prism) == 0);
	assert(as.n == 2);
	assert(countactive(&as) == 1);
	assert(acctactive(&as) == find(&as, AMSA, id4));

	/* all expired is an error telling the user to open Prism once */
	fixture = strfmt(
		"{\"formatVersion\":3,\"accounts\":["
		"{\"type\":\"MSA\",\"active\":true,"
		"\"entitlement\":{\"ownsMinecraft\":true,\"canPlayMinecraft\":true},"
		"\"profile\":{\"id\":\"%s\",\"name\":\"ExpiredOnly\"},"
		"\"ygg\":{\"token\":\"fake-expired-token\",\"exp\":%ld,\"iat\":%ld}}"
		"]}", id6, now - 3600, now - 7200);
	assert(writefile(prism, fixture, strlen(fixture), 0600) == 0);
	free(fixture);
	errstr[0] = '\0';
	assert(acctimport(&as, prism) == -1);
	assert(strstr(errstr, "open Prism") != NULL);
	assert(strstr(errstr, "renew") != NULL);
	assert(as.n == 2);

	/* unsupported Prism format version */
	assert(writefile(prism, badfmt, strlen(badfmt), 0600) == 0);
	assert(acctimport(&as, prism) == -1);
	assert(as.n == 2);

	/* offline name validation */
	assert(acctoffline(&as, NULL) == -1);
	n = as.n;
	for (i = 0; badnames[i]; i++) {
		errstr[0] = '\0';
		assert(acctoffline(&as, badnames[i]) == -1);
		assert(errstr[0] != '\0');
		assert(as.n == n);
	}
	assert(acctoffline(&as, "Steve") == 0);
	assert(as.n == n + 1);
	offacc = find(&as, AOFFLINE, suuid);
	assert(offacc);
	assert(!strcmp(offacc->name, "Steve"));
	assert(offacc->token == NULL && offacc->refresh == NULL);
	assert(offacc->expires == 0);
	assert(offacc->active);
	assert(countactive(&as) == 1);
	assert(acctactive(&as) == offacc);

	/* adding the same offline name again does not duplicate and activates it */
	acctactivate(&as, 0);
	assert(acctoffline(&as, "Steve") == 0);
	assert(as.n == n + 1);
	assert(count(&as, AOFFLINE, suuid) == 1);
	assert(countactive(&as) == 1);
	assert(acctactive(&as) == find(&as, AOFFLINE, suuid));

	/* re-adding an offline account clears stale token fields */
	offacc = acctactive(&as);
	free(offacc->token);
	offacc->token = xstrdup("stale");
	free(offacc->refresh);
	offacc->refresh = xstrdup("stale-refresh");
	offacc->expires = 12345;
	assert(acctoffline(&as, "Steve") == 0);
	offacc = find(&as, AOFFLINE, suuid);
	assert(offacc && offacc->token == NULL && offacc->refresh == NULL);
	assert(offacc->expires == 0 && !strcmp(offacc->name, "Steve"));

	/* 16 and 1 character names, underscore and digits are allowed */
	assert(acctoffline(&as, "abcdefghijklmnop") == 0);
	offacc = find(&as, AOFFLINE, "9dc76558520f356086b0b5c7c500848b");
	assert(offacc && !strcmp(offacc->name, "abcdefghijklmnop"));
	assert(acctactive(&as) == offacc);
	assert(countactive(&as) == 1);
	assert(acctoffline(&as, "A_b9") == 0);
	offacc = acctactive(&as);
	assert(offacc && offacc->type == AOFFLINE);
	assert(!strcmp(offacc->name, "A_b9"));
	assert(countactive(&as) == 1);
	assert(acctoffline(&as, "A") == 0);
	offacc = acctactive(&as);
	assert(offacc && offacc->type == AOFFLINE);
	assert(!strcmp(offacc->name, "A"));
	assert(countactive(&as) == 1);

	/* save and load roundtrip, private file mode */
	acctactivate(&as, (size_t)(find(&as, AMSA, id1) - as.v));
	assert(acctsave(&as) == 0);
	assert(stat(store, &st) == 0);
	assert(S_ISREG(st.st_mode));
	assert((st.st_mode & 0777) == 0600);
	assert(st.st_size > 0);
	assert(acctload(&loaded) == 0);
	assert(loaded.n == as.n);
	for (i = 0; i < as.n; i++) {
		Account *orig = &as.v[i];

		got = find(&loaded, orig->type, orig->uuid);
		assert(got);
		assert(!strcmp(got->name, orig->name));
		assert(got->expires == orig->expires);
		assert((got->token == NULL) == (orig->token == NULL));
		if (orig->token)
			assert(!strcmp(got->token, orig->token));
		assert((got->refresh == NULL) == (orig->refresh == NULL));
		if (orig->refresh)
			assert(!strcmp(got->refresh, orig->refresh));
		assert(got->active == orig->active);
	}
	assert(countactive(&loaded) == 1);
	assert(acctactive(&loaded) == find(&loaded, AMSA, id1));
	got = find(&loaded, AMSA, id1);
	assert(got && got->refresh && !strcmp(got->refresh, "fake-our-refresh-1"));

	/* remove: active account falls back, removing the last leaves none */
	acctactivate(&loaded, 1);
	assert(countactive(&loaded) == 1);
	assert(acctactive(&loaded) == &loaded.v[1]);
	n = loaded.n;
	acctremove(&loaded, 1);
	assert(loaded.n == n - 1);
	assert(countactive(&loaded) == 1);
	assert(acctactive(&loaded) != NULL);
	acctactivate(&loaded, 0);
	acctremove(&loaded, 1);
	assert(countactive(&loaded) == 1);
	assert(acctactive(&loaded) == &loaded.v[0]);
	while (loaded.n) {
		acctremove(&loaded, 0);
		assert(countactive(&loaded) == (loaded.n ? 1 : 0));
	}
	assert(acctactive(&loaded) == NULL);
	assert(acctsave(&loaded) == 0);
	assert(acctload(&corr) == 0);
	assert(corr.n == 0 && acctactive(&corr) == NULL);
	acctsfree(&loaded);
	acctsfree(&corr);

	/* corrupt accounts file fails cleanly */
	assert(writefile(store, "not json", 8, 0600) == 0);
	errstr[0] = '\0';
	assert(acctload(&corr) == -1);
	assert(errstr[0] != '\0');
	assert(corr.n == 0 && corr.v == NULL);
	acctsfree(&corr);

	/* expiry logic never touches the network here */
	memset(&offacct, 0, sizeof offacct);
	offacct.type = AOFFLINE;
	offacct.name = xstrdup("Offline");
	offacct.uuid = xstrdup(id1);
	offacct.active = 1;
	assert(acctrefresh(&offacct) == 0);
	free(offacct.name);
	free(offacct.uuid);

	now = (long)time(NULL);
	memset(&expacct, 0, sizeof expacct);
	expacct.type = AMSA;
	expacct.name = xstrdup("Expired");
	expacct.uuid = xstrdup(id1);
	expacct.token = xstrdup("SECRET-MC-TOKEN");
	expacct.expires = now + 10;
	expacct.active = 1;
	errstr[0] = '\0';
	assert(acctrefresh(&expacct) == -1);
	assert(!strcmp(errstr, "session of Expired expired, log in again"));
	assert(strstr(errstr, "SECRET-MC-TOKEN") == NULL);
	assert(!strcmp(expacct.token, "SECRET-MC-TOKEN"));
	free(expacct.name);
	free(expacct.uuid);
	free(expacct.token);

	memset(&valacct, 0, sizeof valacct);
	valacct.type = AMSA;
	valacct.name = xstrdup("Valid");
	valacct.uuid = xstrdup(id1);
	valacct.token = xstrdup("valid-token");
	valacct.expires = now + 3600;
	valacct.refresh = xstrdup("valid-refresh");
	valacct.active = 1;
	assert(acctrefresh(&valacct) == 0);
	assert(!strcmp(valacct.token, "valid-token"));
	assert(!strcmp(valacct.refresh, "valid-refresh"));
	free(valacct.name);
	free(valacct.uuid);
	free(valacct.token);
	free(valacct.refresh);

	acctsfree(&as);
	acctsfree(&empty);
	free(prism);
	free(store);
	assert(rmrf(dir) == 0);
	free(datadir);
	datadir = NULL;
	return 0;
}
