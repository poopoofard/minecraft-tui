/* See LICENSE file for copyright and license details. */
#include <curses.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include "mctui.h"
#define UICONFIG
#include "config.h"

#define ROW(l, color, data, ...) PUSH(l, (Row){ strfmt(__VA_ARGS__), color, data })

typedef struct {
	const char *label;
	const char *key, *flag; /* in instance.cfg; the flag turns it on */
	int number;
} Setting;

typedef struct {
	const Inst *in;
	int kind, offset;
	const char *query;
} Search;

enum { SETMCVER, SETLOADER, SETJAVA };
static const Setting settings[] = {
	[SETMCVER] = { "Minecraft version", NULL, NULL, 0 },
	[SETLOADER] = { "Loader", NULL, NULL, 0 },
	[SETJAVA] = { "Java path", "JavaPath", "OverrideJavaLocation", 0 },
	{ "Min memory (MiB)", "MinMemAlloc", "OverrideMemory", 1 },
	{ "Max memory (MiB)", "MaxMemAlloc", "OverrideMemory", 1 },
	{ "JVM arguments", "JvmArgs", "OverrideJavaArgs", 0 },
	{ "Window width", "MinecraftWinWidth", "OverrideWindow", 1 },
	{ "Window height", "MinecraftWinHeight", "OverrideWindow", 1 },
	{ "Join server", "JoinServerOnLaunchAddress", "JoinServerOnLaunch", 0 },
	{ "Pre-launch command", "PreLaunchCommand", "OverrideCommands", 0 },
	{ "Wrapper command", "WrapperCommand", "OverrideCommands", 0 },
	{ "Post-exit command", "PostExitCommand", "OverrideCommands", 0 },
	{ "Notes", "notes", NULL, 0 },
};

static List list;          /* of the current screen */
static int ready, leave;   /* whether it got to waiting for a key, and is to be closed */
static int tab;            /* on the instance screen, one of content.h or CLAST for the settings */

/* Show a screen until it is left. Again and again step fills list, waits for a key and acts on it.
 * Errors while acting are shown, those before that go to the screen above. */
static void
screen(void (*step)(void *), void *arg)
{
	List above = list;
	void *mark;

	list = (List){ 0 };
	for (leave = 0; !leave; memfree(mark)) {
		mark = memmark();
		list.v = NULL;
		list.n = 0;
		ready = 0;
		if (try(step, arg) == 0)
			continue;
		if (!ready) {
			list = above;
			ready = 1;
			err("%s", errstr);
		}
		uimsg(ColBad, "%s", errstr);
	}
	leave = 0;
	list = above;
}

/* wait for a key on the current screen; live ones are updated all the time */
static int
key(int live, const char *help)
{
	List l = { .title = "Help" };
	char *s = xstrdup(help), *line;
	int c;

	ready = 1;
	do
		c = uilist(&list);
	while (c == ERR && !live);
	if (c == '?') {
		while ((line = strtoken(&s, "\n")))
			ROW(&l, ColNorm, NULL, "%s", line);
		uimenu(&l);
	}
	leave = c == 'q' || c == 'h' || c == 27;
	return c;
}

static char *
askpath(const char *label, const char *init)
{
	char *s = uiprompt(label, init), *home = getenv("HOME");

	if (strncmp(s, "~/", 2))
		return s;
	if (!home || !*home)
		err("HOME is not set");
	return strfmt("%s%s", home, s + 1);
}

static void
openpath(const char *path)
{
	int fd;

	if (!detach())
		return;
	fd = open("/dev/null", O_RDWR);
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	execlp(opener, opener, path, NULL);
	_exit(127);
}

