/* See LICENSE file for copyright and license details. */
#include <curl/curl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mctui.h"
#include "config.h"

typedef struct {
	const char *url, *path;
	Json *j;
} Fetch;

typedef struct {
	CURLM *m;
	Dls *d;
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

/* set up a new handle, or c again, which keeps its connections open */
static CURL *
newcurl(CURL *c, const char *url, FILE *f)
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
	return c;
}

char *
http(const char *url, const char **hdrs, const char *post, long *status)
{
	static CURL *c;
	struct curl_slist *sl = NULL;
	char *buf = NULL, *body;
	size_t n = 0;
	FILE *f = open_memstream(&buf, &n);
	CURLcode r;
	long code = 0;

	c = newcurl(c, url, f);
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
	fclose(f);
	body = r == CURLE_OK ? substrdup(buf, n) : NULL;
	free(buf);
	if (cancelled)
		err("cancelled");
	if (r != CURLE_OK)
		err("%s: %s", url, curl_easy_strerror(r));
	if (!status && code >= 400)
		err("%s: HTTP %ld", url, code);
	if (status)
		*status = code;
	return body;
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

Json *
fetch(const char *url, const char *path, long maxage)
{
	Fetch f = { url, path, NULL };
	struct stat st;

	if (path && stat(path, &st) == 0 && time(NULL) - st.st_mtime < maxage)
		return jload(path);
	if (try(dofetch, &f) < 0 && (cancelled || !path || !(f.j = jload(path))))
		err("%s", errstr);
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

static int
valid(const Dl *d, const char *path, int full)
{
	void *mark = memmark();
	struct stat st;
	size_t len;
	char *buf;
	int ok = stat(path, &st) == 0 && S_ISREG(st.st_mode) && (d->size <= 0 || st.st_size == d->size);

	if (ok && d->sum && (full || d->size <= 0))
		ok = (buf = readfile(path, &len)) && !strcasecmp(hash(strlen(d->sum) == 64 ? "SHA256" : "SHA1", buf, len), d->sum);
	memfree(mark);
	return ok;
}

static void
start(CURLM *m, Dl *d)
{
	char *part = strfmt("%s.part", d->path);

	mkparent(part);
	if (!(d->fp = fopen(part, "wb")))
		syserr(part);
	d->easy = newcurl(NULL, d->url, d->fp);
	curl_easy_setopt(d->easy, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(d->easy, CURLOPT_PRIVATE, d);
	curl_multi_add_handle(m, d->easy);
}

static int
stop(CURLM *m, Dl *d)
{
	curl_multi_remove_handle(m, d->easy);
	curl_easy_cleanup(d->easy);
	d->easy = NULL;
	return fclose(d->fp);
}

static void
finish(CURLM *m, Dl *d, CURLcode res)
{
	char *part = strfmt("%s.part", d->path);

	if (stop(m, d) && res == CURLE_OK)
		res = CURLE_WRITE_ERROR;
	if (res == CURLE_OK && valid(d, part, 1)) {
		if ((d->exec && chmod(part, 0755) < 0) || rename(part, d->path) < 0) {
			unlink(part);
			err("%s: cannot create it", d->path);
		}
		done++;
	} else if (++d->tries < 3 && !cancelled) {
		start(m, d);
	} else {
		unlink(part);
		if (cancelled)
			err("cancelled");
		err("%s: %s", d->url, res == CURLE_OK ? "wrong size or checksum" : curl_easy_strerror(res));
	}
}

static void
dlloop(void *arg)
{
	Batch *b = arg;
	Dl *v = b->d->v, *d;
	CURLMsg *msg;
	size_t next = 0;
	int active = 0, n;

	while (done < total && !tick(NULL, 0, 0, 0, 0)) {
		for (; active < MAX(maxconns, 1) && next < b->d->n; next++) {
			d = &v[next];
			if (next && !strcmp(d->path, d[-1].path)) {
				total--;
			} else if (valid(d, d->path, 0)) {
				if (d->exec)
					chmod(d->path, 0755);
				total--;
			} else {
				start(b->m, d);
				active++;
			}
		}
		curl_multi_perform(b->m, &n);
		while ((msg = curl_multi_info_read(b->m, &n))) {
			curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &d);
			finish(b->m, d, msg->data.result);
			active -= !d->easy;
		}
		curl_multi_poll(b->m, NULL, 0, active ? 100 : 0, NULL);
	}
	if (cancelled)
		err("cancelled");
}

void
dlrun(Dls *d, const char *name)
{
	Batch b = { curl_multi_init(), d };
	size_t i;
	int r;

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
