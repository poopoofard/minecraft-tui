/* See LICENSE file for copyright and license details. */
#include <ctype.h>
#include <curses.h>
#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>

#include "util.h"
#include "ui.h"
#define UICONFIG
#include "config.h"

struct PagerRow {
	size_t off, len;
};

struct Pager {
	const char *title, *path;
	char *buf;
	struct PagerRow *rows;
	struct stat st;
	size_t buflen, nrows, caprows;
	size_t top, searchpos;
	int lastcols, wrap, havesearch, logmode, follow;
	char query[64];
};

static int uiinited;
static int uiactive;
static attr_t uicattr[ColLast];
static char *msgtext;
static int msgcol;
static char *progwhat;
static int progvalid;
static int progrows, progcols;
static long long progms;

/* Decode one character; invalid and control characters become '?' of width 1. */
static size_t
nextwc(const char *s, size_t len, wchar_t *wc, int *w)
{
	mbstate_t st = { 0 };
	wchar_t c;
	size_t r;
	int ww;
	*wc = L'?';
	*w = 1;
	r = mbrtowc(&c, s, len, &st);
	if (r == (size_t)-2)
		return len;
	if (r == (size_t)-1 || r == 0)
		return 1;
	ww = wcwidth(c);
	if (c == '\t')
		*wc = L' ';
	if (iswcntrl(c) || ww < 0)
		return r;
	*wc = c;
	*w = ww;
	return r;
}

static int
strwidthn(const char *s, size_t len)
{
	size_t i, n;
	int w, total = 0;

	wchar_t wc;
	for (i = 0; i < len; i += n) {
		n = nextwc(s + i, len - i, &wc, &w);
		total += w;
	}
	return total;
}

static void
fillrow(int y, int col)
{
	wattrset(stdscr, uicattr[col]);
	mvwhline(stdscr, y, 0, ' ', getmaxx(stdscr));
}

static int
drawtextn(int y, int x, int maxw, const char *s, size_t len, int col)
{
	int rows, cols, end, curx, w;
	size_t i, n;

	wchar_t wc;
	getmaxyx(stdscr, rows, cols);
	if (y < 0 || y >= rows || x < 0 || x >= cols || maxw <= 0 || !s || !len)
		return x;
	end = MIN(x + maxw, cols);
	wattrset(stdscr, uicattr[col]);
	curx = x;
	for (i = 0; i < len; i += n) {
		n = nextwc(s + i, len - i, &wc, &w);
		if (w == 0) {
			if (curx > x && curx < cols)
				mvwaddnwstr(stdscr, y, curx, &wc, 1);
			continue;
		}
		if (curx + w > end)
			break;
		mvwaddnwstr(stdscr, y, curx, &wc, 1);
		curx += w;
	}
	return curx;
}

static void
drawbottom(const char *s, int col)
{
	int rows, cols;

	getmaxyx(stdscr, rows, cols);
	fillrow(rows - 1, ColNorm);
	if (s)
		drawtextn(rows - 1, 0, cols, s, strlen(s), col);
}

static void
drawtitle(int cols, const char *title, const char *status)
{
	int sw, sx;

	fillrow(0, ColTitle);
	sw = status ? strwidthn(status, strlen(status)) : 0;
	sw = MIN(sw, cols);
	sx = cols - sw;
	if (title && sx > 0)
		drawtextn(0, 0, sx, title, strlen(title), ColTitle);
	if (status)
		drawtextn(0, sx, cols - sx, status, strlen(status), ColTitle);
}

static void
copytrunc(char *dst, size_t cap, const char *src)
{
	size_t n = strlen(src);

	if (n >= cap) {
		n = cap - 1;
		while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80)
			n--;
	}
	memcpy(dst, src, n);
	dst[n] = '\0';
}

static int
chareq(int a, int b)
{
	return tolower((unsigned char)(a == '\t' ? ' ' : a)) ==
	       tolower((unsigned char)(b == '\t' ? ' ' : b));
}

static const char *
findci(const char *hay, size_t len, const char *needle)
{
	size_t i, j;

	if (!needle[0])
		return NULL;
	for (i = 0; i < len; i++) {
		for (j = 0; needle[j] && i + j < len &&
			    chareq(hay[i + j], needle[j]);
		     j++)
			;
		if (!needle[j])
			return hay + i;
	}
	return NULL;
}