/* choose a version of a loader for mcver or, without a loader, of minecraft */
static const char *
pickver(const Loader *ld, const char *mcver)
{
	Vers vs = { 0 };
	const Ver *v;
	List l = { .title = ld ? ld->name : "Minecraft" };
	int all;

	metaversions(&vs, ld ? ld->uid : "net.minecraft", mcver);
	for (all = !!ld; all < 2; all++) {
		l.v = NULL;
		l.n = 0;
		l.cur = !all;
		if (!all)
			ROW(&l, ColDim, NULL, "Show snapshots and old versions");
		for (v = vs.v; v < vs.v + vs.n; v++) {
			if (ld && v->recommended)
				l.cur = l.n;
			if (all || streq(v->type, "release"))
				ROW(&l, ColNorm, v->version, "%s\t%s %s", v->version,
				    v->recommended ? "recommended" : v->type ? v->type : "", v->date);
		}
		if (uimenu(&l))
			return l.v[l.cur].data;
	}
	return NULL;
}

static const Loader *
pickloader(void)
{
	List l = { .title = "Loader" };
	const Loader *ld;

	ROW(&l, ColNorm, NULL, "Vanilla");
	for (ld = loaders; ld->uid; ld++)
		ROW(&l, ColNorm, ld, "%s", ld->name);
	return uimenu(&l);
}

/* choose a version of a modrinth project and install it */
static void
getproject(const Search *s, const char *project)
{
	List l = { .title = "Install version" };
	const Json *v;
	const char *num, *type, *date;

	jforeach(v, mrversions(s->kind, s->in, project)) {
		num = jstr(v, "version_number");
		type = jstr(v, "version_type");
		date = jstr(v, "date_published");
		ROW(&l, ColNorm, v, "%s\t%s %.10s", num ? num : "", type ? type : "",
		    date ? date : "");
	}
	v = uimenu(&l);
	if (s->in)
		mrinstall(s->in, s->kind, v);
	else
		mrpackinstall(v);
	num = jstr(v, "name");
	uimsg(ColGood, "installed %s", num ? num : "");
}

static void
searchscreen(void *arg)
{
	Search *s = arg;
	const Json *h, *hits = mrsearch(s->kind, s->in, s->query, s->offset);
	const char *title, *desc;
	int c;

	if ((!hits || !hits->child) && s->offset > 0) {
		s->offset = MAX(s->offset - 50, 0);
		hits = mrsearch(s->kind, s->in, s->query, s->offset);
		uimsg(ColDim, "no more results");
	}
	if (!hits || !hits->child)
		err("nothing found");
	list.title = strfmt("Modrinth: %s", *s->query ? s->query : "most popular");
	jforeach(h, hits) {
		title = jstr(h, "title");
		desc = jstr(h, "description");
		ROW(&list, ColNorm, jstr(h, "project_id"), "%s - %s\t%.0f",
		    title ? title : "", desc ? desc : "", jnum(h, "downloads"));
	}
	c = key(0, "Enter   versions\n>       next page\n<       previous page");
	if (c == '\n')
		getproject(s, list.v[list.cur].data);
	else if (c == '>' && list.n == 50)
		s->offset += 50;
	else if (c == '<')
		s->offset = MAX(s->offset - 50, 0);
}

static void
browse(const Inst *in, int kind)
{
	Search s = { .in = in, .kind = kind };

	if (in && (!in->mcver || !*in->mcver))
		err("this instance has no Minecraft version, choose one in the settings");
	if (kind == CMODS && !in->loader)
		err("mods need a loader, choose one in the settings");
	s.query = uiprompt("Search Modrinth: ", NULL);
	screen(searchscreen, &s);
}

static void
refreshacct(void *accts)
{
	acctrefresh(accts, acctactive(accts));
}

static void
play(const Inst *in, int mode, const char *world)
{
	Json *accts = acctload(), *a = acctactive(accts);

	if (!a && mode != LDEMO)
		err("no account: press A for accounts or D for the demo");
	if (mode == LONLINE && try(refreshacct, accts) < 0) {
		uiconfirm("%s. Play offline?", errstr);
		mode = LOFFLINE;
	}
	if (mode == LONLINE && !jstr(a, "token")) /* an offline account */
		mode = LOFFLINE;
	launch(in, a, mode, world, NULL, 0);
	uimsg(ColNorm, "started %s, L shows the log", in->name);
}

