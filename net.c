/* See LICENSE file for copyright and license details. */
#include <curl/curl.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mctui.h"
#include "config.h"

typedef struct {
	const char *url, *path;
	Json *j;
} Fetch;

typedef struct {
	Buf buf;
	const char *p; /* n more bytes for it */
	size_t n;
	int bad;
} Body;

typedef struct {
	CURLM *m;
	Dls *d;
	Dl **wait;    /* files waiting for another try */
	long *waitat; /* and when (ms) */
	size_t nwait;
} Batch;

int (*progress)(const char *what, long done, long total);
static const char *what; /* and how much of it has been done */
static long done, total;
static int files, cancelled;

static int
tick(void *data, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
	if (!files) {
		done = (long)dlnow;
		total = (long)dltotal;
	}
	return cancelled |= progress && progress(what, done, total);
}

static void
append(void *arg)
{
	Body *b = arg;

	bufadd(&b->buf, b->p, b->n);
}

/* err() must not jump out of curl */
static size_t
receive(char *p, size_t size, size_t n, void *arg)
{
	Body *b = arg;

	b->p = p;
	b->n = size * n;
	if (try(append, b) < 0) {
		b->bad = 1;
		return 0;
	}
	return b->n;
}

static long
nowms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* set up a new handle, or c again, which keeps its connections open */
static CURL *
newcurl(CURL *c, const char *url, void *f)
{
	if (!f || (!c && !(c = curl_easy_init())))
		err("out of memory");
	curl_easy_reset(c);
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
	curl_easy_setopt(c, CURLOPT_USERAGENT, useragent);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, tick);
	curl_easy_setopt(c, CURLOPT_PIPEWAIT, 1L);
	return c;
}

char *
http(const char *url, const char **hdrs, const char *post, long *status)
{
	static CURL *c;
	struct curl_slist *sl = NULL;
	Body body = { 0 };
	CURLcode r;
	long code = 0;

	bufadd(&body.buf, "", 0); /* it may stay empty */
	c = newcurl(c, url, &body);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, receive);
	what = url;
	files = cancelled = 0;
	for (; hdrs && *hdrs; hdrs++)
		sl = curl_slist_append(sl, *hdrs);
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, sl);
	if (post)
		curl_easy_setopt(c, CURLOPT_POSTFIELDS, post);
	r = curl_easy_perform(c);
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
	curl_slist_free_all(sl);
	if (cancelled)
		err("cancelled");
	if (r != CURLE_OK) {
		if (body.bad)
			err("%s", errstr);
		err("%s: %s", url, curl_easy_strerror(r));
	}
	if (!status && code >= 400)
		err("%s: HTTP %ld", url, code);
	if (status)
		*status = code;
	return body.buf.v;
}

static void
dofetch(void *arg)
{
	Fetch *f = arg;
	char *body = http(f->url, NULL, NULL, NULL);

	f->j = jparse(body);
	if (f->path)
		writefile(f->path, body, strlen(body), 0644);
}

static void
loadcache(void *arg)
{
	Fetch *f = arg;

	f->j = jload(f->path);
}

Json *
fetch(const char *url, const char *path, long maxage)
{
	Fetch f = { url, path, NULL };
	struct stat st;
	char e[sizeof errstr];

	if (path && stat(path, &st) == 0 && time(NULL) - st.st_mtime < maxage) {
		if (try(loadcache, &f) == 0 && f.j)
			return f.j;
		f.j = NULL;
	}
	if (try(dofetch, &f) < 0) {
		if (cancelled || !path)
			err("%s", errstr);
		strcpy(e, errstr);
		if (try(loadcache, &f) < 0 || !f.j)
			err("%s", e);
	}
	return f.j;
}

void
dladd(Dls *d, const char *url, const char *path, const char *sum, long size, int exec)
{
	if ((d->n & (d->n + 1)) == 0)
		d->v = xrealloc(d->v, (d->n + 1) * 2 * sizeof *d->v);
	d->v[d->n++] = (Dl){ .url = url, .path = path, .sum = sum, .size = size, .exec = exec };
}

static int
dlcmp(const void *a, const void *b)
{
	const Dl *x = a, *y = b;
	int r = strcmp(x->path, y->path);

	return r ? r : !x->sum - !y->sum; /* of duplicates use the one that can be checked */
}

typedef struct {
	const char *alg, *path, *sum;
} Hash;

static void
dohash(void *arg)
{
	Hash *h = arg;

	h->sum = hashfile(h->alg, h->path);
}

static int
valid(const Dl *d, const char *path, int full)
{
	struct stat st;
	Hash h;
	void *mark;
	int ok = stat(path, &st) == 0 && S_ISREG(st.st_mode) && (d->size <= 0 || st.st_size == d->size);

	if (ok && d->sum && (full || d->size <= 0)) {
		h.alg = strlen(d->sum) == 64 ? "SHA256" : "SHA1";
		h.path = path;
		h.sum = NULL;
		mark = memmark();
		ok = try(dohash, &h) == 0 && h.sum && !strcasecmp(h.sum, d->sum);
		memfree(mark);
	}
	return ok;
}

