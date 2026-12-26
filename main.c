/* See LICENSE file for copyright and license details. */
#include <curses.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "util.h"
#include "net.h"
#include "inst.h"
#include "content.h"
#include "meta.h"
#include "java.h"
#include "auth.h"
#include "launch.h"
#include "modrinth.h"
#include "ui.h"
#define UICONFIG
#include "config.h"

enum {
	SNAME, SGROUP, SMCVER, SLOADER, SJAVA, SMINMEM, SMAXMEM, SJVMARGS,
	SWIDTH, SHEIGHT, SJOIN, SPRE, SWRAPPER, SPOST, SNOTES, SETN
};

enum { SK_NAME, SK_GROUP, SK_MC, SK_LOAD, SK_JAVA, SK_STR, SK_INT, SK_NOTES };

enum {
	RK_INST, RK_CONT, RK_SET, RK_ACCT, RK_JAVA, RK_HIT, RK_MVER, RK_MC,
	RK_LV, RK_DEV
};

struct Setting {
	const char *label, *key, *flag;
	int kind, def;
};

static const struct Setting settings[SETN] = {
	{ "Name", NULL, NULL, SK_NAME, 0 },
	{ "Group", NULL, NULL, SK_GROUP, 0 },
	{ "Minecraft version", NULL, NULL, SK_MC, 0 },
	{ "Loader", NULL, NULL, SK_LOAD, 0 },
	{ "Java path", "JavaPath", "OverrideJavaLocation", SK_JAVA, 0 },
	{ "Min memory", "MinMemAlloc", "OverrideMemory", SK_INT, 0 },
	{ "Max memory", "MaxMemAlloc", "OverrideMemory", SK_INT, 0 },
	{ "JVM arguments", "JvmArgs", "OverrideJavaArgs", SK_STR, 0 },
	{ "Window width", "MinecraftWinWidth", "OverrideWindow", SK_INT, 854 },
	{ "Window height", "MinecraftWinHeight", "OverrideWindow", SK_INT, 480 },
	{ "Join server", "JoinServerOnLaunchAddress", "JoinServerOnLaunch",
	  SK_STR, 0 },
	{ "Pre-launch command", "PreLaunchCommand", "OverrideCommands",
	  SK_STR, 0 },
	{ "Wrapper command", "WrapperCommand", "OverrideCommands", SK_STR, 0 },
	{ "Post-exit command", "PostExitCommand", "OverrideCommands",
	  SK_STR, 0 },
	{ "Notes", "notes", NULL, SK_NOTES, 0 },
};

static int
setdefault(size_t i)
{
	return i == SMINMEM ? minmem : i == SMAXMEM ? maxmem : settings[i].def;
}

typedef struct {
	int key;
	void (*fn)(int);
	const char *help;
} Key;

typedef struct {
	int inst;
	const char *hdr;
} Row;

static Insts ilist;
static Row *rows;
static size_t nrows, selrow;
static unsigned char *runflags;
static int back, dirty, curtab, rowkind;
static List *cl;
static char titlebuf[512];
static Inst cur;
static Contents cont;
static Accounts accts;
static Javas javas;
static Devcode dev;
static time_t devnext;
static Mvers mvs;
static const Inst *minst;
static int mkind, mok;
static Vers pvs;
static size_t *pidx, pn;
static int mcall;
static char *versres;

struct Browse {
	Hits hs;
	char *q;
	char helpbuf[512];
	const char *title, *type, *mcver, *loader;
	const Inst *inst;
	int kind, installed;
};
static struct Browse br;

static void screeninstance(const char *id);
static void devlogin(int k);
static void screenaccounts(int k);
static void screenjava(int k);
static int pickmver(const Inst *inst, int kind, const char *project);
static int browse(const char *type, const char *title, int kind,
		  const Inst *inst);
static char *pickvers(const Loader *ld, const char *mcver);

static const char *
clean(const char *s)
{
	static char b[4][512];
	static int i;
	char *p;
	int k;

	p = b[i = (i + 1) & 3];
	for (k = 0; s && s[k] && k < 511; k++)
		p[k] = (unsigned char)s[k] < 32 || s[k] == 127 ? ' ' : s[k];
	p[k] = 0;
	return p;
}

static const char *
kname(int k)
{
	static char b[16];

	switch (k) {
	case '\n':
		return "Enter";
	case '\t':
		return "Tab";
	case KEY_BTAB:
		return "Shift-Tab";
	case KEY_RIGHT:
		return "Right";
	case 27:
		return "Esc";
	case ' ':
		return "Space";
	case -1:
		return "1-6";
	}
	if (k > 32 && k < 127) {
		b[0] = k;
		b[1] = 0;
		return b;
	}
	snprintf(b, sizeof b, "%d", k);
	return b;
}

static void
showhelp(const Key *t, size_t n)
{
	char *s = NULL, *v;
	size_t i;

	for (i = 0; i <= n; i++)
		if (i == n || t[i].help) {
			v = strfmt("%s%s%-10s %s", s ? s : "",
				   s ? "\n" : "", i < n ? kname(t[i].key) : "?",
				   i < n ? t[i].help : "show this help");
			free(s);
			s = v;
		}
	v = strfmt("%s%s%-10s %s", s ? s : "", s ? "\n" : "",
		   rowkind == RK_INST ? "q" : "h/q/Esc",
		   rowkind == RK_INST ? "quit" : "back");
	uitext("Help", v);
	free(v);
	free(s);
}

static void
runscreen(List *l, int rk, const Key *keys, size_t n,
	  void (*tick)(void), void (*after)(void))
{
	List *prev = cl;
	size_t i;
	int k, oldrk = rowkind;

	back = 0;
	cl = l;
	rowkind = rk;
	while (!back) {
		if ((k = uilist(l)) == ERR) {
			if (tick)
				tick();
			continue;
		}
		if (k == '?') {
			showhelp(keys, n);
			continue;
		}
		if (rk == RK_INST ? k == 'q' : k == 'h' || k == 'q' || k == 27) {
			back = 1;
			continue;
		}
		if (k == KEY_ENTER || k == '\r')
			k = '\n';
		selrow = l->cur;
		for (i = 0; i < n; i++)
			if (keys[i].key == k && keys[i].fn) {
				keys[i].fn(k);
				break;
			}
		if (after && !back)
			after();
	}
	cl = prev;
	rowkind = oldrk;
	back = 0;
}

