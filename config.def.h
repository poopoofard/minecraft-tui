/* See LICENSE file for copyright and license details. */
/* Every .c file may include config.h, so everything here is static and may be unused. */
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-variable"
#endif

/* network */
static const char *metaurl     = "https://meta.prismlauncher.org/v1";
static const char *resourceurl = "https://resources.download.minecraft.net";
static const char *liburl      = "https://libraries.minecraft.net";
static const char *modrinthurl = "https://api.modrinth.com/v2";
static const char *useragent   = "minecraft-tui/" VERSION;
static const int maxconns      = 16;
static const long metamaxage   = 3600;  /* seconds before version lists are refetched */

/* Azure application (client) id used for the Microsoft login. You must register
 * your own, see README. $MCTUI_CLIENT_ID overrides it. */
static const char *msaclientid = "";

/* java */
static const int minmem        = 512;   /* MiB, instances can override */
static const int maxmem        = 4096;
static const char *jvmargs     = "";
static const int killwait      = 10;    /* seconds a killed game has to quit by itself */
static const int autojava      = 1;     /* download a matching runtime if none is installed */

/* programs; the file or directory is appended as the last argument */
static const char *opener      = "xdg-open";
static const char *editor      = "vi";  /* if $EDITOR is unset */
static const char *pager       = "less +G"; /* for logs, if $PAGER is unset */

#ifdef UICONFIG /* only seen by ui.c and main.c */
/* appearance: foreground, background (-1 = terminal default), attributes */
static const int uitimeout     = 1000;  /* ms between refreshes */
static const int colors[][3]   = {
	[ColNorm]  = { -1,          -1,         A_NORMAL },
	[ColSel]   = { -1,          -1,         A_REVERSE },
	[ColTitle] = { COLOR_BLACK, COLOR_GREEN, A_NORMAL },
	[ColDim]   = { -1,          -1,         A_DIM },
	[ColGood]  = { COLOR_GREEN, -1,         A_NORMAL },
	[ColBad]   = { COLOR_RED,   -1,         A_BOLD },
};
#endif
