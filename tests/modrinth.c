/* See LICENSE file for copyright and license details. */
#include "test.h"
#include <curl/curl.h>
#include <stdarg.h>
/* Minimal libcurl stub: answers from memory, so no test touches the network. */
#undef curl_easy_setopt
#undef curl_easy_getinfo
static int netreq;
struct E { char *url; void *f; curl_write_callback w; void *priv; long code; CURLcode res; int done, sent; struct E *next; };  struct M { struct E *h; CURLMsg msg; };
static const char *answer(const char *u, long *c) {
    *c = 200;
    if (strstr(u, "127.0.0.1:1")) return *c = 0, NULL;
    if (strstr(u, "/search")) return "{\"hits\":[{\"project_id\":\"p1\"}]}";
    if (strstr(u, "/project/gone/")) return *c = 404, "{}";
    if (strstr(u, "/project/")) return "[{\"id\":\"v2\",\"project_id\":\"proj1\",\"version_type\":\"release\",\"files\":[{\"filename\":\"x.jar\",\"url\":\"https://cdn.example/x.jar\",\"size\":0,\"hashes\":{\"sha1\":\"c2a6b03f190dfb2b4aa91f8af8d477a9bc3401dc\"}}]}]";
    return strstr(u, "/version/") ? "{\"project_id\":\"dep1\"}" : "new";
}
static void sendbody(struct E *e) {
    const char *b = answer(e->url, &e->code);
    netreq++; e->res = b ? CURLE_OK : CURLE_COULDNT_CONNECT;
    if (b && e->w) e->w((char *)b, 1, strlen(b), e->f);
    else if (b) fputs(b, e->f);
}
CURL *curl_easy_init(void) { return (CURL *)xcalloc(1, sizeof(struct E)); }
CURLcode curl_easy_setopt(CURL *c, CURLoption o, ...) {
    struct E *e = (void *)c; va_list ap; va_start(ap, o);
    if (o == CURLOPT_URL) e->url = va_arg(ap, char *);
    else if (o == CURLOPT_WRITEDATA) e->f = va_arg(ap, void *);
    else if (o == CURLOPT_WRITEFUNCTION) e->w = va_arg(ap, curl_write_callback);
    else if (o == CURLOPT_PRIVATE) e->priv = va_arg(ap, void *);
    else (void)va_arg(ap, void *);
    va_end(ap); return CURLE_OK;
}
void curl_easy_reset(CURL *c) { memset((void *)c, 0, sizeof(struct E)); }
CURLcode curl_easy_perform(CURL *c) { sendbody((void *)c); return ((struct E *)c)->res; }
void curl_easy_cleanup(CURL *c) { (void)c; }
CURLcode curl_easy_getinfo(CURL *c, CURLINFO i, ...) {
    struct E *e = (void *)c; va_list ap; va_start(ap, i);
    if (i == CURLINFO_RESPONSE_CODE) *va_arg(ap, long *) = e->code;
    else if (i == CURLINFO_PRIVATE) *va_arg(ap, void **) = e->priv;
    va_end(ap); return CURLE_OK;
}
CURLM *curl_multi_init(void) { return (CURLM *)xcalloc(1, sizeof(struct M)); }
CURLMcode curl_multi_add_handle(CURLM *m, CURL *c) { struct E *e = (void *)c; e->next = ((struct M *)m)->h; ((struct M *)m)->h = e; return CURLM_OK; }
CURLMcode curl_multi_remove_handle(CURLM *m, CURL *c) {
    struct E **p = &((struct M *)m)->h, *e = (void *)c;
    while (*p && *p != e) p = &(*p)->next;
    if (*p) *p = e->next;
    return CURLM_OK;
}
CURLMcode curl_multi_perform(CURLM *m, int *running) {
    struct E *e;
    for (e = ((struct M *)m)->h; e; e = e->next) if (!e->done) { sendbody(e); e->done = 1; }
    *running = 0; return CURLM_OK;
}
CURLMsg *curl_multi_info_read(CURLM *m, int *q) {
    struct M *mm = (void *)m; struct E *e;
    for (e = mm->h; e; e = e->next) if (e->done && !e->sent) {
        e->sent = 1; mm->msg.msg = CURLMSG_DONE; mm->msg.easy_handle = (CURL *)e; mm->msg.data.result = e->res;
        if (q) { *q = 0; } return &mm->msg;
    }
    return NULL;
}
CURLMcode curl_multi_poll(CURLM *m, struct curl_waitfd *f, unsigned int n, int t, int *num) { (void)m; (void)f; (void)n; (void)t; (void)num; return CURLM_OK; }
CURLMcode curl_multi_cleanup(CURLM *m) { (void)m; return CURLM_OK; }
static char sha0[41], *tmpbase;
static const char okdl[] = "[\"https://cdn.modrinth.com/data/a/versions/b/x.jar\"]";
static void mkfile(const char *p, const char *s) { writefile(p, s, strlen(s), 0644); }
static char *mkpack(const char *base, const char *tag, const char *idx, int ov, int evil) {
    char *src = strfmt("%s/p-%s", base, tag), *zip = strfmt("%s/%s.mrpack", base, tag);
    mkfile(strfmt("%s/modrinth.index.json", src), idx);
    if (ov) {
        mkfile(strfmt("%s/overrides/config/test.txt", src), "override\n");
        mkfile(strfmt("%s/client-overrides/options.txt", src), "client\n");
    }
    if (evil) CHECK(symlink("/etc/passwd", strfmt("%s/overrides/link", src)) == 0);
    zipdir(zip, src, NULL);
    return zip;
}
static void noinst(void) { Insts is = { 0 }; instlist(&is); CHECK(is.n == 0); }
static void cleanup(void) { if (tmpbase) rmrf(tmpbase); }
static void checkrec(const Inst *in, const char *proj, const char *file, const char *ver) {
    char *s = readfile(strfmt("%s/mctui-mods.json", in->dir), NULL);
    CHECK(s && strstr(s, strfmt("\"%s\"", proj)) &&
        strstr(s, strfmt("\"file\": \"%s\"", file)) &&
        strstr(s, strfmt("\"version\": \"%s\"", ver)) && strstr(s, "\"kind\": 0"));
}
static const Json *ver(const char *proj, const char *id, const char *file, const char *url) {
    return jparse(strfmt("{\"id\":\"%s\",\"project_id\":\"%s\",\"version_type\":\"release\",\"files\":[{\"filename\":\"%s\",\"url\":\"%s\",\"size\":0,\"hashes\":{\"sha1\":\"c2a6b03f190dfb2b4aa91f8af8d477a9bc3401dc\"}}]}", id, proj, file, url));
}
static void testinstall(const Inst *in) {
    char *p = strfmt("%s/mods/sample.jar.disabled", in->gamedir);
    char *d = strfmt("%s/mods/sample2.jar.disabled", in->gamedir);
    const char *r, *s, *keep;

    mkdirs(strfmt("%s/mods", in->gamedir));
    mkfile(p, "old");
    r = mrinstall(in, CMODS, ver("proj1", "v1", "sample.jar", "https://cdn.example/sample.jar"));
    CHECK(streq(r, "sample.jar"));
    CHECK(exists(strfmt("%s/mods/sample.jar", in->gamedir)) && !exists(p));
    checkrec(in, "proj1", "sample.jar", "v1");
    mkfile(d, "new");
    r = mrinstall(in, CMODS, ver("proj1", "v2", "sample2.jar", "https://cdn.example/sample2.jar"));
    CHECK(streq(r, "sample2.jar"));
    CHECK(!exists(strfmt("%s/mods/sample.jar", in->gamedir)) && !exists(d));
    checkrec(in, "proj1", "sample2.jar", "v2");
    CHECK(mrupdate(in, CMODS) == 0);
    /* one that fails does not keep the others from being updated */
    mkfile(strfmt("%s/mods/gone.jar", in->gamedir), "gone");
    s = strfmt("%s/mctui-mods.json", in->dir);
    keep = readfile(s, NULL);
    p = "{\"gone\":{\"file\":\"gone.jar\",\"version\":\"g1\",\"kind\":0},"
        "\"proj1\":{\"file\":\"sample2.jar\",\"version\":\"v1\",\"kind\":0}}";
    writefile(s, p, strlen(p), 0644);
    TRY(mrupdate(in, CMODS)); CHECK(failed && strstr(errstr, "1 updated, 1 failed: gone.jar: "));
    checkrec(in, "proj1", "x.jar", "v2");
    CHECK(exists(strfmt("%s/mods/gone.jar", in->gamedir)));
    rmrf(strfmt("%s/mods/gone.jar", in->gamedir)); rmrf(strfmt("%s/mods/x.jar", in->gamedir));
    writefile(s, keep, strlen(keep), 0644);
    /* same file name, new version: failure must keep old file and record */
    p = strfmt("%s/mods/replace.jar.disabled", in->gamedir);
    mkfile(p, "old");
    mrinstall(in, CMODS, ver("repl", "r1", "replace.jar", "https://cdn.example/replace.jar"));
    checkrec(in, "repl", "replace.jar", "r1");
    rmrf(p);
    p = strfmt("%s/mods/replace.jar", in->gamedir);
    mkfile(p, "old");
    TRY(mrinstall(in, CMODS, ver("repl", "r2", "replace.jar", "https://127.0.0.1:1/replace.jar"))); CHECK(failed);
    CHECK(streq(readfile(p, NULL), "old"));
    checkrec(in, "repl", "replace.jar", "r1");
    TRY(mrinstall(in, CMODS, ver("repl", "r3", "../escape.jar", "https://cdn.example/e.jar"))); CHECK(failed);
    TRY(mrinstall(in, CMODS, ver("repl", "r2", "replace.jar", "http://cdn.example/ok.jar"))); CHECK(failed);
}
int main(void) {
    static const char *const badidx[] = {
        "{\"formatVersion\":2,\"game\":\"minecraft\",\"name\":\"x\",\"dependencies\":{\"minecraft\":\"1.20.1\"},\"files\":[]}",
        "{\"formatVersion\":1,\"game\":\"minecraft\",\"name\":\"x\",\"files\":[]}",
        "{\"formatVersion\":1,\"game\":\"minecraft\",\"name\":\"x\",\"dependencies\":{\"minecraft\":\"1.20.1\"}}",
    };
    static const char valididx[] =
        "{\"formatVersion\":1,\"game\":\"minecraft\",\"name\":\"Test Pack\","
        "\"files\":[{\"path\":\"mods/server.jar\",\"env\":{\"client\":\"unsupported\"},"
        "\"downloads\":[\"https://evil.example.com/x\"],\"hashes\":{\"sha1\":\"00\"},"
        "\"fileSize\":1}],\"dependencies\":{\"minecraft\":\"1.20.1\",\"fabric-loader\":\"0.15.11\"}}";
    static const char evilidx[] = "{\"formatVersion\":1,\"game\":\"minecraft\",\"name\":\"Evil\","
        "\"files\":[],\"dependencies\":{\"minecraft\":\"1.20.1\"}}";
    static char tpl[] = "tmp/modrinthXXXXXX"; /* cleanup() needs it after main() */
    char badhex[41];
    char *base, *arch, *data, *idx;
    const Loader *fabric;
    Insts is = { 0 };
    size_t i;

    memset(sha0, '0', 40); memset(badhex, '0', 40);
    badhex[39] = 'g'; badhex[40] = 0;
    {
        struct { const char *path, *dl, *sha, *size; } badf[] = {
            { "../escape.txt", okdl, sha0, "1" }, { "/abs.jar", okdl, sha0, "1" },
            { "mods/a\\\\b.jar", okdl, sha0, "1" }, { "mods/evil.jar", "[]", sha0, "1" },
            { "mods/evil.jar", "[\"https://evil.example.com/x.jar\"]", sha0, "1" },
            { "mods/evil.jar", "[\"http://cdn.modrinth.com/x.jar\"]", sha0, "1" },
            { "mods/evil.jar", okdl, "00", "1" },
            { "mods/evil.jar", okdl, badhex, "1" }, { "mods/evil.jar", okdl, "", "1" },
        };
        mkdirs("tmp"); atexit(cleanup);
        CHECK(tmpbase = base = tempdir(tpl));
        data = strfmt("%s/data", base);
        mkdirs(data);
        initdirs(data);
        for (i = 0; i < LEN(badf); i++) {
            idx = strfmt("{\"formatVersion\":1,\"game\":\"minecraft\",\"name\":\"Bad\","
                "\"dependencies\":{\"minecraft\":\"1.20.1\"},"
                "\"files\":[{\"path\":\"%s\",\"downloads\":%s,"
                "\"hashes\":{\"sha1\":\"%s\"}%s%s}]}", badf[i].path,
                badf[i].dl, badf[i].sha, badf[i].size ? ",\"fileSize\":" : "",
                badf[i].size ? badf[i].size : "");
            arch = mkpack(base, strfmt("bf%zu", i), idx, 0, 0);
            netreq = 0;
            TRY(mrpackimport(arch)); CHECK(failed);
            CHECK(netreq == 0);
            noinst();
        }
    }
    for (i = 0; i < LEN(badidx); i++) {
        netreq = 0;
        TRY(mrpackimport(mkpack(base, strfmt("bi%zu", i), badidx[i], 0, 0))); CHECK(failed);
        CHECK(netreq == 0);
        noinst();
    }
    arch = mkpack(base, "noname", "{\"formatVersion\":1,\"game\":\"minecraft\",\"dependencies\":{\"minecraft\":\"1.20.1\"},\"files\":[]}", 0, 0);
    TRY(mrpackimport(arch)); CHECK(failed);
    noinst();
    /* failure after instcreate removes the instance again */
    TRY(mrpackimport(mkpack(base, "unzip", evilidx, 1, 1))); CHECK(failed);
    noinst();
    arch = mkpack(base, "valid", valididx, 1, 0);
    netreq = 0;
    mrpackimport(arch);
    CHECK(netreq == 0);
    instlist(&is);
    CHECK(is.n == 1 && streq(is.v[0].name, "Test Pack") && streq(is.v[0].mcver, "1.20.1"));
    fabric = loaderby("fabric");
    CHECK(fabric && is.v[0].loader == fabric && streq(is.v[0].loaderver, "0.15.11"));
    CHECK(streq(readfile(strfmt("%s/config/test.txt", is.v[0].gamedir), NULL), "override\n"));
    CHECK(streq(readfile(strfmt("%s/options.txt", is.v[0].gamedir), NULL), "client\n"));
    CHECK(!exists(strfmt("%s/mods/server.jar", is.v[0].gamedir)));
    CHECK(!exists(strfmt("%s/mctui-mods.json", is.v[0].dir)));
    testinstall(&is.v[0]);
    TRY(mrpackinstall(jparse("{\"files\":[{\"filename\":\"x.jar\","
        "\"url\":\"http://cdn.modrinth.com/x.jar\"}]}"))); CHECK(failed);
    /* a failed download or import does not leave the temporary pack behind */
    TRY(mrpackinstall(jparse("{\"files\":[{\"filename\":\"x.jar\","
        "\"url\":\"https://cdn.example/x.jar\",\"hashes\":{\"sha1\":"
        "\"c2a6b03f190dfb2b4aa91f8af8d477a9bc3401dc\"}}]}"))); CHECK(failed);
    CHECK(!exists(datapath("tmp")));
    TRY(mrpackinstall(jparse("{\"files\":[{\"filename\":\"x.jar\","
        "\"url\":\"https://127.0.0.1:1/x.jar\",\"hashes\":{\"sha1\":"
        "\"c2a6b03f190dfb2b4aa91f8af8d477a9bc3401dc\"}}]}"))); CHECK(failed);
    CHECK(!exists(datapath("tmp")));
    return 0;
}