static char *
expandpath(const char *p)
{
	const char *h = getenv("HOME");

	if (p[0] == '~' && (p[1] == '/' || !p[1]) && h && *h)
		return strfmt("%s%s", h, p + 1);
	return xstrdup(p);
}

static char *
ask(const char *label, const char *init)
{
	char *l = strfmt("%s: ", label), *s = uiprompt(l, init);

	free(l);
	return s;
}

static int
askint(const char *label, const char *init, int lo, int hi, int *out)
{
	char *s, *e;
	long v;
	int bad;

	if (!(s = ask(label, init)))
		return -1;
	errno = 0;
	v = strtol(s, &e, 10);
	bad = errno || e == s || *e || v < lo || v > hi;
	free(s);
	if (bad) {
		uimsg(ColBad, "invalid number");
		return -1;
	}
	*out = (int)v;
	return 0;
}

static void
openpath(const char *path)
{
	pid_t p;
	int fd;

	if ((p = fork()) < 0)
		return;
	if (p > 0) {
		while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
			;
		return;
	}
	if ((p = fork()) != 0)
		_exit(p < 0);
	setsid();
	if ((fd = open("/dev/null", O_RDWR)) >= 0) {
		dup2(fd, 0);
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2)
			close(fd);
	}
	execlp(opener, opener, path, NULL);
	_exit(127);
}

static int
runwait(const char *cmd, const char *arg)
{
	Strv sv = { 0 };
	pid_t p;
	int st;

	strvsplit(&sv, cmd);
	if (!sv.n)
		strvpush(&sv, xstrdup(cmd));
	strvpush(&sv, xstrdup(arg));
	if ((p = fork()) == 0) {
		execvp(sv.v[0], sv.v);
		_exit(127);
	}
	if (p < 0) {
		strvfree(&sv);
		return seterr("fork: %s", strerror(errno));
	}
	while (waitpid(p, &st, 0) < 0 && errno == EINTR)
		;
	strvfree(&sv);
	return !WIFEXITED(st) || WEXITSTATUS(st) ? seterr("editor failed") : 0;
}

static int
fgprogress(const char *what, long done, long total)
{
	if (isatty(2)) {
		fprintf(stderr, "\r%s: %ld", what ? what : "", done);
		if (total > 0)
			fprintf(stderr, "/%ld", total);
		fprintf(stderr, "\033[K");
	}
	return 0;
}

static void
instsclear(void)
{
	instsfree(&ilist);
	free(rows);
	rows = NULL;
	free(runflags);
	runflags = NULL;
	nrows = 0;
}

static void
instsload(void)
{
	const char *pg = NULL, *g;
	size_t i, nr = 0;
	int any = 0;

	instsclear();
	if (instlist(&ilist) < 0) {
		uimsg(ColBad, "%s", errstr);
		return;
	}
	runflags = xcalloc(ilist.n ? ilist.n : 1, 1);
	rows = xcalloc(ilist.n * 2 + 1, sizeof(Row));
	for (i = 0; i < ilist.n; i++) {
		runflags[i] = launchpid(&ilist.v[i]) > 0;
		any |= ilist.v[i].group && *ilist.v[i].group;
	}
	for (i = 0; i < ilist.n; i++) {
		g = ilist.v[i].group && *ilist.v[i].group ? ilist.v[i].group : NULL;
		if (i == 0 || (g && pg ? strcmp(g, pg) : g != pg)) {
			if (g || any) {
				rows[nr].inst = -1;
				rows[nr].hdr = g ? g : "Ungrouped";
				nr++;
			}
			pg = g;
		}
		rows[nr].inst = (int)i;
		nr++;
	}
	nrows = nr;
}

static size_t
selrowfor(const char *keep, size_t old)
{
	size_t i, want = ilist.n ? MIN(old, ilist.n - 1) : 0, first = 0;

	if (!nrows)
		return 0;
	for (i = 0; i < nrows; i++) {
		if (rows[i].inst < 0)
			continue;
		if (keep && !strcmp(ilist.v[rows[i].inst].id, keep))
			return i;
		if (!first && (size_t)rows[i].inst == want)
			first = i + 1;
	}
	if (first)
		return first - 1;
	for (i = 0; i < nrows; i++)
		if (rows[i].inst >= 0)
			return i;
	return 0;
}