static char *
vformat(const char *fmt, va_list ap)
{
	char *s;

	if (vasprintf(&s, fmt, ap) < 0)
		s = xstrdup("");
	return s;
}

void
uiinit(void)
{
	int i;

	if (uiinited && !uiactive)
		uiresume();
	if (uiinited)
		return;
	setlocale(LC_CTYPE, "");
	initscr();
	uiinited = 1;
	uiactive = 1;
	ESCDELAY = 25;
	raw();
	noecho();
	keypad(stdscr, TRUE);
	curs_set(0);
	if (has_colors()) {
		start_color();
		use_default_colors();
	}
	for (i = 0; i < ColLast; i++) {
		uicattr[i] = (attr_t)colors[i][2];
		if (has_colors() && init_pair((short)(i + 1),
					      (short)colors[i][0], (short)colors[i][1]) != ERR)
			uicattr[i] |= (attr_t)COLOR_PAIR(i + 1);
	}
	define_key("\033[A", KEY_UP);
	define_key("\033[B", KEY_DOWN);
	define_key("\033[C", KEY_RIGHT);
	define_key("\033[D", KEY_LEFT);
	define_key("\033[H", KEY_HOME);
	define_key("\033[F", KEY_END);
	define_key("\033[1~", KEY_HOME);
	define_key("\033[4~", KEY_END);
	/* pasting: swallow the brackets, an unmapped one would act as Esc */
	define_key("\033[200~", KEY_F(13));
	define_key("\033[201~", KEY_F(14));
	timeout(-1);
}

void
uiend(void)
{
	if (uiinited && uiactive)
		endwin();
	uiinited = uiactive = 0;
	free(msgtext);
	msgtext = NULL;
	free(progwhat);
	progwhat = NULL;
	progvalid = 0;
}

void
uisuspend(void)
{
	if (!uiactive)
		return;
	endwin();
	uiactive = 0;
}

void
uiresume(void)
{
	if (!uiinited || uiactive)
		return;
	reset_prog_mode();
	keypad(stdscr, TRUE);
	curs_set(0);
	refresh();
	uiactive = 1;
}

void
uimsg(int col, const char *fmt, ...)
{
	va_list ap;
	char *s;
	va_start(ap, fmt);
	s = vformat(fmt, ap);
	va_end(ap);
	free(msgtext);
	msgtext = s;
	msgcol = col;
	if (!uiactive)
		return;
	drawbottom(msgtext, msgcol);
	refresh();
}

static int
listrow(List *l, size_t i, char *buf, size_t len, int *col)
{
	int sel = 1;

	buf[0] = '\0';
	*col = ColNorm;
	l->row(l, i, buf, len, col, &sel);
	buf[len - 1] = '\0';
	return sel;
}

static int
findsel(List *l, size_t from, int dir, size_t *out, char *buf, size_t bufsz)
{
	size_t i;
	int col;

	if (l->n == 0 || from >= l->n)
		return 0;
	for (i = from;; i += dir) {
		if (listrow(l, i, buf, bufsz, &col)) {
			*out = i;
			return 1;
		}
		if (dir > 0 ? i + 1 >= l->n : i == 0)
			break;
	}
	return 0;
}

static void
listmove(List *l, int dir, size_t steps, char *buf, size_t bufsz)
{
	size_t out, i;

	for (i = 0; i < steps; i++) {
		if (dir < 0 && l->cur == 0)
			break;
		if (!findsel(l, dir > 0 ? l->cur + 1 : l->cur - 1, dir,
			     &out, buf, bufsz))
			break;
		l->cur = out;
	}
}

static int
listfind(List *l, char *buf, size_t bufsz, size_t *out)
{
	size_t i, idx, from;
	int col;

	if (l->n == 0 || !l->filter[0])
		return 0;
	from = (l->cur + 1) % l->n;
	for (i = 0; i < l->n; i++) {
		idx = (from + i) % l->n;
		if (listrow(l, idx, buf, bufsz, &col) &&
		    findci(buf, strlen(buf), l->filter)) {
			*out = idx;
			return 1;
		}
	}
	return 0;
}