static void
start(CURLM *m, Dl *d)
{
	char *part = strfmt("%s.part", d->path);

	mkparent(part);
	if (!(d->fp = fopen(part, "wb")))
		syserr(part);
	if (!(d->easy = curl_easy_init())) {
		fclose(d->fp);
		d->fp = NULL;
		unlink(part);
		err("out of memory");
	}
	newcurl(d->easy, d->url, d->fp);
	curl_easy_setopt(d->easy, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(d->easy, CURLOPT_PRIVATE, d);
	curl_multi_add_handle(m, d->easy);
}

static int
stop(CURLM *m, Dl *d)
{
	int r;

	curl_multi_remove_handle(m, d->easy);
	curl_easy_cleanup(d->easy);
	d->easy = NULL;
	r = fclose(d->fp);
	d->fp = NULL;
	return r;
}

static void
finish(Batch *b, Dl *d, CURLcode res)
{
	char *part = strfmt("%s.part", d->path);
	long code = 0;
	int retry;

	if (res == CURLE_HTTP_RETURNED_ERROR)
		curl_easy_getinfo(d->easy, CURLINFO_RESPONSE_CODE, &code);
	if (stop(b->m, d) && res == CURLE_OK)
		res = CURLE_WRITE_ERROR;
	retry = res != CURLE_HTTP_RETURNED_ERROR || code == 408 || code == 429 ||
	        code < 400 || code >= 500;
	if (res == CURLE_OK && valid(d, part, 1)) {
		if ((d->exec && chmod(part, 0755) < 0) || rename(part, d->path) < 0) {
			unlink(part);
			err("%s: cannot create it", d->path);
		}
		done++;
	} else if (retry && ++d->tries < 3 && !cancelled) {
		unlink(part);
		if ((b->nwait & (b->nwait + 1)) == 0) {
			b->wait = xrealloc(b->wait, (b->nwait + 1) * 2 * sizeof *b->wait);
			b->waitat = xrealloc(b->waitat, (b->nwait + 1) * 2 * sizeof *b->waitat);
		}
		b->wait[b->nwait] = d;
		b->waitat[b->nwait++] = nowms() + 200 * d->tries;
	} else {
		unlink(part);
		if (cancelled)
			err("cancelled");
		if (res == CURLE_HTTP_RETURNED_ERROR)
			err("%s: HTTP %ld", d->url, code);
		err("%s: %s", d->url, res == CURLE_OK ? "wrong size or checksum" : curl_easy_strerror(res));
	}
}

static void
dlloop(void *arg)
{
	Batch *b = arg;
	Dl *v = b->d->v, *d, *k;
	CURLMsg *msg;
	char *skip;
	size_t next = 0, i;
	long now;
	int active = 0, n;

	if (!b->d->n)
		return;
	/* merge duplicates and count the files already present before the first progress call */
	skip = xcalloc(b->d->n, 1);
	done = total = 0;
	for (i = 0; i < b->d->n; ) {
		k = &v[i];
		total++;
		for (i++; i < b->d->n && !strcmp(v[i].path, k->path); i++) {
			if (!k->sum && v[i].sum)
				k->sum = v[i].sum;
			if (k->size <= 0 && v[i].size > 0)
				k->size = v[i].size;
			if (v[i].exec)
				k->exec = 1;
			skip[i] = 1;
		}
		if (valid(k, k->path, 0)) {
			if (k->exec)
				chmod(k->path, 0755);
			skip[k - v] = 1;
			done++;
		}
	}
	while (!cancelled) {
		now = nowms();
		for (i = 0; i < b->nwait && active < MAX(maxconns, 1); ) {
			if (b->waitat[i] <= now) {
				start(b->m, b->wait[i]);
				active++;
				b->wait[i] = b->wait[--b->nwait];
				b->waitat[i] = b->waitat[b->nwait];
			} else {
				i++;
			}
		}
		for (; active < MAX(maxconns, 1) && next < b->d->n; next++) {
			if (skip[next])
				continue;
			d = &v[next];
			start(b->m, d);
			active++;
		}
		curl_multi_perform(b->m, &n);
		while ((msg = curl_multi_info_read(b->m, &n))) {
			curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &d);
			finish(b, d, msg->data.result);
			active -= !d->easy;
		}
		if (tick(NULL, 0, 0, 0, 0) || done >= total)
			break;
		curl_multi_poll(b->m, NULL, 0, active || b->nwait ? 100 : 0, NULL);
	}
	if (cancelled)
		err("cancelled");
}

void
dlrun(Dls *d, const char *name)
{
	Batch b = { curl_multi_init(), d, NULL, NULL, 0 };
	size_t i;
	int r;

	if (!b.m)
		err("out of memory");
	what = name;
	files = 1;
	done = cancelled = 0;
	total = (long)d->n;
	if (d->n)
		qsort(d->v, d->n, sizeof *d->v, dlcmp);
	r = try(dlloop, &b);
	for (i = 0; i < d->n; i++)
		if (d->v[i].easy) {
			stop(b.m, &d->v[i]);
			unlink(strfmt("%s.part", d->v[i].path));
		}
	curl_multi_cleanup(b.m);
	if (r < 0)
		err("%s", errstr);
}