static void
row(const List *l, size_t i, char *buf, size_t len, int *col, int *sel)
{
	char tm[32], when[32] = "", comp[256], dflt[64], *v = NULL;
	const char *val = "", *ln;
	const struct Setting *s;
	const Loader *ld;
	Inst *in;
	Content *c;
	Hit *h;
	int un = 0;

	*col = ColNorm;
	*sel = 1;
	switch (rowkind) {
	case RK_INST:
		if (rows[i].inst < 0) {
			snprintf(buf, len, "%s", clean(rows[i].hdr));
			*col = ColTitle;
			*sel = 0;
			return;
		}
		in = &ilist.v[rows[i].inst];
		ld = in->loader ? loaderbyuid(in->loader) : NULL;
		ln = ld ? ld->name : in->loader && *in->loader ? in->loader
							       : "Vanilla";
		if (in->played >= 3600)
			snprintf(tm, sizeof tm, "%ldh %ldm",
				 in->played / 3600, (in->played % 3600) / 60);
		else
			snprintf(tm, sizeof tm, "%ldm",
				 in->played < 0 ? 0 : in->played / 60);
		snprintf(buf, len, "%s\t%s %s %s%s", clean(in->name),
			 clean(in->mcver ? in->mcver : "?"), clean(ln), tm,
			 runflags[rows[i].inst] ? " running" : "");
		if (runflags[rows[i].inst])
			*col = ColGood;
		return;
	case RK_CONT:
		c = &cont.v[i];
		if (curtab >= CWORLD && c->mtime)
			strftime(when, sizeof when, "%Y-%m-%d %H:%M",
				 localtime(&(time_t){ c->mtime }));
		snprintf(buf, len, "%s%s\t%s",
			 clean(c->name ? c->name : c->file),
			 c->enabled ? "" : " (disabled)",
			 curtab >= CWORLD ? when : clean(c->version ? c->version : ""));
		if (!c->enabled)
			*col = ColDim;
		return;
	case RK_SET:
		s = &settings[i];
		if (s->kind == SK_NAME)
			val = clean(cur.name);
		else if (s->kind == SK_GROUP && cur.group && *cur.group)
			val = clean(cur.group);
		else if (s->kind == SK_MC)
			val = clean(cur.mcver ? cur.mcver : "?");
		else if (s->kind == SK_LOAD && cur.loader) {
			ld = loaderbyuid(cur.loader);
			snprintf(comp, sizeof comp, "%s%s%s",
				 clean(ld ? ld->name : cur.loader),
				 cur.loaderver ? " " : "", clean(cur.loaderver));
			val = comp;
		} else if (s->kind == SK_LOAD)
			val = "Vanilla";
		else if (s->kind == SK_GROUP) {
			val = "default (Ungrouped)";
			un = 1;
		} else {
			v = instget(&cur, s->key);
			if (v && *v)
				val = clean(v);
			else {
				if (s->kind == SK_INT)
					snprintf(dflt, sizeof dflt,
						 "default (%d)", setdefault(i));
				else
					snprintf(dflt, sizeof dflt,
						 "default (%s)", s->kind == SK_JAVA ? "automatic" : "");
				val = dflt;
				un = 1;
			}
		}
		snprintf(buf, len, "%s\t%s", s->label, val);
		free(v);
		if (un)
			*col = ColDim;
		return;
	case RK_ACCT:
		snprintf(buf, len, "%s%s\t%s",
			 accts.v[i].active ? "* " : "  ", clean(accts.v[i].name),
			 accts.v[i].type == AMSA ? "Microsoft" : "Offline");
		return;
	case RK_JAVA:
		snprintf(buf, len, "%s\t%s", clean(javas.v[i].path),
			 clean(javas.v[i].version));
		return;
	case RK_HIT:
		h = &br.hs.v[i];
		if (i == l->cur) {
			snprintf(br.helpbuf, sizeof br.helpbuf, "%s",
				 clean(h->desc));
			((List *)l)->help = *br.helpbuf ? br.helpbuf : "? help";
		}
		snprintf(buf, len, "%s\t%ld", clean(h->title), h->downloads);
		return;
	case RK_MVER:
		snprintf(buf, len, "%s\t%s %s %s",
			 clean(mvs.v[i].name ? mvs.v[i].name : mvs.v[i].number),
			 clean(mvs.v[i].number), clean(mvs.v[i].type),
			 clean(mvs.v[i].date));
		return;
	case RK_MC:
		snprintf(buf, len, "%s\t%s %s",
			 clean(pvs.v[pidx[i]].version), clean(pvs.v[pidx[i]].type),
			 clean(pvs.v[pidx[i]].date));
		return;
	case RK_LV:
		snprintf(buf, len, "%s\t%s%s", clean(pvs.v[i].version),
			 pvs.v[i].recommended ? "recommended " : "",
			 clean(pvs.v[i].date));
		return;
	case RK_DEV:
		snprintf(buf, len, "%s\t%s", i == 0 ? "URL" : "Code",
			 clean(i == 0 ? dev.url : dev.usercode));
		return;
	}
}

static void
listinit(List *l, const char *title, size_t n)
{
	l->title = title;
	l->row = row;
	l->n = n;
	l->help = "? help";
}

static void
contreload(int kind)
{
	contentsfree(&cont);
	if (contentlist(&cont, &cur, kind) < 0)
		uimsg(ColBad, "%s", errstr);
}

static void
reloadcont(List *l)
{
	char *keep = l->cur < cont.n && cont.v[l->cur].name ? xstrdup(cont.v[l->cur].name) : NULL;
	size_t i;

	contreload(curtab);
	l->n = cont.n;
	if (keep) {
		for (i = 0; i < cont.n; i++)
			if (cont.v[i].name &&
			    !strcmp(cont.v[i].name, keep)) {
				l->cur = i;
				break;
			}
		free(keep);
	}
	if (l->n && l->cur >= l->n)
		l->cur = l->n - 1;
}

static void
javareload(void)
{
	javasfree(&javas);
	if (javalist(&javas) < 0)
		uimsg(ColBad, "%s", errstr);
}

static void
updtitle(void)
{
	static const char *const tabs[6] = {
		"Mods", "Resource packs", "Shaders", "Worlds", "Screenshots",
		"Settings"
	};
	size_t o;
	int i;

	o = (size_t)snprintf(titlebuf, sizeof titlebuf, "%s -",
			     clean(cur.name));
	for (i = 0; i < 6 && o < sizeof titlebuf; i++)
		o += (size_t)snprintf(titlebuf + o, sizeof titlebuf - o,
				      curtab == i ? " [%s]" : " %s", tabs[i]);
}

static size_t
setpartner(size_t i)
{
	if (i == SMINMEM)
		return SMAXMEM;
	if (i == SMAXMEM)
		return SMINMEM;
	if (i == SWIDTH)
		return SHEIGHT;
	if (i == SHEIGHT)
		return SWIDTH;
	return i;
}

static int
setcfg(const char *key, const char *val)
{
	if (instset(&cur, key, val) < 0) {
		uimsg(ColBad, "%s", errstr);
		return -1;
	}
	return 0;
}

static void
markdirty(int r)
{
	if (r < 0)
		uimsg(ColBad, "%s", errstr);
	else
		dirty = 1;
}

static void
synccmds(void)
{
	char *a = instget(&cur, "PreLaunchCommand");
	char *b = instget(&cur, "WrapperCommand");
	char *c = instget(&cur, "PostExitCommand");

	setcfg("OverrideCommands", a || b || c ? "true" : NULL);
	free(a);
	free(b);
	free(c);
}

static void
setkey(const char *k, const char *v, const char *flag)
{
	if (setcfg(k, v) < 0 ||
	    (flag && setcfg(flag, v ? "true" : NULL) < 0))
		return;
	dirty = 1;
	if (flag && !strcmp(flag, "OverrideCommands"))
		synccmds();
}

static void
syncpair(size_t i)
{
	const struct Setting *s = &settings[i], *o = &settings[setpartner(i)];
	char *a = instget(&cur, s->key), *b = instget(&cur, o->key), buf[32];
	int ha = a && *a, hb = b && *b;

	free(a);
	free(b);
	if (!ha && !hb) {
		setcfg(s->flag, NULL);
		return;
	}
	if (!ha) {
		snprintf(buf, sizeof buf, "%d", setdefault(i));
		setcfg(s->key, buf);
	}
	if (!hb) {
		snprintf(buf, sizeof buf, "%d", setdefault(setpartner(i)));
		setcfg(o->key, buf);
	}
	setcfg(s->flag, "true");
}