int
uilist(List *l)
{
	char buf[4096];
	const char *tab;
	char *q;
	size_t out, i, rlen;
	int old, key, rows, cols, h, y, col, sel, rightw, rx;

	if (!uiactive)
		return ERR;
	old = wgetdelay(stdscr);
	for (;;) {
		getmaxyx(stdscr, rows, cols);
		erase();
		drawtitle(cols, l->title, l->status);
		if (rows > 1)
			drawbottom(msgtext ? msgtext : l->help,
				   msgtext ? msgcol : ColNorm);
		h = MAX(rows - 2, 0);
		if (l->n == 0) {
			l->cur = l->top = 0;
		} else {
			l->cur = MIN(l->cur, l->n - 1);
			if (!listrow(l, l->cur, buf, sizeof buf, &col)) {
				if (findsel(l, l->cur + 1, 1, &out, buf, sizeof buf))
					l->cur = out;
				else if (l->cur > 0 &&
					 findsel(l, l->cur - 1, -1, &out, buf,
						 sizeof buf))
					l->cur = out;
			}
			if (h <= 0) {
				l->top = 0;
			} else {
				l->top = MIN(l->top,
					     l->n > (size_t)h ? l->n - (size_t)h : 0);
				if (l->cur < l->top)
					l->top = l->cur;
				else if (l->cur >= l->top + (size_t)h)
					l->top = l->cur - (size_t)h + 1;
			}
		}
		if (h > 0) {
			if (l->n == 0)
				drawtextn(1, 0, cols, "(empty)", 7, ColDim);
			else
				for (y = 0; y < h; y++) {
					i = l->top + (size_t)y;
					if (i >= l->n)
						break;
					sel = listrow(l, i, buf, sizeof buf, &col);
					if (sel && i == l->cur)
						col = ColSel;
					fillrow(1 + y, col);
					tab = strchr(buf, '\t');
					if (!tab) {
						drawtextn(1 + y, 0, cols, buf,
							  strlen(buf), col);
						continue;
					}
					rlen = strlen(tab + 1);
					rightw = strwidthn(tab + 1, rlen);
					rx = MAX(cols - rightw, MIN(cols / 2,
						 strwidthn(buf, (size_t)(tab - buf)) + 2));
					if (rx > 0)
						drawtextn(1 + y, 0, rx, buf,
							  (size_t)(tab - buf), col);
					drawtextn(1 + y, rx, cols - rx, tab + 1,
						  rlen, col);
				}
		}
		refresh();
		timeout(uitimeout);
		key = getch();
		if (key == ERR)
			break;
		if (key == KEY_RESIZE)
			continue;
		free(msgtext);
		msgtext = NULL;
		if (key == 'j' || key == KEY_DOWN || key == 14)
			listmove(l, 1, 1, buf, sizeof buf);
		else if (key == 'k' || key == KEY_UP || key == 16)
			listmove(l, -1, 1, buf, sizeof buf);
		else if (key == 4)
			listmove(l, 1, h > 1 ? (size_t)h / 2 : 1, buf, sizeof buf);
		else if (key == 21)
			listmove(l, -1, h > 1 ? (size_t)h / 2 : 1, buf, sizeof buf);
		else if (key == KEY_NPAGE)
			listmove(l, 1, h > 0 ? (size_t)h : 1, buf, sizeof buf);
		else if (key == KEY_PPAGE)
			listmove(l, -1, h > 0 ? (size_t)h : 1, buf, sizeof buf);
		else if (key == 'g' || key == KEY_HOME) {
			l->top = 0;
			if (findsel(l, 0, 1, &out, buf, sizeof buf))
				l->cur = out;
		} else if (key == 'G' || key == KEY_END) {
			if (l->n) {
				l->top = l->n;
				if (findsel(l, l->n - 1, -1, &out, buf, sizeof buf))
					l->cur = out;
			}
		} else if (key == '/') {
			q = uiprompt("/", NULL);
			if (q) {
				if (*q) {
					copytrunc(l->filter, sizeof l->filter, q);
					if (listfind(l, buf, sizeof buf, &out))
						l->cur = out;
				}
				free(q);
			}
		} else if (key == 'n') {
			if (listfind(l, buf, sizeof buf, &out))
				l->cur = out;
		} else
			break;
	}
	timeout(old);
	return key;
}

