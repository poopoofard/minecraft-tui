/* See LICENSE file for copyright and license details. */
#include <curl/curl.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "util.h"
#include "net.h"
#include "config.h"

typedef struct {
	const char *what;
	long done;
	long total;
	int cancelled, files;
} Prog;

typedef struct {
	Dl d;
	int tries, state;
	FILE *fp;
	CURL *easy;
} Job;

enum { QUEUED, ACTIVE, DONE, FAILED };

static int netready;

int
netinit(void)
{
	if (netready)
		return 0;
	if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
		return seterr("curl_global_init failed");
	netready = 1;
	return 0;
}

void
netfree(void)
{
	if (netready) {
		curl_global_cleanup();
		netready = 0;
	}
}

static int
xferprog(void *data, curl_off_t dltotal, curl_off_t dlnow,
         curl_off_t ultotal, curl_off_t ulnow)
{
	Prog *p = data;

	if (!p->files) {
		p->done = dlnow < 0 ? 0 : (long)dlnow;
		p->total = dltotal < 0 ? 0 : (long)dltotal;
	}
	if (progress(p->what, p->done, p->total)) {
		p->cancelled = 1;
		return 1;
	}
	return 0;
}

static struct curl_slist *
easycommon(CURL *c, const char *url, const char **hdrs)
{
	struct curl_slist *sl = NULL;
	int i;

	for (i = 0; hdrs && hdrs[i]; i++) {
		sl = curl_slist_append(sl, hdrs[i]);
		if (!sl)
			die("out of memory");
	}
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
	curl_easy_setopt(c, CURLOPT_USERAGENT, useragent);
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, sl);
	curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
	return sl;
}

static char *
httpdo(const char *url, const char **hdrs, const char *post, long *status,
       size_t *len)
{
	CURL *c;
	CURLcode r;
	struct curl_slist *sl;
	FILE *f;
	char *buf = NULL;
	size_t n = 0;
	Prog p = { url, 0, 0, 0, 0 };
	long code = 0;

	if (!netready && netinit() < 0)
		return NULL;
	c = curl_easy_init();
	if (!c)
		die("curl_easy_init failed");
	f = open_memstream(&buf, &n);
	if (!f)
		die("open_memstream failed");
	sl = easycommon(c, url, hdrs);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, xferprog);
	curl_easy_setopt(c, CURLOPT_XFERINFODATA, &p);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	if (post) {
		curl_easy_setopt(c, CURLOPT_POST, 1L);
		curl_easy_setopt(c, CURLOPT_POSTFIELDS, post);
	}
	r = curl_easy_perform(c);
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
	curl_slist_free_all(sl);
	curl_easy_cleanup(c);
	fclose(f);
	if (r != CURLE_OK) {
		free(buf);
		if (p.cancelled)
			seterr("cancelled");
		else
			seterr("%s: %s", url, curl_easy_strerror(r));
		return NULL;
	}
	if (status)
		*status = code;
	else if (code >= 400) {
		free(buf);
		seterr("%s: HTTP %ld", url, code);
		return NULL;
	}
	if (len)
		*len = n;
	return buf;
}

char *
httpget(const char *url, const char **hdrs, long *status)
{
	return httpdo(url, hdrs, NULL, status, NULL);
}

char *
httppost(const char *url, const char **hdrs, const char *body, long *status)
{
	return httpdo(url, hdrs, body ? body : "", status, NULL);
}

char *
httpcached(const char *url, const char *path, long maxage)
{
	struct stat st;
	char *body;
	size_t len = 0;
	long code = 0;
	int have = stat(path, &st) == 0 && S_ISREG(st.st_mode);

	if (have && maxage > 0 && time(NULL) - st.st_mtime < maxage &&
	    (body = readfile(path, NULL)) != NULL) {
		errstr[0] = '\0';
		return body;
	}
	body = httpdo(url, NULL, NULL, &code, &len);
	if (body && code < 400 && writefile(path, body, len, 0644) == 0) {
		errstr[0] = '\0';
		return body;
	}
	if (body && code >= 400)
		seterr("%s: HTTP %ld", url, code);
	free(body);
	if (!have || !strcmp(errstr, "cancelled"))
		return NULL;
	body = readfile(path, NULL);
	if (body)
		errstr[0] = '\0';
	return body;
}