static void
editnotes(void)
{
	const char *ed = getenv("EDITOR");
	char *path = datapath("notes-XXXXXX");
	char *old, *txt;
	size_t len;
	int fd, r;

	if (!ed || !*ed)
		ed = editor;
	if ((fd = mkstemp(path)) < 0) {
		uimsg(ColBad, "mkstemp: %s", strerror(errno));
		free(path);
		return;
	}
	old = instget(&cur, "notes");
	r = old ? dprintf(fd, "%s", old) : 0;
	free(old);
	close(fd);
	if (r < 0) {
		uimsg(ColBad, "%s", strerror(errno));
		goto out;
	}
	uisuspend();
	r = runwait(ed, path);
	uiresume();
	if (r < 0 || !(txt = readfile(path, &len)))
		uimsg(ColBad, "%s", errstr);
	else {
		while (len && (txt[len - 1] == '\n' || txt[len - 1] == '\r'))
			txt[--len] = 0;
		if (setcfg("notes", *txt ? txt : NULL) == 0)
			dirty = 1;
		free(txt);
	}
out:
	unlink(path);
	free(path);
}

static const char *
loaderslug(const char *uid)
{
	const Loader *l = loaderbyuid(uid);

	return l ? l->slug : NULL;
}

static int
pickloader(int curi)
{
	const char *items[8];
	size_t i;

	items[0] = "Vanilla";
	for (i = 0; loaders[i].uid; i++)
		items[i + 1] = loaders[i].name;
	return uimenu("Loader", (const char *const *)items, i + 1,
		      (size_t)curi);
}

static char *
runtime_dir(const char *path)
{
	char *base = datapath("java"), *realp = realpath(path, NULL), *realb;
	char *r = NULL;
	size_t n, m;

	realb = realpath(base, NULL);
	free(base);
	if (!realb || !realp)
		goto out;
	n = strlen(realb);
	if (strncmp(realp, realb, n) || realp[n] != '/')
		goto out;
	m = strcspn(realp + n + 1, "/");
	if (m)
		r = strndup(realp, n + 1 + m);
out:
	free(realb);
	free(realp);
	return r;
}

static void
editjava(void)
{
	Javas js = { 0 };
	Strv items = { 0 };
	char *cv = instget(&cur, "JavaPath"), *s;
	size_t i;
	int sel, k;

	javalist(&js);
	strvpush(&items, xstrdup("Automatic"));
	sel = cv && *cv ? (int)js.n + 1 : 0;
	for (i = 0; i < js.n; i++) {
		strvpush(&items, strfmt("%s\t%s", js.v[i].path,
					js.v[i].version));
		if (cv && *cv && !strcmp(cv, js.v[i].path))
			sel = (int)i + 1;
	}
	strvpush(&items, xstrdup("Custom path..."));
	k = uimenu("Java path", (const char *const *)items.v, items.n,
		   (size_t)sel);
	if (k == 0)
		setkey("JavaPath", NULL, "OverrideJavaLocation");
	else if (k > 0 && (size_t)k <= js.n)
		setkey("JavaPath", js.v[k - 1].path, "OverrideJavaLocation");
	else if (k > 0 &&
		 (s = ask("Java path", cv))) {
		setkey("JavaPath", *s ? s : NULL, "OverrideJavaLocation");
		free(s);
	}
	strvfree(&items);
	free(cv);
	javasfree(&js);
}

static void
setver(const char *mc, const Loader *ld)
{
	char *lv = NULL;

	if (ld && !(lv = pickvers(ld, mc)))
		return;
	markdirty(instsetversion(&cur, mc, ld ? ld->uid : NULL, lv));
	free(lv);
}

static void
editsetting(void)
{
	const struct Setting *s = &settings[selrow];
	const Loader *ld;
	char *str, *mc, *curv, buf[32];
	int n, li, r;
	size_t i;

	switch (s->kind) {
	case SK_NAME:
	case SK_GROUP:
		str = ask(s->label,
			       s->kind == SK_NAME ? cur.name : cur.group);
		if (str && s->kind == SK_NAME) {
			if (*str)
				markdirty(instrename(&cur, str));
			free(str);
		} else if (str) {
			markdirty(instsetgroup(&cur, *str ? str : NULL));
			free(str);
		}
		break;
	case SK_MC:
		if ((mc = pickvers(NULL, NULL))) {
			ld = cur.loader ? loaderbyuid(cur.loader) : NULL;
			setver(mc, ld);
			free(mc);
		}
		break;
	case SK_LOAD:
		for (li = 0, i = 0; loaders[i].uid; i++)
			if (cur.loader && !strcmp(loaders[i].uid, cur.loader))
				li = (int)i + 1;
		if ((li = pickloader(li)) < 0)
			break;
		if (!cur.mcver)
			uimsg(ColBad, "no minecraft version set");
		else
			setver(cur.mcver, li ? &loaders[li - 1] : NULL);
		break;
	case SK_JAVA:
		editjava();
		break;
	case SK_INT:
	case SK_STR:
		curv = instget(&cur, s->key);
		if (s->kind == SK_STR) {
			str = ask(s->label, curv);
			if (str) {
				setkey(s->key, *str ? str : NULL, s->flag);
				free(str);
			}
		} else if (askint(s->label,
				  curv && *curv ? clean(curv) : NULL, 1,
				  selrow == SWIDTH || selrow == SHEIGHT ? 32768 : 1048576,
				  &r) == 0) {
			snprintf(buf, sizeof buf, "%d", r);
			if (setcfg(s->key, buf) == 0) {
				syncpair(selrow);
				dirty = 1;
			}
		}
		free(curv);
		break;
	case SK_NOTES:
		editnotes();
		break;
	}
}

static void
resetsetting(void)
{
	const struct Setting *s = &settings[selrow];
	char *o;

	switch (s->kind) {
	case SK_GROUP:
		markdirty(instsetgroup(&cur, NULL));
		break;
	case SK_JAVA:
	case SK_STR:
	case SK_NOTES:
		setkey(s->key, NULL, s->flag);
		break;
	case SK_INT:
		if (setcfg(s->key, NULL) < 0)
			break;
		o = instget(&cur, settings[setpartner(selrow)].key);
		if (!o)
			setcfg(s->flag, NULL);
		free(o);
		dirty = 1;
		break;
	}
}

