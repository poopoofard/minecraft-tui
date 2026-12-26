/* See LICENSE file for copyright and license details. */
/* Accounts in datadir/mctui-accounts.json, mode 0600. (Not Prism's accounts.json, which is never written.) */
enum { AMSA, AOFFLINE };

typedef struct {
	int type;
	char *name;
	char *uuid;      /* 32 hex digits, no dashes */
	char *token;     /* minecraft access token or NULL */
	long expires;    /* unix time of token */
	char *refresh;   /* msa refresh token or NULL (imported) */
	int active;
} Account;

typedef struct {
	Account *v;
	size_t n;
} Accounts;

int acctload(Accounts *as); /* missing file = empty list */
int acctsave(const Accounts *as);
void acctsfree(Accounts *as);
Account *acctactive(Accounts *as); /* or NULL */
void acctactivate(Accounts *as, size_t i);
void acctremove(Accounts *as, size_t i);
/* offline profile, uuid = md5 of "OfflinePlayer:<name>" (version 3). Like Prism Launcher this is
 * refused until the list holds an AMSA account, i.e. one that proved game ownership. */
int acctoffline(Accounts *as, const char *name);
/* read-only import of accounts whose minecraft token has not expired from Prism's accounts.json (path) */
int acctimport(Accounts *as, const char *path);

/* Microsoft device code flow, needs msaclientid (config.h or $MCTUI_CLIENT_ID) */
typedef struct {
	char *usercode, *url, *devicecode;
	int interval;     /* seconds between polls */
	long expires;     /* unix time */
} Devcode;
int msabegin(Devcode *dc);
int msapoll(Devcode *dc, Accounts *as); /* 1 = pending, 0 = account added/updated and active, -1 = failed */
void devcodefree(Devcode *dc);
/* make sure a->token is usable, refreshing if needed; caller saves */
int acctrefresh(Account *a);
