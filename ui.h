/* See LICENSE file for copyright and license details. */
/* Curses widgets. Everything handles KEY_RESIZE and multibyte text; every widget
 * is modal, except that the list calls back. Colours come from config.h. */
enum { ColNorm, ColSel, ColTitle, ColDim, ColGood, ColBad, ColLast };

void uiinit(void);
void uiend(void);       /* safe to call repeatedly / from atexit */
void uisuspend(void);   /* leave curses to run $EDITOR etc. */
void uiresume(void);

/* Scrolling list. row() must fill buf with the text of row i; '\t' in it right-aligns the
 * remainder. *col is one of the colour enums; *sel = 0 makes the row a header the cursor skips. */
typedef struct List List;
struct List {
	const char *title;  /* top bar, left */
	const char *status; /* top bar, right; may be NULL */
	const char *help;   /* bottom bar when no message is shown */
	size_t n;
	size_t cur, top;    /* kept by the list; clamped on draw */
	void (*row)(const List *l, size_t i, char *buf, size_t len, int *col, int *sel);
	void *ctx;
	char filter[64];    /* reserved for '/' search: jump to next match */
};
/* Draw and wait for a key; movement (config.h navigation keys, arrows, pgup/dn, g/G, '/', 'n')
 * is handled inside; the search keys are reserved in every list. Returns any other key, or ERR after uitimeout ms (config.h) so that callers can refresh state. */
int uilist(List *l);

void uimsg(int col, const char *fmt, ...); /* shown in the bottom bar until the next key */
/* One-line input in the bottom bar with cursor editing (left/right, home/end, ^A ^E ^U ^W, backspace, delete, UTF-8).
 * Returns malloc'd text or NULL if cancelled with Esc. init may be NULL. */
char *uiprompt(const char *label, const char *init);
int uiconfirm(const char *fmt, ...); /* y/N in the bottom bar */
/* pick one of n strings in a list; -1 on cancel. labels may contain '\t'. Typing '/' searches. */
int uimenu(const char *title, const char *const *items, size_t n, size_t cur);
void uitext(const char *title, const char *text);  /* read-only pager; q leaves */
void uilog(const char *title, const char *path);   /* pager following a growing file like tail -f; cursor at the end = follow; reads at most the last 1 MiB; strips escape sequences */
/* the progresshook: draws a bar in the bottom lines, at most ~20 times a second; polls the keyboard, returns 1 on Esc or ^C */
int uiprogress(const char *what, long done, long total);
