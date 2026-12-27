/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include "mctui.h"
#include "config.h"

#define LOGIN "https://login.microsoftonline.com/consumers/oauth2/v2.0/"
#define SERVICES "https://api.minecraftservices.com/"

static const char scope[] = "XboxLive.signin offline_access";
static const struct {
	long code;
	const char *msg;
} xerrs[] = {
	{ 2148916233, "this Microsoft account has no Xbox profile, create one at xbox.com" },
	{ 2148916235, "Xbox Live is not available in this country" },
	{ 2148916236, "this account needs adult verification at xbox.com" },
	{ 2148916237, "this account needs adult verification at xbox.com" },
	{ 2148916238, "this is a child account, an adult must add it to a family" },
};

/* never NULL */
Json *
acctload(void)
{
	Json *root = jload(datapath("mctui-accounts.json")), *accts, *a;

	if (!root)
		return jnew(JARR, NULL);
	if (!(accts = jget(root, "accounts")) || accts->type != JARR)
		err("invalid mctui-accounts.json");
	jforeach(a, accts)
		if (a->type != JOBJ)
			err("invalid mctui-accounts.json");
	return accts;
}

static void
save(Json *accts)
{
	Json *root = jnew(JOBJ, NULL);

	jset(root, "accounts", accts);
	jsave(datapath("mctui-accounts.json"), root, 0600);
}

Json *
acctactive(const Json *accts)
{
	Json *a;

	jforeach(a, accts)
		if (jbool(a, "active"))
			break;
	return a;
}

void
acctactivate(Json *accts, const Json *active)
{
	Json *a;
	int found = 0;

	if (active)
		jforeach(a, accts)
			if (a == active) {
				found = 1;
				break;
			}
	if (!found)
		active = accts->child;
	jforeach(a, accts)
		jset(a, "active", jnew(JLIT, a == active ? "true" : "false"));
	save(accts);
}

void
acctremove(Json *accts, const Json *a)
{
	Json **p = &accts->child;

	while (*p && *p != a)
		p = &(*p)->next;
	if (*p)
		*p = a->next;
	acctactivate(accts, acctactive(accts));
}

static int
offline(const Json *a)
{
	return streq(jstr(a, "type"), "offline");
}

/* the account of this type with this uuid, which is added if there is none */
static Json *
put(Json *accts, const char *type, const char *uuid, const char *name)
{
	Json *a;

	jforeach(a, accts)
		if (streq(jstr(a, "type"), type) && streq(jstr(a, "uuid"), uuid))
			break;
	a = a ? a : jadd(accts, jnew(JOBJ, NULL));
	jsets(a, "type", type);
	jsets(a, "uuid", uuid);
	jsets(a, "name", name);
	return a;
}

static void
settoken(Json *a, const char *token, double expires)
{
	jsets(a, "token", token);
	jset(a, "expires", jnew(JLIT, strfmt("%.0f", expires)));
}