static void
launchmode(Inst *in, int mode, const char *world)
{
	Account *a = NULL;
	int r;

	if (mode != LDEMO) {
		if (!(a = acctactive(&accts))) {
			uimsg(ColBad,
			      "no account: press A for accounts or D for demo");
			return;
		}
		if (mode == LONLINE) {
			r = acctrefresh(a);
			if (acctsave(&accts) < 0) {
				uimsg(ColBad, "%s", errstr);
				return;
			}
			if (r < 0 && !uiconfirm("Play offline? (login refresh"
						" failed: %s)",
						clean(errstr))) {
				uimsg(ColBad, "%s", errstr);
				return;
			}
			if (r < 0)
				mode = LOFFLINE;
		}
	}
	if (launch(in, a, mode, world, NULL, 0) < 0)
		uimsg(ColBad, "%s", errstr);
	else
		uimsg(ColNorm, "started %s, L shows the log",
		      clean(in->name));
}

static void
newinstance(int k)
{
	const Loader *ld = NULL;
	Inst out = { 0 };
	char *mc = pickvers(NULL, NULL), *nm, *lv = NULL, *def;
	int li;

	if (!mc)
		return;
	if ((li = pickloader(0)) < 0)
		goto out;
	if (li > 0) {
		ld = &loaders[li - 1];
		if (!(lv = pickvers(ld, mc)))
			goto out;
	}
	def = strfmt("%s %s", clean(mc), ld ? ld->name : "Vanilla");
	nm = ask("Instance name", def);
	free(def);
	if (nm && *nm) {
		if (instcreate(&out, nm, NULL, mc,
			       ld ? ld->uid : NULL, lv) < 0)
			uimsg(ColBad, "%s", errstr);
		else
			instfree(&out);
	}
	free(nm);
out:
	free(mc);
	free(lv);
}

static const char *
acctname(void)
{
	Account *a = acctactive(&accts);

	return a ? a->name : "no account";
}

static void
maintick(void)
{
	size_t i;

	for (i = 0; i < ilist.n; i++)
		runflags[i] = launchpid(&ilist.v[i]) > 0;
	cl->status = acctname();
}

static Inst *
selinst(void)
{
	if (selrow >= nrows || rows[selrow].inst < 0)
		return NULL;
	return &ilist.v[rows[selrow].inst];
}

static void
mainreload(void)
{
	int i = cl->cur < nrows ? rows[cl->cur].inst : -1;
	char *keep = i < 0 ? NULL : xstrdup(ilist.v[i].id);
	size_t old = i < 0 ? 0 : (size_t)i;

	instsload();
	cl->n = nrows;
	cl->cur = selrowfor(keep, old);
	cl->status = acctname();
	free(keep);
}

static void
launchkey(int k)
{
	Inst *in = selinst();

	if (in)
		launchmode(in, k == 'O' ? LOFFLINE : k == 'D' ? LDEMO : LONLINE,
			   NULL);
}

static void
killdel(int k)
{
	Inst *in = selinst();
	int run;

	if (!in)
		return;
	run = launchpid(in) > 0;
	if (k == 'K') {
		if (!run)
			uimsg(ColNorm, "not running");
		else if (uiconfirm("Kill %s?", clean(in->name)) &&
			 launchkill(in) < 0)
			uimsg(ColBad, "%s", errstr);
	} else if (run)
		uimsg(ColBad, "cannot delete a running instance");
	else if (uiconfirm("Delete %s?", clean(in->name)) &&
		 instdelete(in) < 0)
		uimsg(ColBad, "%s", errstr);
}

static void
instopen(int k)
{
	Inst *in = selinst();
	char *p;

	if (!in)
		return;
	if (k == 'l' || k == KEY_RIGHT)
		screeninstance(in->id);
	else if (k == 'o')
		openpath(in->dir);
	else {
		p = strfmt("%s/mctui.log", in->dir);
		uilog("Log", p);
		free(p);
	}
}

static void
importinst(int k)
{
	char *str, *path;
	int r;

	if (!(str = ask("Import path", NULL)))
		return;
	path = expandpath(str);
	free(str);
	if (hassuffix(path, ".mrpack"))
		r = mrpackimport(path, NULL);
	else if (hassuffix(path, ".zip"))
		r = instimport(path, NULL);
	else
		r = seterr("expected .mrpack or .zip");
	if (r < 0)
		uimsg(ColBad, "%s", errstr);
	free(path);
}

static void
browsemods(int k)
{
	browse("modpack", "Modrinth modpacks", -1, NULL);
}

static void
nameinst(int k)
{
	Inst *in = selinst();
	char *def, *str;

	if (!in)
		return;
	if (k == 'c') {
		def = strfmt("%s copy", clean(in->name));
		str = ask("Copy name", def);
		free(def);
	} else
		str = ask(k == 'r' ? "Name" : "Group",
			       k == 'r' ? in->name : in->group);
	if (!str)
		return;
	if (k == 'r') {
		if (*str)
			markdirty(instrename(in, str));
	} else if (k == 'c') {
		if (*str && instcopy(in, str) < 0)
			uimsg(ColBad, "%s", errstr);
	} else if (instsetgroup(in, *str ? str : NULL) < 0)
		uimsg(ColBad, "%s", errstr);
	free(str);
}

static void
exportinst(int k)
{
	Inst *in = selinst();
	char *def, *str, *path = NULL;

	if (!in)
		return;
	str = strrepl(clean(in->name), "/", "-");
	def = strfmt("~/%s.zip", str);
	free(str);
	str = ask("Export to", def);
	free(def);
	if (!str || !*str)
		goto out;
	path = expandpath(str);
	if (exists(path) && !uiconfirm("Overwrite %s?", clean(path)))
		goto out;
	if (instexport(in, path) < 0)
		uimsg(ColBad, "%s", errstr);
	else
		uimsg(ColNorm, "exported to %s", clean(path));
out:
	free(path);
	free(str);
}

static void
instsync(void)
{
	char *id;

	if (!dirty)
		return;
	dirty = 0;
	if (curtab != 5) {
		reloadcont(cl);
		return;
	}
	id = xstrdup(cur.id);
	instfree(&cur);
	if (instload(&cur, id) < 0) {
		uimsg(ColBad, "%s", errstr);
		back = 1;
	} else
		updtitle();
	free(id);
}

static void
insttab(int k)
{
	int nt = k - '1';

	if (k == '\t')
		nt = (curtab + 1) % 6;
	else if (k == KEY_BTAB)
		nt = (curtab + 5) % 6;
	if (nt == curtab)
		return;
	curtab = nt;
	cl->cur = cl->top = 0;
	if (curtab < 5) {
		contreload(curtab);
		cl->n = cont.n;
		rowkind = RK_CONT;
	} else {
		cl->n = SETN;
		rowkind = RK_SET;
	}
	updtitle();
}