static void
delspan(char *buf, size_t *len, size_t *cur, size_t from, size_t to)
{
	memmove(buf + from, buf + to, *len - to + 1);
	*len -= to - from;
	*cur = from;
}

static size_t
utf8step(const char *s, size_t len, size_t i, int dir)
{
	while (i > 0 && i < len && ((unsigned char)s[i] & 0xC0) == 0x80)
		i += dir;
	return i;
}

char *
uiprompt(const char *label, const char *init)
{
	char *buf, *ret;
	size_t len, cap, cur, a, b, n, labellen, start, used, totalw, limit;
	int old, key, cols, lw, avail, cw, y;

	wchar_t wc;
	if (!uiactive)
		return NULL;
	labellen = strlen(label);
	n = init ? strlen(init) : 0;
	cap = n + 32;
	buf = xcalloc(cap, 1);
	if (n)
		memcpy(buf, init, n);
	len = cur = n;
	old = wgetdelay(stdscr);
	curs_set(1);
	ret = NULL;
	for (;;) {
		cols = getmaxx(stdscr);
		y = getmaxy(stdscr) - 1;
		fillrow(y, ColNorm);
		lw = MIN(strwidthn(label, labellen), cols - 1);
		avail = cols - lw;
		drawtextn(y, 0, lw, label, labellen, ColNorm);
		totalw = strwidthn(buf, cur);
		limit = avail - 1;
		start = 0;
		while (start < cur && totalw > limit) {
			used = nextwc(buf + start, cur - start, &wc, &cw);
			start += used;
			totalw -= cw;
		}
		drawtextn(y, lw, avail, buf + start, len - start, ColNorm);
		wmove(stdscr, y, lw + (int)totalw);
		refresh();
		timeout(-1);
		key = getch();
		if (key == ERR || key == KEY_RESIZE)
			continue;
		if (key == 27)
			break;
		if (key == '\n' || key == '\r' || key == KEY_ENTER) {
			ret = buf;
			buf = NULL;
			break;
		}
		switch (key) {
		case KEY_LEFT:
			if (cur > 0)
				cur = utf8step(buf, len, cur - 1, -1);
			break;
		case KEY_RIGHT:
			if (cur < len)
				cur = utf8step(buf, len, cur + 1, 1);
			break;
		case KEY_HOME:
		case 1:
			cur = 0;
			break;
		case KEY_END:
		case 5:
			cur = len;
			break;
		case KEY_BACKSPACE:
		case 127:
		case 8:
			if (cur > 0) {
				a = utf8step(buf, len, cur - 1, -1);
				delspan(buf, &len, &cur, a, cur);
			}
			break;
		case KEY_DC:
			if (cur < len) {
				b = utf8step(buf, len, cur + 1, 1);
				delspan(buf, &len, &cur, cur, b);
			}
			break;
		case 21:
			if (cur > 0)
				delspan(buf, &len, &cur, 0, cur);
			break;
		case 23:
			if (cur > 0) {
				a = cur;
				while (a > 0 && isspace((unsigned char)buf[a - 1]))
					a--;
				while (a > 0 && !isspace((unsigned char)buf[a - 1]))
					a--;
				delspan(buf, &len, &cur, a, cur);
			}
			break;
		default:
			if (key >= 32 && key <= 255) {
				if (len + 2 > cap)
					buf = xrealloc(buf, cap *= 2);
				memmove(buf + cur + 1, buf + cur, len - cur + 1);
				buf[cur++] = (char)key;
				len++;
			}
			break;
		}
	}
	curs_set(0);
	timeout(old);
	free(buf);
	return ret;
}