/* change a setting; its flag is on while anything with that flag is set */
static void
set(const Inst *in, const Setting *s, const char *val)
{
	size_t i;

	if (s->number && val && *val && (strspn(val, "0123456789") != strlen(val) || strlen(val) > 7 || !atoi(val)))
		err("not a valid number");
	instset(in, s->key, val);
	if (!s->flag)
		return;
	for (i = 0; i < LEN(settings); i++)
		if (streq(settings[i].flag, s->flag) && instget(in, settings[i].key))
			break;
	instset(in, s->flag, i < LEN(settings) ? "true" : NULL);
}

static const char *
pickjava(const char *old)
{
	Javas js = { 0 };
	const Java *j;
	const char *path;
	List l = { .title = "Java" };

	javalist(&js);
	ROW(&l, ColNorm, NULL, "Automatic");
	for (j = js.v; j < js.v + js.n; j++)
		ROW(&l, ColNorm, j->path, "%s\t%s", j->path, j->version);
	ROW(&l, ColNorm, "", "Other...");
	path = uimenu(&l);
	return path && !*path ? askpath("Path: ", old) : path;
}

static const char *
editnotes(const Inst *in, const char *old)
{
	const char *ed = getenv("EDITOR");
	char *path = strfmt("%s/mctui.notes", in->dir), *s;

	writefile(path, old ? old : "", old ? strlen(old) : 0, 0600);
	uirun(ed && *ed ? ed : editor, path);
	s = readfile(path, NULL);
	unlink(path);
	while (s && *s && s[strlen(s) - 1] == '\n')
		s[strlen(s) - 1] = '\0';
	return s;
}

static void
edit(const Inst *in, const Setting *s)
{
	const Loader *ld = in->loader;
	const char *mc = in->mcver, *old = s->key ? instget(in, s->key) : NULL;

	if (!s->key) {
		if (!mc || s == &settings[SETMCVER])
			mc = pickver(NULL, NULL);
		if (s != &settings[SETMCVER])
			ld = pickloader();
		instsetversion(in, mc, ld, ld ? pickver(ld, mc) : NULL);
	} else if (s == &settings[SETJAVA]) {
		set(in, s, pickjava(old));
	} else {
		set(in, s, s->flag ? uiprompt(strfmt("%s: ", s->label), old) : editnotes(in, old));
	}
}

static void
listsettings(const Inst *in)
{
	const Setting *s;
	const char *val;

	for (s = settings; s < settings + LEN(settings); s++) {
		val = s->key ? instget(in, s->key) : s == &settings[SETMCVER] ? in->mcver :
		      in->loader ? strfmt("%s %s", in->loader->name, in->loaderver) : "Vanilla";
		ROW(&list, val ? ColNorm : ColDim, s, "%s\t%s", s->label, val ? val : "default");
	}
}

static void
listcontents(const Inst *in)
{
	char date[32] = "";
	Contents cs = { 0 };
	const Content *c;

	contentlist(&cs, in, tab);
	for (c = cs.v; c < cs.v + cs.n; c++) {
		if (tab == CWORLD || tab == CSCREEN)
			strftime(date, sizeof date, "%Y-%m-%d %H:%M", localtime(&c->mtime));
		ROW(&list, c->enabled ? ColNorm : ColDim, c->file, "%s%s\t%s", c->name,
		    c->enabled ? "" : " (disabled)", c->version ? c->version : date);
	}
}

