/* See LICENSE file for copyright and license details. */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "util.h"
#include "json.h"
#include "net.h"
#include "auth.h"
#include "config.h"

static const char *deviceurl = "https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode";
static const char *tokenurl = "https://login.microsoftonline.com/consumers/oauth2/v2.0/token";
static const char *xblurl = "https://user.auth.xboxlive.com/user/authenticate";
static const char *xstsurl = "https://xsts.auth.xboxlive.com/xsts/authorize";
static const char *mcloginurl = "https://api.minecraftservices.com/authentication/login_with_xbox";
static const char *mcprofileurl = "https://api.minecraftservices.com/minecraft/profile";
static const char *scope = "XboxLive.signin offline_access";
static const char *jsonctype = "Content-Type: application/json";
static const char *formctype = "Content-Type: application/x-www-form-urlencoded";

static const struct {
	double code;
	const char *msg;
} xerrs[] = {
	{ 2148916233, "this Microsoft account has no Xbox profile, create one at xbox.com" },
	{ 2148916235, "Xbox Live is not available in this country" },
	{ 2148916236, "this account needs adult verification at xbox.com" },
	{ 2148916237, "this account needs adult verification at xbox.com" },
	{ 2148916238, "this is a child account, an adult must add it to a family" },
};

static const char *
getclientid(void)
{
	const char *id = getenv("MCTUI_CLIENT_ID");

	if (!id || !*id)
		id = msaclientid && *msaclientid ? msaclientid : NULL;
	if (!id)
		seterr("no Microsoft client id configured, see README");
	return id;
}

static char *
formfield(char *body, const char *key, const char *val)
{
	char *enc = urlencode(val), *s;

	s = strfmt("%s%s%s=%s", body ? body : "", body ? "&" : "", key, enc);
	free(enc);
	free(body);
	return s;
}

static Json *
postreq(const char *url, const char *ctype, char *body, long *status, const char *what)
{
	const char *hdrs[] = { ctype, "Accept: application/json", NULL };
	char *resp;
	Json *j;

	resp = httppost(url, hdrs, body, status);
	free(body);
	if (!resp)
		return NULL;
	j = jparse(resp);
	free(resp);
	if (!j && *status == 200)
		seterr("invalid response from %s", what);
	else if (*status != 200)
		seterr("%s: HTTP %ld", what, *status);
	return j;
}

static Json *
postjson(const char *url, Json *req, long *status, const char *what)
{
	char *body = jdump(req);

	jfree(req);
	return postreq(url, jsonctype, body, status, what);
}