static void
insttoggle(int k)
{
	if (curtab < 3 && selrow < cont.n)
		markdirty(contenttoggle(&cur, curtab, &cont.v[selrow]));
}

static void
delcontent(int k)
{
	Content *c;

	if (curtab == 5) {
		resetsetting();
		return;
	}
	if (selrow >= cont.n)
		return;
	c = &cont.v[selrow];
	if (uiconfirm("Delete %s?",
		      clean(c->name ? c->name : c->file)))
		markdirty(contentdelete(&cur, curtab, c));
}

static void
addcontent(int k)
{
	static const char *const types[3] = { "mod", "resourcepack", "shader" };
	static const char *const titles[3] = {
		"Modrinth mods", "Modrinth resource packs", "Modrinth shaders"
	};
	char *s, *p;

	if (curtab >= (k == 'a' ? 3 : 5))
		return;
	if (curtab == CMODS && !cur.loader) {
		uimsg(ColBad, "a mod loader is required before adding mods");
		return;
	}
	if (k == 'a') {
		if (browse(types[curtab], titles[curtab], curtab, &cur))
			dirty = 1;
	} else if ((s = ask("File path", NULL))) {
		p = expandpath(s);
		free(s);
		markdirty(contentadd(&cur, curtab, p));
		free(p);
	}
}

static void
updatemods(int k)
{
	int n = 0;

	if (curtab >= 3)
		return;
	if (mrupdate(&cur, curtab, &n) < 0)
		uimsg(ColBad, "%s", errstr);
	else
		uimsg(ColNorm, "%d updated", n);
	dirty = 1;
}

static void
openfolderinst(int k)
{
	char *p;

	if (curtab >= 5)
		return;
	p = strfmt("%s/%s", cur.gamedir ? cur.gamedir : "",
		   contentdir[curtab]);
	mkdirp(p);
	openpath(p);
	free(p);
}

static void
instenter(int k)
{
	char *p;

	if (curtab == 5) {
		editsetting();
		return;
	}
	if (selrow >= cont.n)
		return;
	if (curtab == CWORLD)
		launchmode(&cur, LONLINE, cont.v[selrow].file);
	else if (curtab == CSCREEN) {
		p = strfmt("%s/%s/%s", cur.gamedir ? cur.gamedir : "",
			   contentdir[CSCREEN], cont.v[selrow].file);
		openpath(p);
		free(p);
	}
}

static void
acctsync(void)
{
	cl->n = accts.n;
	if (!cl->n)
		cl->cur = 0;
	else if (cl->cur >= cl->n)
		cl->cur = cl->n - 1;
}

static void
acctenter(int k)
{
	if (selrow >= accts.n)
		return;
	acctactivate(&accts, selrow);
	if (acctsave(&accts) < 0)
		uimsg(ColBad, "%s", errstr);
}

static void
acctofflinekey(int k)
{
	char *s;

	if (!(s = ask("Offline name", NULL)))
		return;
	if (acctoffline(&accts, s) < 0 || acctsave(&accts) < 0)
		uimsg(ColBad, "%s", errstr);
	free(s);
}

static void
acctimportkey(int k)
{
	const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
	char *path;

	if (!(xdg && *xdg) && !(home && *home)) {
		uimsg(ColBad, "HOME is not set");
		return;
	}
	if (xdg && *xdg)
		path = strfmt("%s/PrismLauncher/accounts.json", xdg);
	else
		path = strfmt("%s/.local/share/PrismLauncher/accounts.json",
			      home);
	if (acctimport(&accts, path) < 0 || acctsave(&accts) < 0)
		uimsg(ColBad, "%s", errstr);
	free(path);
}

static void
acctdel(int k)
{
	if (selrow >= accts.n)
		return;
	if (uiconfirm("Delete account %s?", clean(accts.v[selrow].name))) {
		acctremove(&accts, selrow);
		if (acctsave(&accts) < 0)
			uimsg(ColBad, "%s", errstr);
	}
}

static void
javakey(int k)
{
	char *d, *p;
	int n;

	if (k == 'i') {
		if (askint("Java major version", NULL, 1, 999, &n) < 0)
			return;
		if (!(p = javainstall(n))) {
			uimsg(ColBad, "%s", errstr);
			return;
		}
		free(p);
		uimsg(ColNorm, "installed");
		javareload();
		cl->n = javas.n;
		return;
	}
	if (selrow >= javas.n)
		return;
	if (!(d = runtime_dir(javas.v[selrow].path))) {
		uimsg(ColNorm,
		      "only runtimes under datadir/java can be deleted");
		return;
	}
	if (uiconfirm("Delete %s?", clean(d))) {
		if (rmrf(d) < 0)
			uimsg(ColBad, "%s", errstr);
		else {
			javareload();
			cl->n = javas.n;
			if (!cl->n)
				cl->cur = 0;
			else if (cl->cur >= cl->n)
				cl->cur = cl->n - 1;
		}
	}
	free(d);
}

static void
hitsenter(int k)
{
	if (selrow < br.hs.n && pickmver(br.inst, br.kind,
					 br.hs.v[selrow].id)) {
		br.installed = 1;
		back = 1;
	}
}

static void
hitsmore(int k)
{
	Hits more = { 0 };

	if (mrsearch(&more, br.type, br.q, br.mcver, br.loader,
		     (int)br.hs.n) < 0)
		uimsg(ColBad, "%s", errstr);
	else if (!more.n)
		uimsg(ColNorm, "no more results");
	else {
		br.hs.v = xrealloc(br.hs.v,
				   (br.hs.n + more.n) * sizeof *br.hs.v);
		memcpy(br.hs.v + br.hs.n, more.v, more.n * sizeof *more.v);
		br.hs.n += more.n;
		br.hs.total = more.total;
		free(more.v);
		cl->n = br.hs.n;
		return;
	}
	hitsfree(&more);
}

static void
mverinstall(int k)
{
	int r;

	if (selrow >= mvs.n)
		return;
	r = mkind < 0 ? mrpackinstall(&mvs.v[selrow], NULL) :
			mrinstall(minst, mkind, &mvs.v[selrow]);
	if (r < 0)
		uimsg(ColBad, "%s", errstr);
	else {
		uimsg(ColNorm, "installed");
		mok = 1;
		back = 1;
	}
}

static void
verpick(int k)
{
	const char *ver;

	if (rowkind == RK_MC) {
		if (selrow >= pn)
			return;
		ver = pvs.v[pidx[selrow]].version;
	} else {
		if (selrow >= pvs.n)
			return;
		ver = pvs.v[selrow].version;
	}
	free(versres);
	versres = xstrdup(ver ? ver : "");
	back = 1;
}