static void
instscreen(void *id)
{
	static const char *const tabs[] = {
		"Mods", "Resource packs", "Shaders", "Worlds", "Screenshots", "Settings"
	};
	Inst in;
	const void *row;
	int i, k;

	instload(&in, id);
	list.title = strfmt("%s -", in.name);
	for (i = 0; i <= CLAST; i++)
		list.title = strfmt(i == tab ? "%s [%s]" : "%s  %s ", list.title, tabs[i]);
	if (tab == CLAST)
		listsettings(&in);
	else
		listcontents(&in);
	k = key(0, "Tab     next tab, 1-6 to go to one\n"
	           "Enter   play world, open screenshot, edit setting\n"
	           "Space   enable or disable\n"
	           "a       add from Modrinth\n"
	           "f       add local file\n"
	           "u       update all from Modrinth\n"
	           "d       delete, reset setting\n"
	           "o       open folder");
	row = list.n ? list.v[list.cur].data : NULL;
	if (k == '\t' || k == KEY_BTAB || (k >= '1' && k <= '1' + CLAST)) {
		tab = k == '\t' ? (tab + 1) % (CLAST + 1) : k == KEY_BTAB ? (tab + CLAST) % (CLAST + 1) : k - '1';
		list = (List){ 0 };
	} else if (k == 'o') {
		if (tab < CLAST)
			mkdirs(contentpath(&in, tab, ""));
		openpath(tab < CLAST ? contentpath(&in, tab, "") : in.dir);
	} else if (tab == CLAST) {
		if (k == '\n')
			edit(&in, row);
		else if (k == 'd' && ((const Setting *)row)->key)
			set(&in, row, NULL);
	} else if (k == 'f') {
		contentadd(&in, tab, askpath("File: ", NULL));
	} else if (k == 'a' && tab <= CSHADER) {
		browse(&in, tab);
	} else if (k == 'u' && tab <= CSHADER) {
		uimsg(ColGood, "%d updated", mrupdate(&in, tab));
	} else if (k == ' ' && row && tab <= CSHADER) {
		contenttoggle(&in, tab, row);
	} else if (k == 'd' && row) {
		uiconfirm("Delete %s?", list.v[list.cur].text);
		rmrf(contentpath(&in, tab, row));
	} else if (k == '\n' && row && tab == CWORLD) {
		play(&in, LONLINE, row);
	} else if (k == '\n' && row && tab == CSCREEN) {
		openpath(contentpath(&in, tab, row));
	}
}

static void
loginscreen(void *arg)
{
	Devcode *code = arg;

	list.title = "Microsoft login";
	ROW(&list, ColNorm, NULL, "Open\t%s", code->url);
	ROW(&list, ColNorm, NULL, "Enter this code\t%s", code->usercode);
	if (key(1, "o       open in browser") == 'o')
		openpath(code->url);
	leave |= 2; /* if this fails */
	if (msapoll(code, acctload()) == 1)
		leave &= 1;
}

static void
login(void)
{
	Devcode code;

	msabegin(&code);
	screen(loginscreen, &code);
}

static void
acctscreen(void *arg)
{
	const char *data = getenv("XDG_DATA_HOME");
	Json *accts = acctload(), *a;
	const char *name, *type;
	int c;

	list.title = "Accounts";
	jforeach(a, accts) {
		name = jstr(a, "name");
		type = jstr(a, "type");
		ROW(&list, ColNorm, a, "%s%s\t%s", name ? name : "", jbool(a, "active") ? " *" : "",
		    type ? type : "");
	}
	c = key(0, "Enter   use\na       add Microsoft account\nf       add offline account\n"
	           "p       import from Prism Launcher\nd       remove");
	if (c == 'a') {
		login();
	} else if (c == 'f') {
		acctoffline(accts, uiprompt("Offline name: ", NULL));
	} else if (c == 'p') {
		if (!data || !*data) {
			if (!(data = getenv("HOME")) || !*data)
				err("HOME is not set");
			data = strfmt("%s/.local/share", data);
		}
		acctimport(accts, strfmt("%s/PrismLauncher/accounts.json", data));
	} else if (c == '\n' && list.n) {
		acctactivate(accts, list.v[list.cur].data);
	} else if (c == 'd' && list.n) {
		name = jstr(list.v[list.cur].data, "name");
		uiconfirm("Remove %s?", name ? name : "");
		acctremove(accts, list.v[list.cur].data);
	}
}