static int
authminecraft(const char *msatoken, char **mctoken, long *expires)
{
	long status = 0;
	double exp;
	char *ticket, *identity;
	char *xbl = NULL, *uhs = NULL, *xsts = NULL;
	Json *req, *props, *toks, *j = NULL, *first;
	size_t i;
	int r = -1;

	req = jnew(JOBJ);
	props = jnew(JOBJ);
	jset(props, "AuthMethod", jnewstr("RPS"));
	jset(props, "SiteName", jnewstr("user.auth.xboxlive.com"));
	ticket = strfmt("d=%s", msatoken);
	jset(props, "RpsTicket", jnewstr(ticket));
	free(ticket);
	jset(req, "Properties", props);
	jset(req, "RelyingParty", jnewstr("http://auth.xboxlive.com"));
	jset(req, "TokenType", jnewstr("JWT"));
	j = postjson(xblurl, req, &status, "Xbox Live");
	if (!j || status != 200)
		goto out;
	first = jpath(j, "DisplayClaims.xui");
	first = first ? first->child : NULL;
	if (!jstr(j, "Token") || !*jstr(j, "Token") || !jstr(first, "uhs") || !*jstr(first, "uhs")) {
		seterr("invalid response from Xbox Live");
		goto out;
	}
	xbl = xstrdup(jstr(j, "Token"));
	uhs = xstrdup(jstr(first, "uhs"));
	jfree(j);
	j = NULL;
	req = jnew(JOBJ);
	props = jnew(JOBJ);
	toks = jnew(JARR);
	jadd(toks, jnewstr(xbl));
	jset(props, "SandboxId", jnewstr("RETAIL"));
	jset(props, "UserTokens", toks);
	jset(req, "Properties", props);
	jset(req, "RelyingParty", jnewstr("rp://api.minecraftservices.com/"));
	jset(req, "TokenType", jnewstr("JWT"));
	j = postjson(xstsurl, req, &status, "Xbox Live");
	if (!j)
		goto out;
	if (status == 401) {
		seterr("Xbox Live refused this account (XErr %.0f)", jnum(j, "XErr", 0));
		for (i = 0; i < LEN(xerrs); i++)
			if (jnum(j, "XErr", 0) == xerrs[i].code)
				seterr("%s", xerrs[i].msg);
		goto out;
	}
	if (status != 200 || !jstr(j, "Token") || !*jstr(j, "Token")) {
		if (status == 200)
			seterr("invalid response from Xbox Live");
		goto out;
	}
	xsts = xstrdup(jstr(j, "Token"));
	jfree(j);
	j = NULL;
	req = jnew(JOBJ);
	identity = strfmt("XBL3.0 x=%s;%s", uhs, xsts);
	jset(req, "identityToken", jnewstr(identity));
	free(identity);
	j = postjson(mcloginurl, req, &status, "Minecraft API");
	if (!j)
		goto out;
	exp = jnum(j, "expires_in", 0);
	if (status != 200 || !jstr(j, "access_token") ||
	    !*jstr(j, "access_token") || exp <= 0 || exp > 1e12) {
		if (status == 403)
			seterr("this client id is not approved by Mojang for "
			    "the Minecraft API, see README");
		else if (status == 200)
			seterr("invalid response from Minecraft API");
		goto out;
	}
	*mctoken = xstrdup(jstr(j, "access_token"));
	*expires = time(NULL) + (long)exp;
	r = 0;
out:
	jfree(j);
	free(xbl);
	free(uhs);
	free(xsts);
	return r;
}

static char *
normuuid(const char *s)
{
	char *u;
	int i, h;

	if (!s || strlen(s) != 32)
		return NULL;
	u = xcalloc(33, 1);
	for (i = 0; i < 32; i++) {
		h = hexval((unsigned char)s[i]);
		if (h < 0) {
			free(u);
			return NULL;
		}
		u[i] = "0123456789abcdef"[h];
	}
	return u;
}

static Account *
acctfind(Accounts *as, int type, const char *uuid)
{
	size_t i;

	for (i = 0; i < as->n; i++)
		if (as->v[i].type == type && !strcmp(as->v[i].uuid, uuid))
			return &as->v[i];
	return NULL;
}

static Account *
acctadd(Accounts *as)
{
	as->v = xrealloc(as->v, (as->n + 1) * sizeof *as->v);
	memset(&as->v[as->n], 0, sizeof *as->v);
	return &as->v[as->n++];
}

static Account *
acctput(Accounts *as, int type, const char *uuid, const char *name)
{
	Account *a = acctfind(as, type, uuid);

	if (!a) {
		a = acctadd(as);
		a->type = type;
		a->uuid = xstrdup(uuid);
	}
	free(a->name);
	a->name = xstrdup(name);
	return a;
}

static void
acctfreeone(Account *a)
{
	free(a->name);
	free(a->uuid);
	free(a->token);
	free(a->refresh);
}

static void
acctfixactive(Accounts *as)
{
	Account *a = acctactive(as);

	acctactivate(as, a ? (size_t)(a - as->v) : 0);
}