int
uiconfirm(const char *fmt, ...)
{
	va_list ap;
	char *msg, *line;
	int key, old, ret;
	if (!uiactive)
		return 0;
	va_start(ap, fmt);
	msg = vformat(fmt, ap);
	va_end(ap);
	line = strfmt("%s [y/N]", msg);
	free(msg);
	old = wgetdelay(stdscr);
	timeout(-1);
	ret = 0;
	for (;;) {
		drawbottom(line, ColNorm);
		refresh();
		key = getch();
		if (key == ERR || key == KEY_RESIZE)
			continue;
		ret = key == 'y' || key == 'Y';
		break;
	}
	timeout(old);
	free(line);
	return ret;
}

static void
menurowe(const List *l, size_t i, char *buf, size_t len, int *col, int *sel)
{
	const char *const *items = l->ctx;

	*col = ColNorm;
	*sel = 1;
	copytrunc(buf, len, items[i]);
}

int
uimenu(const char *title, const char *const *items, size_t n, size_t cur)
{
	List l = {
		.title = title,
		.help = "Enter select  / search  q cancel",
		.n = n,
		.cur = cur,
		.row = menurowe,
		.ctx = (void *)items,
	};
	int key;

	if (!items || n == 0 || !uiactive)
		return -1;
	for (;;) {
		key = uilist(&l);
		if (key == '\n' || key == '\r' || key == KEY_ENTER || key == 'l')
			return (int)l.cur;
		if (key == 'q' || key == 27 || key == 'h')
			return -1;
	}
}

static void
pager_freecontent(struct Pager *p)
{
	free(p->buf);
	p->buf = NULL;
	p->buflen = 0;
	p->nrows = 0;
	p->lastcols = 0;
}

static void
pager_layout(struct Pager *p, int cols)
{
	size_t i, start, used;
	int w, cw;

	wchar_t wc;
	p->nrows = 0;
	i = 0;
	while (i < p->buflen) {
		start = i;
		w = 0;
		while (i < p->buflen && p->buf[i] != '\n') {
			if (!p->wrap) {
				i++;
				continue;
			}
			used = nextwc(p->buf + i, p->buflen - i, &wc, &cw);
			if (w > 0 && w + cw > cols)
				break;
			w += cw;
			i += used;
		}
		if (p->nrows == p->caprows) {
			p->caprows = p->caprows ? p->caprows * 2 : 256;
			p->rows = xrealloc(p->rows, p->caprows * sizeof *p->rows);
		}
		p->rows[p->nrows++] = (struct PagerRow){ start, i - start };
		if (i < p->buflen && p->buf[i] == '\n')
			i++;
	}
	p->lastcols = cols;
}

static const char pagerhelp[] =
    "j/k scroll  ^D/^U half  g/G top/end  / search  n next  w wrap  "
    "q quit";

/* Remove ANSI escapes and CRs from log data; returns the new length. */
static size_t
sanitize(char *s, size_t len)
{
	char *start = s, *o = s, *e = s + len;
	unsigned char c;

	while (s < e) {
		c = (unsigned char)*s++;
		if (c == 0x1b) {
			if (s >= e)
				break;
			c = (unsigned char)*s;
			if (c == '[') {
				s++;
				while (s < e && *s != '\n' &&
				       ((unsigned char)*s < 0x40 ||
					(unsigned char)*s > 0x7e))
					s++;
				if (s < e && *s != '\n')
					s++;
			} else if (c == ']') {
				s++;
				while (s < e && *s != '\n') {
					if (*s == 0x07) {
						s++;
						break;
					}
					if (*s == 0x1b && s + 1 < e && s[1] == '\\') {
						s += 2;
						break;
					}
					s++;
				}
			} else if (c != '\n') {
				s++;
			}
			continue;
		}
		if (c != '\r')
			*o++ = c ? (char)c : '?';
	}
	*o = '\0';
	return (size_t)(o - start);
}