static void
javascreen(void *arg)
{
	const char *own = datapath("java/"), *path;
	Javas js = { 0 };
	const Java *j;
	size_t n = strlen(own);
	int c;

	javalist(&js);
	list.title = "Java";
	for (j = js.v; j < js.v + js.n; j++)
		ROW(&list, ColNorm, j->path, "%s\t%s", j->path, j->version);
	c = key(0, "i       install\nd       delete");
	if (c == 'i') {
		uimsg(ColGood, "installed %s", javainstall(atoi(uiprompt("Java version: ", "21"))));
	} else if (c == 'd' && list.n) {
		path = list.v[list.cur].data;
		if (strncmp(path, own, n) || path[n] == '.')
			err("only what was installed from here can be deleted");
		path = substrdup(path, n + strcspn(path + n, "/"));
		uiconfirm("Delete %s?", path);
		rmrf(path);
	}
}

static void
create(void)
{
	const char *mc = pickver(NULL, NULL), *lver;
	const Loader *ld = pickloader();
	Inst in;

	lver = ld ? pickver(ld, mc) : NULL;
	instcreate(&in, uiprompt("Name: ", strfmt("%s %s", mc, ld ? ld->name : "Vanilla")), mc, ld, lver);
}

static void
export(const Inst *in)
{
	char *path = askpath("Export to: ", strfmt("~/%s.zip", strrepl(in->name, "/", "-")));

	if (exists(path))
		uiconfirm("Overwrite %s?", path);
	instexport(in, path);
	uimsg(ColGood, "exported to %s", path);
}

static void
import(const char *path)
{
	if (hassuffix(path, ".mrpack"))
		mrpackimport(path);
	else
		instimport(path);
	uimsg(ColGood, "imported %s", path);
}

/* do what a key on the main screen does to an instance */
static void
instkey(const Inst *in, int c)
{
	const char *pg = getenv("PAGER");

	if (c == 'd' || c == 'K')
		uiconfirm("%s %s?", c == 'd' ? "Delete" : "Kill", in->name);
	if (c == '\n' || c == 'O' || c == 'D')
		play(in, c == '\n' ? LONLINE : c == 'O' ? LOFFLINE : LDEMO, NULL);
	else if (c == 'l' || c == KEY_RIGHT)
		screen(instscreen, (void *)in->id);
	else if (c == 'K') {
		launchkill(in);
		uimsg(ColNorm, "stopping %s, by force in %d s or if you press K again", in->name, killwait);
	} else if (c == 'd')
		instdelete(in);
	else if (c == 'r')
		instset(in, "name", uiprompt("Name: ", in->name));
	else if (c == 'm')
		instsetgroup(in, uiprompt("Group: ", in->group));
	else if (c == 'c')
		instcopy(in, uiprompt("Name of the copy: ", strfmt("%s copy", in->name)));
	else if (c == 'x')
		export(in);
	else if (c == 'o')
		openpath(in->dir);
	else if (c == 'L')
		uirun(pg && *pg ? pg : pager, strfmt("%s/mctui.log", in->dir));
}

static void
mainscreen(void *arg)
{
	const char *group = NULL;
	Insts is = { 0 };
	const Inst *in;
	const char *player = jstr(acctactive(acctload()), "name");
	int c, running;

	instlist(&is);
	list.title = "minecraft-tui";
	list.status = player ? player : "no account";
	for (in = is.v; in < is.v + is.n; in++) {
		if (in->group ? !streq(in->group, group) : group != NULL)
			ROW(&list, ColTitle, NULL, "%s", in->group ? in->group : "Ungrouped");
		group = in->group;
		running = launchpid(in) != 0;
		ROW(&list, running ? ColGood : ColNorm, in, "%s\t%s%s %s %ldh %ldm", in->name,
		    running ? "running " : "", in->mcver ? in->mcver : "?",
		    in->loader ? in->loader->name : "Vanilla", in->played / 3600, in->played / 60 % 60);
	}
	c = key(1, "Enter   play\nO       play offline\nD       play the demo\nK       kill\n"
	           "l       mods, worlds, settings...\na       new instance\nb       browse modpacks\n"
	           "i       import .mrpack or .zip\nr       rename\nm       move to group\nc       copy\n"
	           "d       delete\nx       export\no       open folder\nL       log\nA       accounts\nJ       java");
	in = list.n ? list.v[list.cur].data : NULL;
	if (c == 'a')
		create();
	else if (c == 'b')
		browse(NULL, CLAST);
	else if (c == 'i')
		import(askpath("Import .mrpack or .zip: ", NULL));
	else if (c == 'A')
		screen(acctscreen, NULL);
	else if (c == 'J')
		screen(javascreen, NULL);
	else if (in)
		instkey(in, c);
}