void
acctoffline(Json *accts, const char *name)
{
	static const char ok[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
	const char *s = strfmt("OfflinePlayer:%s", name);
	char *uuid = hash("MD5", s, strlen(s));

	if (!*name || strlen(name) > 16 || strspn(name, ok) != strlen(name))
		err("offline name must be 1-16 letters, digits or _");
	uuid[12] = '3'; /* version, then variant */
	uuid[16] = "89ab"[strtol((char[]){ uuid[16], 0 }, NULL, 16) & 3];
	acctactivate(accts, put(accts, "offline", uuid, name));
}

void
acctimport(Json *accts, const char *path)
{
	const Json *j, *ygg, *prof, *root = jload(path);
	Json *a, *had = acctactive(accts), *active = had;
	int found = 0, expired = 0;

	jforeach(j, jget(root, "accounts")) {
		ygg = jget(j, "ygg");
		prof = jget(j, "profile");
		if (!streq(jstr(j, "type"), "MSA") || !jbool(jget(j, "entitlement"), "canPlayMinecraft") ||
		    !jstr(prof, "name") || !ishex(jstr(prof, "id"), 32) || !jstr(ygg, "token"))
			continue;
		if (jnum(ygg, "exp") <= (double)time(NULL)) {
			expired = 1;
			continue;
		}
		a = put(accts, "MSA", jstr(prof, "id"), jstr(prof, "name"));
		settoken(a, jstr(ygg, "token"), jnum(ygg, "exp"));
		if (!active || (!had && jbool(j, "active")))
			active = a;
		found = 1;
	}
	if (!found && expired)
		err("the accounts have expired; start Prism Launcher once to renew them, then import again");
	if (!found)
		err("no usable accounts in %s", path);
	acctactivate(accts, active);
}

static const char *
clientid(void)
{
	const char *id = getenv("MCTUI_CLIENT_ID");

	id = id && *id ? id : msaclientid;
	if (!*id)
		err("no Microsoft client id configured, see README");
	return urlencode(id);
}

/* a login server reply; HTML or anything but JSON is an error with the status */
static const Json *
jsonreply(const char *url, char *s, long code)
{
	if (!*s)
		return jparse("{}");
	s += strspn(s, " \t\r\n");
	if (*s != '{')
		err("%s: HTTP %ld: reply is not JSON", url, code);
	return jparse(s);
}

/* the reply; without st anything but 200 is an error. body is JSON if it starts with {, or a form */
static const Json *
post(const char *url, const char *body, long *st)
{
	const char *hdrs[] = {
		*body == '{' ? "Content-Type: application/json" : "Content-Type: application/x-www-form-urlencoded",
		"Accept: application/json", NULL
	};
	long code;
	char *s = http(url, hdrs, body, &code);

	if (st)
		*st = code;
	else if (code != 200)
		err("%s: HTTP %ld", url, code);
	return jsonreply(url, s, code);
}

/* a member the reply cannot do without */
static const char *
need(const Json *j, const char *key)
{
	const char *s = jstr(j, key);

	if (!s)
		err("no %s in the reply of the login server", key);
	return s;
}

/* the reply with a minecraft token for a microsoft one */
static const Json *
minecraft(const Json *msa)
{
	const Json *j, *xui;
	Json *b, *p;
	const char *uhs;
	long st;
	size_t i;

	b = jnew(JOBJ, NULL);
	p = jset(b, "Properties", jnew(JOBJ, NULL));
	jsets(p, "AuthMethod", "RPS");
	jsets(p, "SiteName", "user.auth.xboxlive.com");
	jsets(p, "RpsTicket", strfmt("d=%s", need(msa, "access_token")));
	jsets(b, "RelyingParty", "http://auth.xboxlive.com");
	jsets(b, "TokenType", "JWT");
	j = post("https://user.auth.xboxlive.com/user/authenticate", jdump(b), NULL);
	xui = jget(jget(j, "DisplayClaims"), "xui");
	uhs = need(xui ? xui->child : NULL, "uhs");
	b = jnew(JOBJ, NULL);
	p = jset(b, "Properties", jnew(JOBJ, NULL));
	jsets(p, "SandboxId", "RETAIL");
	jadd(jset(p, "UserTokens", jnew(JARR, NULL)), jnew(JSTR, need(j, "Token")));
	jsets(b, "RelyingParty", "rp://api.minecraftservices.com/");
	jsets(b, "TokenType", "JWT");
	j = post("https://xsts.auth.xboxlive.com/xsts/authorize", jdump(b), &st);
	for (i = 0; i < LEN(xerrs); i++)
		if ((long)jnum(j, "XErr") == xerrs[i].code)
			err("%s", xerrs[i].msg);
	if (st != 200)
		err("Xbox Live refused this account (HTTP %ld, XErr %.0f)", st, jnum(j, "XErr"));
	b = jnew(JOBJ, NULL);
	jsets(b, "identityToken", strfmt("XBL3.0 x=%s;%s", uhs, need(j, "Token")));
	j = post(SERVICES "authentication/login_with_xbox", jdump(b), &st);
	if (st == 403)
		err("this client id is not approved by Mojang for the Minecraft API, see README");
	if (st != 200)
		err("Minecraft login failed (HTTP %ld)", st);
	need(j, "access_token");
	return j;
}

void
msabegin(Devcode *dc)
{
	const Json *j = post(LOGIN "devicecode", strfmt("client_id=%s&scope=%s", clientid(), urlencode(scope)), NULL);

	dc->usercode = need(j, "user_code");
	dc->devicecode = need(j, "device_code");
	dc->url = need(j, "verification_uri");
	dc->interval = (time_t)MAX(jnum(j, "interval"), 1);
	dc->next = time(NULL) + dc->interval;
	dc->expires = (time_t)(time(NULL) + jnum(j, "expires_in"));
}

static const Json *pollreply;
static long pollst;

static void
polltoken(void *arg)
{
	pollreply = post(LOGIN "token", arg, &pollst);
}

int
msapoll(Devcode *dc, Json *accts)
{
	const Json *msa, *mc, *prof;
	const char *e;
	Json *a;
	char *s;
	long st;

	if (time(NULL) >= dc->expires)
		err("the login code has expired, start again");
	if (time(NULL) < dc->next)
		return 1;
	dc->next = time(NULL) + dc->interval;
	pollst = -1;
	if (try(polltoken, strfmt("grant_type=urn%%3Aietf%%3Aparams%%3Aoauth%%3Agrant-type%%3Adevice_code"
	                          "&client_id=%s&device_code=%s", clientid(), urlencode(dc->devicecode))) < 0) {
		if (pollst >= 0 || !strcmp(errstr, "cancelled"))
			err("%s", errstr);
		dc->interval *= 2;
		dc->next = time(NULL) + dc->interval;
		return 1;
	}
	msa = pollreply;
	st = pollst;
	e = jstr(msa, "error");
	if (streq(e, "slow_down")) {
		dc->interval += 5;
		dc->next = time(NULL) + dc->interval;
	}
	if (streq(e, "slow_down") || streq(e, "authorization_pending"))
		return 1;
	if (st != 200)
		err("Microsoft login failed: %s", e ? e : strfmt("HTTP %ld", st));
	mc = minecraft(msa);
	s = http(SERVICES "minecraft/profile", (const char *[]){
		strfmt("Authorization: Bearer %s", jstr(mc, "access_token")), NULL }, NULL, &st);
	prof = jsonreply(SERVICES "minecraft/profile", s, st);
	if (st == 404)
		err("this Microsoft account does not own Minecraft");
	a = put(accts, "MSA", need(prof, "id"), need(prof, "name"));
	settoken(a, jstr(mc, "access_token"), time(NULL) + jnum(mc, "expires_in"));
	jsets(a, "refresh", jstr(msa, "refresh_token"));
	acctactivate(accts, a);
	return 0;
}

void
acctrefresh(Json *accts, Json *a)
{
	const Json *j;
	long st;

	if (offline(a) || (jstr(a, "token") && jnum(a, "expires") > (double)time(NULL) + 60))
		return;
	if (!jstr(a, "refresh"))
		err("the session of %s has expired, log in again", jstr(a, "name"));
	j = post(LOGIN "token", strfmt("grant_type=refresh_token&client_id=%s&refresh_token=%s&scope=%s",
	                               clientid(), urlencode(jstr(a, "refresh")), urlencode(scope)), &st);
	if (streq(jstr(j, "error"), "invalid_grant"))
		err("the session of %s has expired, log in again", jstr(a, "name"));
	if (st != 200)
		err("Microsoft login failed: HTTP %ld", st);
	jsets(a, "refresh", jstr(j, "refresh_token"));
	save(accts); /* the old one may not work again */
	j = minecraft(j);
	settoken(a, jstr(j, "access_token"), time(NULL) + jnum(j, "expires_in"));
	save(accts);
}