int
acctload(Accounts *as)
{
	char *path, *nu;
	Json *root, *arr, *j;
	Account *a;
	const char *type, *name, *uuid, *tok, *ref;
	double dexp;
	int t;

	path = datapath("mctui-accounts.json");
	if (!exists(path)) {
		free(path);
		return 0;
	}
	root = jparsefile(path);
	free(path);
	if (!root)
		return -1;
	arr = jget(root, "accounts");
	if (!arr || arr->type != JARR)
		goto invalid;
	jforeach(j, arr) {
		type = jstr(j, "type");
		name = jstr(j, "name");
		uuid = jstr(j, "uuid");
		if (!type || !name || !*name || !uuid)
			goto invalid;
		t = !strcmp(type, "MSA") ? AMSA : !strcmp(type, "offline") ? AOFFLINE : -1;
		if (t < 0)
			goto invalid;
		nu = normuuid(uuid);
		if (!nu)
			goto invalid;
		if (acctfind(as, t, nu)) {
			free(nu);
			continue;
		}
		tok = jstr(j, "token");
		ref = jstr(j, "refresh");
		dexp = jnum(j, "expires", 0);
		a = acctadd(as);
		*a = (Account){
			t, xstrdup(name), nu, tok && *tok ? xstrdup(tok) : NULL,
			dexp >= 0 && dexp < 1e15 ? (long)dexp : 0, ref && *ref ? xstrdup(ref) : NULL,
			jbool(j, "active", 0) != 0
		};
	}
	acctfixactive(as);
	jfree(root);
	return 0;
invalid:
	seterr("invalid accounts file");
	jfree(root);
	acctsfree(as);
	return -1;
}

int
acctsave(const Accounts *as)
{
	char *path;
	Json *root = jnew(JOBJ), *arr = jnew(JARR), *o;
	const Account *a;
	size_t i;
	int r;

	jset(root, "accounts", arr);
	for (i = 0; i < as->n; i++) {
		a = &as->v[i];
		o = jnew(JOBJ);
		jset(o, "type", jnewstr(a->type == AMSA ? "MSA" : "offline"));
		jset(o, "name", jnewstr(a->name ? a->name : ""));
		jset(o, "uuid", jnewstr(a->uuid ? a->uuid : ""));
		if (a->token)
			jset(o, "token", jnewstr(a->token));
		jset(o, "expires", jnewnum((double)a->expires));
		if (a->refresh)
			jset(o, "refresh", jnewstr(a->refresh));
		jset(o, "active", jnewbool(a->active));
		jadd(arr, o);
	}
	path = datapath("mctui-accounts.json");
	r = jwritefile(path, root, 0600);
	free(path);
	jfree(root);
	return r;
}

void
acctsfree(Accounts *as)
{
	size_t i;

	for (i = 0; i < as->n; i++)
		acctfreeone(&as->v[i]);
	free(as->v);
	memset(as, 0, sizeof *as);
}

Account *
acctactive(Accounts *as)
{
	size_t i;

	for (i = 0; i < as->n; i++)
		if (as->v[i].active)
			return &as->v[i];
	return NULL;
}

void
acctactivate(Accounts *as, size_t i)
{
	size_t j;

	for (j = 0; j < as->n; j++)
		as->v[j].active = j == i;
}

void
acctremove(Accounts *as, size_t i)
{
	if (i >= as->n)
		return;
	acctfreeone(&as->v[i]);
	as->n--;
	if (i < as->n)
		memmove(&as->v[i], &as->v[i + 1], (as->n - i) * sizeof *as->v);
	acctfixactive(as);
}

int
acctoffline(Accounts *as, const char *name)
{
	static const char allowed[] =
	    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
	unsigned char md[16];
	size_t i;
	char *uuid;
	Account *a;

	if (!name || !*name || strlen(name) > 16 || strspn(name, allowed) != strlen(name))
		return seterr("offline name must be 1-16 letters, digits or _");
	for (i = 0; i < as->n && as->v[i].type != AMSA; i++)
		;
	if (i == as->n)
		return seterr("offline mode requires a Microsoft account, add one first");
	uuid = strfmt("OfflinePlayer:%s", name);
	md5buf(uuid, strlen(uuid), md);
	free(uuid);
	md[6] = (md[6] & 0x0f) | 0x30;
	md[8] = (md[8] & 0x3f) | 0x80;
	uuid = xcalloc(33, 1);
	for (i = 0; i < 16; i++)
		snprintf(uuid + 2 * i, 3, "%02x", md[i]);
	a = acctput(as, AOFFLINE, uuid, name);
	free(uuid);
	free(a->token);
	free(a->refresh);
	a->token = a->refresh = NULL;
	a->expires = 0;
	acctactivate(as, (size_t)(a - as->v));
	return 0;
}