void
dladd(Dls *d, const char *url, const char *path, const char *sha1, long size,
      int exec)
{
	d->v = xrealloc(d->v, (d->n + 1) * sizeof(*d->v));
	d->v[d->n++] = (Dl){ xstrdup(url), xstrdup(path), xstrdup(sha1),
	                     size, exec };
}

void
dlfree(Dls *d)
{
	Dl *e;

	for (e = d->v; e < d->v + d->n; e++) {
		free(e->url);
		free(e->path);
		free(e->sha1);
	}
	free(d->v);
	memset(d, 0, sizeof *d);
}

static int
cmpdl(const void *a, const void *b)
{
	const Dl *x = *(const Dl * const *)a;
	const Dl *y = *(const Dl * const *)b;
	int c = strcmp(x->path, y->path);

	return c ? c : (x < y ? -1 : x > y);
}

static int
filematch(const Dl *d, const char *path, int sha1all)
{
	struct stat st;
	char hex[41];

	if (stat(path, &st) < 0 || !S_ISREG(st.st_mode))
		return 0;
	if (d->size > 0 && st.st_size != d->size)
		return 0;
	if ((sha1all || d->size <= 0) && d->sha1) {
		sha1file(path, hex);
		return hex[0] && strcasecmp(hex, d->sha1) == 0;
	}
	return 1;
}

static size_t
dlwrite(char *ptr, size_t size, size_t nmemb, void *data)
{
	Job *j = data;
	size_t n = size * nmemb;

	if ((size && nmemb > SIZE_MAX / size) ||
	    (n && fwrite(ptr, 1, n, j->fp) != n))
		return 0;
	return n;
}

static int
release(Job *j, CURLM *m)
{
	int bad;

	if (j->easy) {
		curl_multi_remove_handle(m, j->easy);
		curl_easy_cleanup(j->easy);
		j->easy = NULL;
	}
	bad = j->fp && fclose(j->fp) != 0;
	j->fp = NULL;
	return bad;
}

static int
startjob(CURLM *m, Job *j, Prog *pr)
{
	CURL *c;
	FILE *f;
	char *part;

	if (mkparent(j->d.path) < 0)
		goto bad;
	part = strfmt("%s.part", j->d.path);
	f = fopen(part, "wb");
	if (!f) {
		seterr("%s: %s: %s", j->d.url, part, strerror(errno));
		free(part);
		goto bad;
	}
	free(part);
	j->fp = f;
	c = curl_easy_init();
	if (!c)
		die("curl_easy_init failed");
	j->easy = c;
	easycommon(c, j->d.url, NULL);
	curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, dlwrite);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, j);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, xferprog);
	curl_easy_setopt(c, CURLOPT_XFERINFODATA, pr);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(c, CURLOPT_PRIVATE, j);
	if (curl_multi_add_handle(m, c) != CURLM_OK)
		die("curl_multi_add_handle failed");
	return 0;
bad:
	j->state = FAILED;
	release(j, m);
	return -1;
}

static int
verify(const Dl *d)
{
	char *part = strfmt("%s.part", d->path);
	int r = -1;

	if (!filematch(d, part, 1))
		seterr("%s: size/sha1 mismatch", d->url);
	else if (d->exec && chmod(part, 0755) < 0)
		seterr("%s: %s: %s", d->url, part, strerror(errno));
	else if (rename(part, d->path) < 0)
		seterr("%s: %s: %s", d->url, d->path, strerror(errno));
	else
		r = 0;
	free(part);
	return r;
}

static Job *
nextjob(Job *jobs, size_t n)
{
	Job *best = NULL;
	size_t i;

	for (i = 0; i < n; i++)
		if (jobs[i].state == QUEUED &&
		    (!best || jobs[i].tries < best->tries))
			best = &jobs[i];
	return best;
}