static void
ui(void *arg)
{
	screen(mainscreen, arg);
}

static int
ttyprogress(const char *what, long done, long total)
{
	static char last[256];
	static long lastdone = -1, lasttotal = -1;
	static int open;

	if (!isatty(2) || !what)
		return 0;
	if (lastdone == done && lasttotal == total && !strncmp(what, last, sizeof last - 1))
		return 0;
	if (open && strncmp(what, last, sizeof last - 1))
		fputc('\n', stderr);
	fprintf(stderr, "\r%s: %ld/%ld\033[K", what, done, total);
	lastdone = done;
	lasttotal = total;
	snprintf(last, sizeof last, "%s", what);
	open = !(total > 0 && done >= total);
	if (!open)
		fputc('\n', stderr);
	return 0;
}

/* play an instance by name or, without one, print a list of them */
static void
cli(const char *name, int mode, const char *world, const char *server)
{
	Insts is = { 0 };
	const Inst *in, *found = NULL;
	Json *accts = acctload();

	instlist(&is);
	for (in = is.v; in < is.v + is.n; in++) {
		if (!name)
			printf("%s\t%s\t%s\t%s\n", in->id, in->name, in->mcver ? in->mcver : "",
			       in->loader ? in->loader->name : "");
		else if (!strcmp(in->id, name) || (!found && !strcmp(in->name, name)))
			found = in;
	}
	if (!name)
		return;
	if (!found)
		err("no such instance: %s", name);
	progress = ttyprogress;
	if (acctactive(accts) && mode == LONLINE)
		refreshacct(accts);
	if (mode == LONLINE && acctactive(accts) && !jstr(acctactive(accts), "token"))
		mode = LOFFLINE;
	launch(found, acctactive(accts), mode, world, server, 1);
}

int
main(int argc, char **argv)
{
	const char *dir = NULL, *name = NULL, *world = NULL, *server = NULL;
	int c, mode = LONLINE, print = 0, bad = 0;

	while ((c = getopt(argc, argv, "d:vl:LDow:s:")) != -1) {
		if (c == 'd')
			dir = optarg;
		else if (c == 'l')
			name = optarg;
		else if (c == 'L')
			print = 1;
		else if (c == 'D')
			mode = LDEMO;
		else if (c == 'o')
			mode = LOFFLINE;
		else if (c == 'w')
			world = optarg;
		else if (c == 's')
			server = optarg;
		else if (c != 'v')
			bad = 1;
		else
			return puts("minecraft-tui-" VERSION) < 0;
	}
	if (bad || optind != argc || (!name && (mode != LONLINE || world || server)) || (print && name)) {
		fputs("usage: minecraft-tui [-v] [-L] [-d datadir] [-l instance [-D | -o] [-w world] [-s server]]\n",
		      stderr);
		return 1;
	}
	initdirs(dir);
	signal(SIGPIPE, SIG_IGN);
	if (name || print) {
		cli(name, mode, world, server);
		return 0;
	}
	progress = uiprogress;
	uiinit();
	c = try(ui, NULL);
	uiend();
	if (c < 0)
		err("%s", errstr);
	return 0;
}