int
acctimport(Accounts *as, const char *path)
{
	Json *root, *arr, *j, *prof, *ygg;
	const char *type, *name, *tok;
	char *uuid, *prismactive = NULL;
	double exp;
	Account *a;
	int imported = 0, expired = 0;
	long now = time(NULL);

	root = jparsefile(path);
	if (!root)
		return -1;
	arr = jget(root, "accounts");
	if (jnum(root, "formatVersion", 0) != 3 || !arr || arr->type != JARR) {
		seterr("invalid Prism Launcher accounts file");
		jfree(root);
		return -1;
	}
	jforeach(j, arr) {
		type = jstr(j, "type");
		if (!type || strcmp(type, "MSA"))
			continue;
		if (!jbool(jget(j, "entitlement"), "canPlayMinecraft", 0))
			continue;
		prof = jget(j, "profile");
		ygg = jget(j, "ygg");
		name = jstr(prof, "name");
		tok = jstr(ygg, "token");
		exp = jnum(ygg, "exp", 0);
		if (!name || !*name || !(exp > 0) || exp >= 1e15)
			continue;
		if (!(exp > (double)now)) {
			expired++;
			continue;
		}
		if (!tok || !*tok)
			continue;
		uuid = normuuid(jstr(prof, "id"));
		if (!uuid)
			continue;
		a = acctput(as, AMSA, uuid, name);
		free(uuid);
		free(a->token);
		a->token = xstrdup(tok);
		a->expires = (long)exp;
		if (jbool(j, "active", 0) && !prismactive)
			prismactive = xstrdup(a->uuid);
		imported++;
	}
	if (!imported) {
		if (expired)
			seterr("all Prism Launcher accounts have expired; open "
			    "Prism Launcher once to renew them, then import again");
		else
			seterr("no importable accounts found in Prism Launcher "
			    "accounts file");
		free(prismactive);
		jfree(root);
		return -1;
	}
	a = acctactive(as);
	if (!a && prismactive)
		a = acctfind(as, AMSA, prismactive);
	acctactivate(as, a ? (size_t)(a - as->v) : 0);
	free(prismactive);
	jfree(root);
	return 0;
}

int
msabegin(Devcode *dc)
{
	const char *cid;
	long status = 0;
	double iv, ei;
	char *body;
	Json *j;

	memset(dc, 0, sizeof *dc);
	cid = getclientid();
	if (!cid)
		return -1;
	body = formfield(NULL, "client_id", cid);
	body = formfield(body, "scope", scope);
	j = postreq(deviceurl, formctype, body, &status, "Microsoft device code");
	if (!j)
		return -1;
	iv = jnum(j, "interval", 0);
	ei = jnum(j, "expires_in", 0);
	if (status != 200 || !jstr(j, "user_code") || !*jstr(j, "user_code") ||
	    !jstr(j, "device_code") || !*jstr(j, "device_code") ||
	    !jstr(j, "verification_uri") || !*jstr(j, "verification_uri") ||
	    iv <= 0 || iv > 86400 || ei <= 0 || ei > 604800) {
		if (status == 200)
			seterr("invalid device code response from Microsoft");
		jfree(j);
		return -1;
	}
	dc->usercode = xstrdup(jstr(j, "user_code"));
	dc->url = xstrdup(jstr(j, "verification_uri"));
	dc->devicecode = xstrdup(jstr(j, "device_code"));
	dc->interval = (int)iv;
	dc->expires = time(NULL) + (long)ei;
	jfree(j);
	return 0;
}

void
devcodefree(Devcode *dc)
{
	free(dc->usercode);
	free(dc->url);
	free(dc->devicecode);
	memset(dc, 0, sizeof *dc);
}