static void
mctoggle(int k)
{
	size_t old = selrow < pn ? pidx[selrow] : pvs.n;
	size_t i, n = 0, sel = 0;

	free(pidx);
	pidx = xcalloc(pvs.n ? pvs.n : 1, sizeof *pidx);
	mcall = !mcall;
	for (i = 0; i < pvs.n; i++)
		if (mcall || !pvs.v[i].type ||
		    !strcmp(pvs.v[i].type, "release"))
			pidx[n++] = i;
	pn = n;
	for (i = 0; i < pn; i++)
		if (pidx[i] == old) {
			sel = i;
			break;
		}
	cl->n = pn;
	cl->cur = sel;
	cl->top = 0;
}

static void
devopen(int k)
{
	if (dev.url)
		openpath(dev.url);
}

static void
devtick(void)
{
	time_t now = time(NULL);
	int r;

	if (now < devnext)
		return;
	if (dev.expires && now >= dev.expires) {
		uimsg(ColBad, "login expired");
		back = 1;
		return;
	}
	r = msapoll(&dev, &accts);
	if (r == 0) {
		if (acctsave(&accts) < 0)
			uimsg(ColBad, "%s", errstr);
		else
			uimsg(ColNorm, "signed in");
	} else if (r < 0)
		uimsg(ColBad, "%s", errstr);
	else {
		devnext = now + dev.interval;
		return;
	}
	back = 1;
}

static const Key mainkeys[] = {
	{ '\n', launchkey, "launch" },
	{ 'O', launchkey, "launch offline" },
	{ 'D', launchkey, "launch demo" },
	{ 'K', killdel, "kill" },
	{ 'l', instopen, "open" },
	{ KEY_RIGHT, instopen, NULL },
	{ 'a', newinstance, "new instance" },
	{ 'i', importinst, "import .mrpack or .zip" },
	{ 'b', browsemods, "browse modpacks" },
	{ 'r', nameinst, "rename" },
	{ 'm', nameinst, "move to group" },
	{ 'c', nameinst, "copy" },
	{ 'd', killdel, "delete" },
	{ 'x', exportinst, "export zip" },
	{ 'o', instopen, "open folder" },
	{ 'L', instopen, "log" },
	{ 'A', screenaccounts, "accounts" },
	{ 'J', screenjava, "java" },
};
static const Key instkeys[] = {
	{ -1, NULL, "switch tab" },
	{ '\t', insttab, "next tab" },
	{ KEY_BTAB, insttab, "previous tab" },
	{ '1', insttab, NULL },
	{ '2', insttab, NULL },
	{ '3', insttab, NULL },
	{ '4', insttab, NULL },
	{ '5', insttab, NULL },
	{ '6', insttab, NULL },
	{ ' ', insttoggle, "enable/disable" },
	{ 'd', delcontent, "delete / reset setting" },
	{ 'a', addcontent, "add from Modrinth" },
	{ 'f', addcontent, "add local file" },
	{ 'u', updatemods, "update all" },
	{ 'o', openfolderinst, "open folder" },
	{ '\n', instenter, "world / screenshot / edit setting" },
};
static const Key acctkeys[] = {
	{ '\n', acctenter, "activate" },
	{ 'a', devlogin, "add Microsoft account" },
	{ 'f', acctofflinekey, "add offline account" },
	{ 'p', acctimportkey, "import from PrismLauncher" },
	{ 'd', acctdel, "delete" },
};
static const Key javakeys[] = {
	{ 'd', javakey, "delete installed runtime" },
	{ 'i', javakey, "install runtime" },
};
static const Key hitkeys[] = {
	{ '\n', hitsenter, "versions" },
	{ '>', hitsmore, "next page" },
};
static const Key mverkeys[] = {
	{ '\n', mverinstall, "install" },
};
static const Key mckeys[] = {
	{ '\n', verpick, "choose" },
	{ 's', mctoggle, "show snapshots and old versions" },
};
static const Key lverkeys[] = {
	{ '\n', verpick, "choose" },
};
static const Key devkeys[] = {
	{ 'o', devopen, "open URL in browser" },
};

static void
devlogin(int k)
{
	List l = { 0 };

	memset(&dev, 0, sizeof dev);
	if (msabegin(&dev) < 0) {
		uimsg(ColBad, "%s", errstr);
		devcodefree(&dev);
		return;
	}
	if (dev.interval < 1)
		dev.interval = 1;
	devnext = time(NULL) + dev.interval;
	listinit(&l, "Microsoft login", 2);
	l.help = "o open URL  Esc cancel";
	runscreen(&l, RK_DEV, devkeys, LEN(devkeys), devtick, NULL);
	devcodefree(&dev);
}

static void
screeninstance(const char *id)
{
	List l = { 0 };

	if (instload(&cur, id) < 0) {
		uimsg(ColBad, "%s", errstr);
		return;
	}
	curtab = 0;
	dirty = 0;
	contreload(CMODS);
	updtitle();
	listinit(&l, titlebuf, cont.n);
	runscreen(&l, RK_CONT, instkeys, LEN(instkeys), NULL, instsync);
	contentsfree(&cont);
	instfree(&cur);
	dirty = 0;
}

static void
screeninstances(void)
{
	List l = { 0 };

	instsload();
	listinit(&l, "minecraft-tui", nrows);
	l.cur = selrowfor(NULL, 0);
	l.status = acctname();
	runscreen(&l, RK_INST, mainkeys, LEN(mainkeys), maintick,
		  mainreload);
	instsclear();
}

static void
screenaccounts(int k)
{
	List l = { 0 };

	listinit(&l, "Accounts", accts.n);
	runscreen(&l, RK_ACCT, acctkeys, LEN(acctkeys), NULL, acctsync);
}

static void
screenjava(int k)
{
	List l = { 0 };

	javareload();
	listinit(&l, "Java", javas.n);
	runscreen(&l, RK_JAVA, javakeys, LEN(javakeys), NULL, NULL);
	javasfree(&javas);
}

static int
pickmver(const Inst *inst, int kind, const char *project)
{
	List l = { 0 };
	const char *mc = inst ? inst->mcver : NULL;
	const char *ld = inst && kind == CMODS ? loaderslug(inst->loader) : NULL;

	mkind = kind;
	minst = inst;
	mok = 0;
	if (mrversions(&mvs, project, mc, ld) < 0)
		uimsg(ColBad, "%s", errstr);
	else if (!mvs.n)
		uimsg(ColBad, "no compatible versions");
	else {
		listinit(&l, "Versions", mvs.n);
		runscreen(&l, RK_MVER, mverkeys, LEN(mverkeys), NULL, NULL);
	}
	mversfree(&mvs);
	return mok;
}

