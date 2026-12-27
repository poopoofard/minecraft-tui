/* See LICENSE file for copyright and license details. */
#include <curses.h>
#include <locale.h>
#include <stdarg.h>
#include <stdlib.h>
#include <strings.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>
#include "mctui.h"
#define UICONFIG
#include "config.h"

#define CTRL(c) ((c) & 0x1f)

static chtype attr[ColLast];
static char msg[512], search[128];
static int msgcol;

/* print as much of s as fits into max columns and return the width; y < 0 only measures */
static int
put(int y, int x, int max, const char *s)
{
	mbstate_t st = { 0 };
	wchar_t wc;
	size_t n;
	int w, width = 0;

	if (y >= 0)
		move(y, x);
	for (; *s; s += n) {
		n = mbrtowc(&wc, s, MB_CUR_MAX, &st);
		if (n > MB_CUR_MAX) {
			memset(&st, 0, sizeof st);
			wc = L'?';
			n = 1;
		}
		if ((w = wcwidth(wc)) < 0) {
			wc = L' ';
			w = 1;
		}
		if (width + w > max)
			break;
		if (y >= 0)
			addnwstr(&wc, 1);
		width += w;
	}
	return width;
}

/* a whole line, the part after a tab aligned right but not over more than half of the left one */
static void
line(int y, int col, const char *s)
{
	char *left, *right;
	int x;

	if (y < 0 || y >= LINES)
		return;
	left = xstrdup(s);
	right = strchr(left, '\t');
	attrset(attr[col]);
	mvhline(y, 0, ' ', COLS);
	if (!right) {
		put(y, 0, COLS, left);
		return;
	}
	*right++ = '\0';
	x = MAX(COLS - put(-1, 0, COLS, right), MIN(COLS / 2, put(-1, 0, COLS, left) + 2));
	put(y, 0, x - 1, left);
	put(y, x, COLS - x, right);
}

/* there was no key; without a terminal there will never be one */
static void
nokey(void)
{
	if (!isatty(0)) {
		endwin();
		exit(1);
	}
}

static char *
prompt(const char *label, const char *init)
{
	const char *s = init ? init : "";
	wchar_t *buf = xcalloc(strlen(s) + 1, sizeof *buf);
	size_t len, cur, from, start, w;
	wint_t key;
	char *out;
	int r, x;

	len = mbstowcs(buf, s, strlen(s));
	len = cur = len == (size_t)-1 ? 0 : len;
	for (from = 0; from < len; from++)
		if (!iswprint((wint_t)buf[from]))
			buf[from] = L' ';
	timeout(-1);
	curs_set(1);
	for (;;) {
		buf[len] = L'\0';
		line(LINES - 1, ColNorm, label);
		x = put(-1, 0, COLS / 2, label);
		for (start = cur, w = 0; start > 0; w += (size_t)r) { /* what fits before the cursor */
			r = MAX(wcwidth(buf[start - 1]), 0);
			if ((int)w + r >= COLS - x)
				break;
			start--;
		}
		mvaddwstr(LINES - 1, x, buf + start);
		move(LINES - 1, x + (int)w);
		refresh();
		if ((r = get_wch(&key)) == ERR) {
			nokey();
			continue;
		}
		from = cur; /* what is between this and cur gets deleted */
		if (key == '\n' || key == '\r' || (r == KEY_CODE_YES && key == KEY_ENTER) || key == 27) {
			break;
		} else if (key == CTRL('a') || (r == KEY_CODE_YES && key == KEY_HOME)) {
			from = cur = 0;
		} else if (key == CTRL('e') || (r == KEY_CODE_YES && key == KEY_END)) {
			from = cur = len;
		} else if (key == 127 || key == CTRL('h') || (r == KEY_CODE_YES && key == KEY_BACKSPACE)) {
			from = cur - (cur > 0);
		} else if (key == CTRL('u')) {
			from = 0;
		} else if (key == CTRL('w')) {
			while (from > 0 && buf[from - 1] == L' ')
				from--;
			while (from > 0 && buf[from - 1] != L' ')
				from--;
		} else if (r == KEY_CODE_YES) {
			if (key == KEY_LEFT && cur > 0)
				from = --cur;
			else if (key == KEY_RIGHT && cur < len)
				from = ++cur;
			else if (key == KEY_DC && cur < len)
				cur++;
		} else if (iswprint(key)) {
			buf = xrealloc(buf, (len + 2) * sizeof *buf);
			wmemmove(buf + cur + 1, buf + cur, len - cur);
			buf[cur++] = (wchar_t)key;
			len++;
			continue;
		}
		wmemmove(buf + from, buf + cur, len - cur);
		len -= cur - from;
		cur = from;
	}
	curs_set(0);
	if (key == 27)
		return NULL;
	out = xcalloc(len + 1, MB_CUR_MAX);
	wcstombs(out, buf, len * MB_CUR_MAX);
	return out;
}

/* put the cursor on the first row that can be selected from i on in direction dir */
static void
moveto(List *l, long i, int dir)
{
	long n = (long)l->n;

	for (i = MAX(0, MIN(i, n - 1)); i >= 0 && i < n && l->v[i].col == ColTitle;)
		i += dir;
	if (i >= 0 && i < n)
		l->cur = (size_t)i;
}

static int
contains(const char *s, const char *part)
{
	size_t n = strlen(part);

	while (*s) {
		if (!strncasecmp(s, part, n))
			return 1;
		s++;
	}
	return !n;
}

static void
find(List *l)
{
	size_t i, k;

	for (i = 1; *search && i <= l->n; i++) {
		k = (l->cur + i) % l->n;
		if (l->v[k].col != ColTitle && contains(l->v[k].text, search)) {
			l->cur = k;
			return;
		}
	}
}