static void
pager_logpoll(struct Pager *p)
{
	struct stat st;
	FILE *f;
	char *buf, *nl;
	off_t off;
	size_t want, got, skip;

	f = fopen(p->path, "rb");
	if (!f || fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
		if (f)
			fclose(f);
		if (p->buf) {
			pager_freecontent(p);
			p->havesearch = 0;
		}
		return;
	}
	if (p->buf && p->st.st_dev == st.st_dev &&
	    p->st.st_ino == st.st_ino && p->st.st_size == st.st_size &&
	    p->st.st_mtime == st.st_mtime &&
	    p->st.st_mtim.tv_nsec == st.st_mtim.tv_nsec) {
		fclose(f);
		return;
	}
	off = st.st_size > 1048576 ? st.st_size - 1048576 : 0;
	want = (size_t)(st.st_size - off);
	buf = xcalloc(want + 1, 1);
	fseeko(f, off, SEEK_SET);
	got = fread(buf, 1, want, f);
	fclose(f);
	if (off > 0) {
		nl = memchr(buf, '\n', got);
		if (nl) {
			skip = (size_t)(nl - buf) + 1;
			memmove(buf, buf + skip, got - skip);
			got -= skip;
		}
	}
	got = sanitize(buf, got);
	pager_freecontent(p);
	p->buf = buf;
	p->buflen = got;
	if (got == 0 || p->searchpos >= got)
		p->havesearch = 0;
	p->st = st;
}

static void
pager_search(struct Pager *p, int next)
{
	int rows, cols, h;
	size_t pos, begin, limit, len, r, max_top;
	const char *nl, *hit;

	if (p->buflen == 0)
		return;
	getmaxyx(stdscr, rows, cols);
	if (p->lastcols != cols)
		pager_layout(p, cols);
	if (next && p->havesearch)
		pos = p->searchpos;
	else {
		pos = p->top < p->nrows ? p->rows[p->top].off : 0;
		while (pos > 0 && p->buf[pos - 1] != '\n')
			pos--;
	}
	nl = memchr(p->buf + pos, '\n', p->buflen - pos);
	pos = nl ? (size_t)(nl - p->buf) + 1 : 0;
	if (pos >= p->buflen)
		pos = 0;
	begin = pos;
	limit = p->buflen;
	for (;;) {
		nl = memchr(p->buf + pos, '\n', p->buflen - pos);
		len = (nl ? (size_t)(nl - p->buf) : p->buflen) - pos;
		hit = findci(p->buf + pos, len, p->query);
		if (hit)
			break;
		pos = nl ? (size_t)(nl - p->buf) + 1 : p->buflen;
		if (pos < limit)
			continue;
		if (limit == begin || begin == 0)
			return;
		pos = 0;
		limit = begin;
	}
	r = 0;
	while (p->rows[r].off < pos)
		r++;
	while (r + 1 < p->nrows && p->rows[r + 1].off <= (size_t)(hit - p->buf))
		r++;
	p->searchpos = pos;
	p->havesearch = 1;
	h = MAX(rows - 2, 0);
	max_top = p->nrows > (size_t)h ? p->nrows - (size_t)h : 0;
	p->top = MIN(r, max_top);
	p->follow = p->logmode && p->top >= max_top;
}

static void
pager_run(struct Pager *p)
{
	char *q;
	int old, key, rows, cols, h, y, wait;
	size_t max_top, step, page;
	struct PagerRow *r;

	old = wgetdelay(stdscr);
	for (;;) {
		if (p->logmode)
			pager_logpoll(p);
		wait = p->logmode ? MIN(uitimeout, 100) : (uitimeout > 0 ? uitimeout : -1);
		getmaxyx(stdscr, rows, cols);
		if (p->lastcols != cols)
			pager_layout(p, cols);
		h = MAX(rows - 2, 0);
		max_top = p->nrows > (size_t)h ? p->nrows - (size_t)h : 0;
		p->top = p->logmode && p->follow ? max_top : MIN(p->top, max_top);
		p->follow = p->logmode && p->top >= max_top;
		erase();
		drawtitle(cols, p->title, NULL);
		if (rows > 1)
			drawbottom(pagerhelp, ColNorm);
		if (h > 0) {
			if (p->nrows == 0)
				drawtextn(1, 0, cols, "(empty)", 7, ColDim);
			else {
				r = p->rows + p->top;
				for (y = 0; y < h && r < p->rows + p->nrows;
				     y++, r++) {
					fillrow(1 + y, ColNorm);
					drawtextn(1 + y, 0, cols,
						  p->buf + r->off, r->len, ColNorm);
				}
			}
		}
		refresh();
		timeout(wait);
		key = getch();
		if (key == ERR || key == KEY_RESIZE)
			continue;
		if (key == 'q' || key == 27)
			break;
		step = h > 1 ? (size_t)h / 2 : 1;
		page = h > 0 ? (size_t)h : 1;
		if (key == 'j' || key == KEY_DOWN || key == 14)
			p->top = MIN(p->top + 1, max_top);
		else if (key == 'k' || key == KEY_UP || key == 16)
			p->top = p->top > 0 ? p->top - 1 : 0;
		else if (key == 4)
			p->top = MIN(p->top + step, max_top);
		else if (key == 21)
			p->top = p->top > step ? p->top - step : 0;
		else if (key == KEY_NPAGE)
			p->top = MIN(p->top + page, max_top);
		else if (key == KEY_PPAGE)
			p->top = p->top > page ? p->top - page : 0;
		else if (key == 'g' || key == KEY_HOME)
			p->top = 0;
		else if (key == 'G' || key == KEY_END)
			p->top = max_top;
		else if (key == 'w') {
			p->wrap = !p->wrap;
			p->lastcols = 0;
			continue;
		} else if (key == '/') {
			q = uiprompt("/", NULL);
			if (q) {
				if (*q) {
					copytrunc(p->query, sizeof p->query, q);
					p->havesearch = 0;
					pager_search(p, 0);
				}
				free(q);
			}
			continue;
		} else if (key == 'n') {
			if (p->query[0])
				pager_search(p, 1);
			continue;
		} else
			continue;
		p->follow = p->logmode && p->top >= max_top;
	}
	timeout(old);
}