static int
browse(const char *type, const char *title, int kind, const Inst *inst)
{
	List l = { 0 };
	char *q = ask("Search Modrinth", NULL);
	int r = 0;

	if (!q)
		return 0;
	br = (struct Browse){
		.q = q, .type = type, .title = title, .kind = kind,
		.inst = inst, .mcver = inst ? inst->mcver : NULL,
		.loader = inst && kind == CMODS ? loaderslug(inst->loader) : NULL
	};
	if (mrsearch(&br.hs, type, q, br.mcver, br.loader, 0) < 0)
		uimsg(ColBad, "%s", errstr);
	else if (!br.hs.n)
		uimsg(ColNorm, "no results");
	else {
		snprintf(br.helpbuf, sizeof br.helpbuf, "%s",
			 clean(br.hs.v[0].desc));
		listinit(&l, br.title, br.hs.n);
		l.help = *br.helpbuf ? br.helpbuf : "? help";
		runscreen(&l, RK_HIT, hitkeys, LEN(hitkeys), NULL, NULL);
		r = br.installed;
	}
	hitsfree(&br.hs);
	free(q);
	return r;
}

static char *
pickvers(const Loader *ld, const char *mcver)
{
	List l = { 0 };
	char title[128], *res;
	size_t i;

	if (!ld) {
		pidx = NULL;
		pn = 0;
		mcall = 0;
	}
	versres = NULL;
	if (metaversions(&pvs, ld ? ld->uid : "net.minecraft", mcver) < 0)
		uimsg(ColBad, "%s", errstr);
	else if (!pvs.n)
		uimsg(ColBad, "no versions available");
	else if (ld) {
		snprintf(title, sizeof title, "%s version", clean(ld->name));
		listinit(&l, title, pvs.n);
		for (i = 0; i < pvs.n; i++)
			if (pvs.v[i].recommended) {
				l.cur = l.top = i;
				break;
			}
		runscreen(&l, RK_LV, lverkeys, LEN(lverkeys), NULL, NULL);
	} else {
		pidx = xcalloc(pvs.n, sizeof *pidx);
		for (i = 0; i < pvs.n; i++)
			if (!pvs.v[i].type ||
			    !strcmp(pvs.v[i].type, "release"))
				pidx[pn++] = i;
		listinit(&l, "Minecraft version", pn);
		runscreen(&l, RK_MC, mckeys, LEN(mckeys), NULL, NULL);
		free(pidx);
		pidx = NULL;
	}
	res = versres;
	versres = NULL;
	versfree(&pvs);
	return res;
}

static void
usage(void)
{
	fprintf(stderr, "usage: minecraft-tui [-d datadir] [-v] "
			"[-l instance [-D | -o] [-w world] [-s server]] [-L]\n");
	exit(1);
}

static int
launchcli(const char *name, int mode, const char *world, const char *server)
{
	Insts is = { 0 };
	Accounts as = { 0 };
	Inst *in = NULL;
	Account *a = NULL;
	size_t i;
	int r = 1, ref;

	if (netinit() < 0 || instlist(&is) < 0)
		goto out;
	for (i = 0; i < is.n; i++) {
		if (!strcmp(is.v[i].id, name)) {
			in = &is.v[i];
			break;
		}
		if (!in && is.v[i].name && !strcmp(is.v[i].name, name))
			in = &is.v[i];
	}
	if (!in) {
		seterr("no such instance: %s", name);
		goto out;
	}
	if (mode != LDEMO) {
		if (acctload(&as) < 0)
			goto out;
		if (!(a = acctactive(&as))) {
			seterr("no account");
			goto out;
		}
		if (mode == LONLINE) {
			ref = acctrefresh(a);
			if (acctsave(&as) < 0)
				fprintf(stderr, "%s\n", errstr);
			if (ref < 0)
				goto out;
		}
	}
	progresshook = fgprogress;
	r = launch(in, a, mode, world, server, 1) < 0;
	if (!r && isatty(2))
		fprintf(stderr, "\n");
out:
	if (r)
		fprintf(stderr, "%s\n", errstr);
	netfree();
	acctsfree(&as);
	instsfree(&is);
	return r;
}

int
main(int argc, char **argv)
{
	const char *dir = NULL, *lname = NULL, *world = NULL, *server = NULL;
	int c, ver = 0, list = 0, demo = 0, offline = 0, mode;

	while ((c = getopt(argc, argv, "d:vl:LDow:s:")) != -1) {
		if (c == 'd')
			dir = optarg;
		else if (c == 'v')
			ver = 1;
		else if (c == 'l')
			lname = optarg;
		else if (c == 'L')
			list = 1;
		else if (c == 'D')
			demo = 1;
		else if (c == 'o')
			offline = 1;
		else if (c == 'w')
			world = optarg;
		else if (c == 's')
			server = optarg;
		else
			usage();
	}
	if (optind != argc || (demo && offline) ||
	    ((world || server || demo || offline) && !lname) ||
	    (list && (lname || demo || offline || world || server)))
		usage();
	if (ver) {
		printf("minecraft-tui-%s\n", VERSION);
		return 0;
	}
	if (initdirs(dir) < 0)
		die("%s", errstr);
	signal(SIGPIPE, SIG_IGN);
	if (list) {
		Insts is = { 0 };
		size_t i;

		if (instlist(&is) < 0)
			die("%s", errstr);
		for (i = 0; i < is.n; i++)
			printf("%s\t%s\t%s\t%s\n", is.v[i].id,
			       is.v[i].name ? is.v[i].name : "",
			       is.v[i].mcver ? is.v[i].mcver : "",
			       is.v[i].loader ? is.v[i].loader : "");
		instsfree(&is);
		return 0;
	}
	if (lname) {
		mode = demo ? LDEMO : offline ? LOFFLINE : LONLINE;
		return launchcli(lname, mode, world, server);
	}
	if (netinit() < 0)
		die("%s", errstr);
	if (acctload(&accts) < 0) {
		fprintf(stderr, "%s\n", errstr);
		acctsfree(&accts);
		netfree();
		return 1;
	}
	progresshook = uiprogress;
	uiinit();
	screeninstances();
	uiend();
	acctsfree(&accts);
	netfree();
	return 0;
}