static void
draw(List *l)
{
	size_t i, h = (size_t)MAX(LINES - 2, 1);
	void *mark = memmark();

	l->top = MIN(l->top, l->cur);
	l->top = MAX(l->top, l->cur + 1 - MIN(h, l->cur + 1));
	if (l->n && l->top == 1 && l->v[0].col == ColTitle && h > 1 && l->cur < h)
		l->top = 0;
	erase();
	line(0, ColTitle, strfmt("%s\t%s", l->title ? l->title : "", l->status ? l->status : ""));
	for (i = l->top; i < l->n && i < l->top + h; i++)
		line((int)(i - l->top) + 1, i == l->cur ? ColSel : l->v[i].col, l->v[i].text);
	if (!l->n)
		line(1, ColDim, "(empty)");
	line(LINES - 1, msgcol, *msg ? msg : "? help");
	refresh();
	memfree(mark);
}

int
uilist(List *l)
{
	long cur, h;
	size_t i, n = strlen(l->was), best = (size_t)-1, dist, at = 0, w;
	char *s;
	int key;

	if (n && l->n) {
		for (i = 0; i < l->n; i++) {
			if (l->v[i].col == ColTitle || strncmp(l->v[i].text, l->was, n))
				continue;
			w = strcspn(l->v[i].text, "\t");
			if (n == sizeof l->was - 1 ? w < n : w != n)
				continue;
			dist = i > l->cur ? i - l->cur : l->cur - i;
			if (dist < best) {
				best = dist;
				at = i;
			}
		}
		if (best != (size_t)-1)
			l->cur = at;
	}
	for (;;) {
		moveto(l, (long)l->cur, 1);
		if (l->n && (l->cur >= l->n || l->v[l->cur].col == ColTitle))
			moveto(l, (long)l->n - 1, -1);
		snprintf(l->was, sizeof l->was, "%s", l->n ? l->v[MIN(l->cur, l->n - 1)].text : "");
		l->was[strcspn(l->was, "\t")] = '\0';
		draw(l);
		timeout(uitimeout);
		if ((key = getch()) == ERR) {
			nokey();
			return ERR;
		}
		if (key == KEY_RESIZE)
			continue;
		uimsg(ColNorm, "");
		cur = l->n ? (long)l->cur : 0;
		h = MAX(LINES - 2, 1);
		switch (key) {
		case 'j': case KEY_DOWN: case CTRL('n'):
			moveto(l, cur + 1, 1);
			break;
		case 'k': case KEY_UP: case CTRL('p'):
			moveto(l, cur - 1, -1);
			break;
		case CTRL('d'): case KEY_NPAGE:
			moveto(l, cur + (key == KEY_NPAGE ? h : MAX(h / 2, 1)), 1);
			break;
		case CTRL('u'): case KEY_PPAGE:
			moveto(l, cur - (key == KEY_PPAGE ? h : MAX(h / 2, 1)), -1);
			break;
		case 'g': case KEY_HOME:
			moveto(l, 0, 1);
			break;
		case 'G': case KEY_END:
			moveto(l, (long)l->n - 1, -1);
			break;
		case '/':
			if (!(s = prompt("/", NULL)))
				break;
			snprintf(search, sizeof search, "%s", s);
			/* FALLTHROUGH */
		case 'n':
			find(l);
			break;
		case '\r': case KEY_ENTER:
			return '\n';
		default:
			return key;
		}
	}
}

char *
uiprompt(const char *label, const char *init)
{
	char *s = prompt(label, init);

	if (!s)
		err("%s", "");
	return s;
}

void
uiconfirm(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int key;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	timeout(-1);
	do {
		line(LINES - 1, ColNorm, strfmt("%s [y/N]", buf));
		refresh();
		if ((key = getch()) == ERR)
			nokey();
	} while (key == KEY_RESIZE || key == ERR);
	if (key != 'y' && key != 'Y')
		err("%s", "");
}

const void *
uimenu(List *l)
{
	int key;

	while ((key = uilist(l)) != '\n' || !l->n)
		if (key == 'q' || key == 27 || key == 'h')
			err("%s", "");
	return l->v[l->cur].data;
}

void
uiinit(void)
{
	short i;

	setlocale(LC_CTYPE, ""); /* others would change how numbers are read */
	if (!isatty(0) || !isatty(1))
		err("standard input and output have to be a terminal");
	initscr();
	set_escdelay(25);
	raw();
	noecho();
	keypad(stdscr, TRUE);
	curs_set(0);
	start_color();
	use_default_colors();
	for (i = 0; i < ColLast; i++) {
		init_pair((short)(i + 1), (short)colors[i][0], (short)colors[i][1]);
		attr[i] = (chtype)colors[i][2] | (has_colors() ? COLOR_PAIR(i + 1) : 0);
	}
}

void
uiend(void)
{
	endwin();
}

void
uimsg(int col, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	msgcol = col;
}

void
uirun(const char *cmd, const char *arg)
{
	int r;

	endwin();
	r = system(strfmt("%s '%s'", cmd, strrepl(arg, "'", "'\\''")));
	refresh();
	if (r)
		err("%s failed", cmd);
}

int
uiprogress(const char *what, long done, long total)
{
	static struct timespec last;
	struct timespec now;
	void *mark;
	int key;

	timeout(0);
	while ((key = getch()) != ERR)
		if (key == 27 || key == CTRL('c'))
			return 1;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if ((now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 < 50)
		return 0;
	last = now;
	mark = memmark();
	line(LINES - 1, ColNorm, total > 0 ? strfmt("%s  %ld/%ld  %ld%%\tEsc cancels", what, done, total,
	                                            done * 100 / total) : strfmt("%s\tEsc cancels", what));
	refresh();
	memfree(mark);
	return 0;
}