int
dlrun(Dls *d, const char *what)
{
	Dl **sp;
	Job *jobs, *j;
	CURLM *m = NULL;
	CURLMsg *msg;
	Prog pr = { NULL, 0, 0, 0, 1 };
	size_t i, n = d->n, nuniq = 0, njobs = 0;
	long done = 0;
	int active = 0, mq, running, maxc, r = -1;

	if (n == 0)
		return 0;
	if (!netready && netinit() < 0)
		return -1;
	pr.what = what;
	maxc = maxconns > 0 ? maxconns : 1;
	sp = xcalloc(n, sizeof(*sp));
	for (i = 0; i < n; i++)
		sp[i] = &d->v[i];
	qsort(sp, n, sizeof(*sp), cmpdl);
	jobs = xcalloc(n, sizeof(*jobs));
	for (i = 0; i < n;) {
		Job cur = { .d = *sp[i] };

		for (i++; i < n && !strcmp(sp[i]->path, cur.d.path); i++) {
			if (!cur.d.sha1 && sp[i]->sha1)
				cur.d.sha1 = sp[i]->sha1;
			if (cur.d.size <= 0 && sp[i]->size > 0)
				cur.d.size = sp[i]->size;
			if (sp[i]->exec)
				cur.d.exec = 1;
		}
		nuniq++;
		if (filematch(&cur.d, cur.d.path, 0)) {
			if (cur.d.exec && chmod(cur.d.path, 0755) < 0) {
				seterr("%s: %s", cur.d.path, strerror(errno));
				goto out;
			}
			done++;
		} else {
			jobs[njobs++] = cur;
		}
	}
	pr.done = done;
	pr.total = (long)nuniq;
	if (progress(pr.what, pr.done, pr.total))
		goto cancel;
	if (njobs == 0)
		goto success;
	m = curl_multi_init();
	if (!m)
		goto fail;
	curl_multi_setopt(m, CURLMOPT_PIPELINING, (long)CURLPIPE_MULTIPLEX);
	for (;;) {
		while (active < maxc && (j = nextjob(jobs, njobs)) != NULL) {
			j->tries++;
			j->state = ACTIVE;
			if (startjob(m, j, &pr) < 0) {
				if (j->tries >= 3)
					goto out;
				j->state = QUEUED;
				continue;
			}
			active++;
		}
		if (active == 0)
			break;
		if (curl_multi_perform(m, &running) != CURLM_OK)
			goto fail;
		if (pr.cancelled)
			goto cancel;
		while ((msg = curl_multi_info_read(m, &mq))) {
			void *vp;
			CURLcode res;

			if (msg->msg != CURLMSG_DONE)
				continue;
			res = msg->data.result;
			curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &vp);
			j = vp;
			active--;
			if (release(j, m) && res == CURLE_OK)
				res = CURLE_WRITE_ERROR;
			if (res != CURLE_OK) {
				j->state = FAILED;
				seterr("%s: %s", j->d.url,
				       curl_easy_strerror(res));
			}
			if (j->state != FAILED && verify(&j->d) == 0) {
				j->state = DONE;
				pr.done++;
				if (progress(pr.what, pr.done, pr.total))
					goto cancel;
				continue;
			}
			if (j->tries >= 3)
				goto out;
			j->state = QUEUED;
		}
		if (active > 0 && (active >= maxc ||
		    !nextjob(jobs, njobs)) &&
		    curl_multi_poll(m, NULL, 0, 1000, NULL) != CURLM_OK)
			goto fail;
	}
success:
	errstr[0] = '\0';
	r = 0;
	goto out;
cancel:
	seterr("cancelled");
	goto out;
fail:
	seterr("download failed");
out:
	for (i = 0; i < njobs; i++) {
		release(&jobs[i], m);
		if (r < 0 && jobs[i].state != DONE) {
			char *part = strfmt("%s.part", jobs[i].d.path);

			unlink(part);
			free(part);
		}
	}
	if (m)
		curl_multi_cleanup(m);
	free(jobs);
	free(sp);
	return r;
}