int
msapoll(Devcode *dc, Accounts *as)
{
	const char *cid, *err, *pname;
	const char *hdrs[3];
	long status = 0, expires = 0;
	char *body, *resp = NULL, *mc = NULL, *auth, *uuid = NULL, *rtok = NULL;
	Json *j;
	Account *a;
	int r = -1;

	cid = getclientid();
	if (!cid)
		return -1;
	if (!dc->devicecode || time(NULL) >= dc->expires)
		return seterr("Microsoft device code expired, start login again");
	body = formfield(NULL, "grant_type", "urn:ietf:params:oauth:grant-type:device_code");
	body = formfield(body, "client_id", cid);
	body = formfield(body, "device_code", dc->devicecode);
	j = postreq(tokenurl, formctype, body, &status, "Microsoft login");
	if (!j)
		return -1;
	if (status != 200) {
		err = jstr(j, "error");
		if (err && !strcmp(err, "authorization_pending"))
			r = 1;
		else if (err && !strcmp(err, "slow_down")) {
			dc->interval += 5;
			r = 1;
		} else if (err && !strcmp(err, "expired_token"))
			seterr("Microsoft login code expired, start login again");
		jfree(j);
		return r < 0 ? -1 : 1;
	}
	if (!jstr(j, "access_token") || !*jstr(j, "access_token")) {
		seterr("invalid login response from Microsoft");
		jfree(j);
		return -1;
	}
	if ((err = jstr(j, "refresh_token")) && *err)
		rtok = xstrdup(err);
	if (authminecraft(jstr(j, "access_token"), &mc, &expires) < 0) {
		jfree(j);
		goto bad;
	}
	jfree(j);
	auth = strfmt("Authorization: Bearer %s", mc);
	hdrs[0] = auth;
	hdrs[1] = "Accept: application/json";
	hdrs[2] = NULL;
	resp = httpget(mcprofileurl, hdrs, &status);
	free(auth);
	if (!resp)
		goto bad;
	if (status != 200) {
		seterr(status == 404 ? "this Microsoft account does not own Minecraft (no profile)" :
		    "could not fetch Minecraft profile (HTTP %ld)", status);
		goto bad;
	}
	j = jparse(resp);
	free(resp);
	resp = NULL;
	pname = jstr(j, "name");
	uuid = normuuid(jstr(j, "id"));
	if (!j || !uuid || !pname || !*pname) {
		seterr("invalid profile response from the Minecraft API");
		jfree(j);
		goto bad;
	}
	a = acctput(as, AMSA, uuid, pname);
	free(a->token);
	a->token = mc;
	mc = NULL;
	a->expires = expires;
	if (rtok) {
		free(a->refresh);
		a->refresh = rtok;
		rtok = NULL;
	}
	acctactivate(as, (size_t)(a - as->v));
	jfree(j);
	free(uuid);
	return 0;
bad:
	free(resp);
	free(mc);
	free(uuid);
	free(rtok);
	return -1;
}

int
acctrefresh(Account *a)
{
	const char *cid, *err, *rt;
	long status = 0, expires = 0;
	char *body, *mc = NULL;
	Json *j;

	if (a->type == AOFFLINE)
		return 0;
	if (a->token && *a->token && a->expires > time(NULL) + 60)
		return 0;
	if (!a->refresh || !*a->refresh)
		return seterr("session of %s expired, log in again", a->name);
	cid = getclientid();
	if (!cid)
		return -1;
	body = formfield(NULL, "grant_type", "refresh_token");
	body = formfield(body, "client_id", cid);
	body = formfield(body, "refresh_token", a->refresh);
	body = formfield(body, "scope", scope);
	j = postreq(tokenurl, formctype, body, &status, "Microsoft token refresh");
	if (!j)
		return -1;
	if (status != 200) {
		err = jstr(j, "error");
		if (err && !strcmp(err, "invalid_grant"))
			seterr("session of %s expired, log in again", a->name);
		jfree(j);
		return -1;
	}
	if (!jstr(j, "access_token") || !*jstr(j, "access_token")) {
		seterr("invalid token response from Microsoft");
		jfree(j);
		return -1;
	}
	rt = jstr(j, "refresh_token");
	if (rt && *rt) {
		free(a->refresh);
		a->refresh = xstrdup(rt);
	}
	if (authminecraft(jstr(j, "access_token"), &mc, &expires) < 0) {
		jfree(j);
		return -1;
	}
	free(a->token);
	a->token = mc;
	a->expires = expires;
	jfree(j);
	return 0;
}