static void
pager_show(const char *title, const char *text, const char *path)
{
	struct Pager p = {
		.title = title,
		.path = path,
		.wrap = 1,
		.logmode = path != NULL,
		.follow = path != NULL,
	};

	if (!path) {
		p.buf = xstrdup(text ? text : "");
		p.buflen = strlen(p.buf);
	}
	pager_run(&p);
	pager_freecontent(&p);
	free(p.rows);
}

void
uitext(const char *title, const char *text)
{
	if (uiactive)
		pager_show(title, text, NULL);
}

void
uilog(const char *title, const char *path)
{
	if (uiactive)
		pager_show(title, NULL, path ? path : "");
}

static long long
nowms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int
uiprogress(const char *what, long done, long total)
{
	int key, rows, cols, old, cancel = 0, resize = 0;
	int prew, sufw, bar, pct;
	long long now;
	char *pre, *suf;
	size_t plen, slen;
	double frac;

	if (!uiactive)
		return 0;
	old = wgetdelay(stdscr);
	timeout(0);
	while ((key = getch()) != ERR) {
		cancel |= key == 27 || key == 3;
		resize |= key == KEY_RESIZE;
	}
	timeout(old);
	if (cancel)
		return 1;
	getmaxyx(stdscr, rows, cols);
	now = nowms();
	if (!resize && rows == progrows && cols == progcols &&
	    done != total && progvalid && strcmp(progwhat, what) == 0 &&
	    now - progms < 50)
		return 0;
	frac = total > 0 ? MIN(1.0, MAX(0.0, (double)done / (double)total)) : 0;
	pct = (int)(frac * 100.0);
	pre = strfmt("%s  %ld/%ld  [", what, done, total);
	suf = strfmt("] %d%%  (esc cancels)", pct);
	plen = strlen(pre);
	slen = strlen(suf);
	prew = strwidthn(pre, plen);
	sufw = strwidthn(suf, slen);
	bar = MAX(0, MIN(10, cols - prew - sufw));
	fillrow(rows - 1, ColNorm);
	drawtextn(rows - 1, 0, cols, pre, plen, ColNorm);
	if (prew <= cols) {
		mvwhline(stdscr, rows - 1, prew, '#', bar * pct / 100);
		mvwhline(stdscr, rows - 1, prew + bar * pct / 100, ' ',
			 bar - bar * pct / 100);
		drawtextn(rows - 1, prew + bar, cols - prew - bar, suf, slen, ColNorm);
	}
	refresh();
	free(pre);
	free(suf);
	free(progwhat);
	progwhat = xstrdup(what);
	progvalid = 1;
	progrows = rows;
	progcols = cols;
	progms = now;
	return 0;
}
