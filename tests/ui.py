#!/usr/bin/env python3
"""PTY-driven screen tests for ui.c using a small C driver."""
import fcntl, os, pty, select, shutil, signal, struct, subprocess, tempfile, termios, time, unicodedata

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DRIVER = r'''
#include <curses.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "mctui.h"
static Row rows[64]; static size_t nrows; static char buf[64][512];
static const int ids[3] = {0, 1, 2}; static Row mrows[3];
static char *pres; static int pok, cok; static const void *mres;
static void addr(const char *s, int col) {
	snprintf(buf[nrows], sizeof buf[nrows], "%s", s);
	rows[nrows++] = (Row){ buf[nrows - 1], col, NULL };
}
static void dop(void *a) { pres = uiprompt("Name: ", a); pok = 1; }
static void doc(void *a) { (void)a; uiconfirm("Sure %d?", pok); cok = 1; }
static void domenu(void *a) { (void)a; List m = { .title = "Pick", .v = mrows, .n = 3 }; mres = uimenu(&m); }
static void runok(void *a) { (void)a; uirun("sh -c 'printf \"child-ok arg=%s\" \"$0\" >&2'", "a b'c"); }
static void runfail(void *a) { (void)a; uirun("sh -c 'exit 3'", "x"); }
int main(int argc, char **argv) {
	List l = { 0 }; char out[256], msg[256]; int k, i, r, count = 0; FILE *f = NULL;
	addr("-- header section --", ColTitle); addr("alpha\tright", ColNorm);
	addr("βeta 漢字\tR", ColNorm); addr("ctl \x01\x1b\tend", ColNorm);
	addr("a very long left side that must clip but never vanish\tRIGHT", ColNorm);
	addr("needle one", ColNorm);
	for (i = 1; i <= 13; i++) addr(i == 3 ? "needle two" : strfmt("scroll row %d", i < 3 ? i : i - 1), ColNorm);
	addr("needle three", ColNorm); addr("last row", ColNorm);
	for (i = 0; i < 3; i++) mrows[i] = (Row){ i ? (i == 1 ? "second" : "third") : "first", ColNorm, (void *)&ids[i] };
	l.title = "Demo"; l.status = "Stat"; l.v = rows; l.n = nrows;
	uiinit();
	for (;;) {
		k = uilist(&l);
		if (k == ERR) continue;
		if (k == 'q' || k == '\n') break;
		if (k == 'm') uimsg(ColGood, "saved %d", ++count);
		else if (k == 'p') {
			pok = 0;
			if (try(dop, "init text") < 0) uimsg(ColNorm, "got NULL err=[%s]", errstr);
			else uimsg(ColNorm, "got %s", pres);
		} else if (k == 'c') {
			cok = 0;
			if (try(doc, NULL) < 0) uimsg(ColNorm, "confirm 0 err=[%s]", errstr);
			else uimsg(ColNorm, "confirm %d err=[%s]", cok, errstr);
		} else if (k == 'M') {
			mres = NULL;
			if (try(domenu, NULL) < 0) uimsg(ColNorm, "menu -1 err=[%s]", errstr);
			else uimsg(ColNorm, "menu %d err=[%s]", *(const int *)mres, errstr);
		} else if (k == 'u') {
			if (try(runok, NULL) < 0) uimsg(ColBad, "%s", errstr);
			else uimsg(ColNorm, "run 0");
		} else if (k == 'U') {
			if (try(runfail, NULL) < 0) uimsg(ColBad, "%s", errstr);
			else uimsg(ColNorm, "run 0");
		} else if (k == 't') {
			r = 0;
			for (i = 0; i < 60 && !r; i++) { r = uiprogress("Fetch 漢字", i, 40); usleep(50000); }
			uimsg(ColNorm, "progress %d", r);
		}
	}
	snprintf(out, sizeof out, "cur=%zu top=%zu key=%d count=%d was=%s\n", l.cur, l.top, k, count, l.was);
	if (argc > 1 && (f = fopen(argv[1], "w"))) fputs(out, f);
	uiend();
	if (f) { fclose(f); fprintf(stderr, "%s", out); }
	return 0;
}
'''


def cc(exe, srcs, flags=""):
    """compile the way config.mk says"""
    subprocess.run(["make", "-f", "-", "VERSION=0.2"], cwd=ROOT, check=True, text=True, input="include config.mk\n"
                   f"{exe}:\n\t$(CC) $(CFLAGS) {flags} -I. -o {exe} {' '.join(srcs)} $(LDFLAGS)\n")


def build(tmp):
    src = os.path.join(tmp, "demo.c")
    exe = os.path.join(tmp, "demo")
    with open(src, "w") as f:
        f.write(DRIVER)
    cc(exe, [src, "ui.c", "util.c"])
    return exe


def cw(ch):
    return 0 if unicodedata.combining(ch) else 2 if unicodedata.east_asian_width(ch) in "WF" else 1


class Screen:
    def __init__(self, cols, rows):
        self.cols, self.rows = cols, rows
        self.g = [[" "] * cols for _ in range(rows)]
        self.r = self.c = 0
        self.top, self.bot = 0, rows - 1
        self.saved = (0, 0)
        self.pend = ""

    def resize(self, cols, rows):
        g = [[" "] * cols for _ in range(rows)]
        for y in range(min(rows, self.rows)):
            for x in range(min(cols, self.cols)):
                g[y][x] = self.g[y][x]
        self.cols, self.rows, self.g = cols, rows, g
        self.top, self.bot = 0, rows - 1
        self.r, self.c = min(self.r, rows - 1), min(self.c, cols - 1)

    def scroll(self, n, down=False):
        for _ in range(n):
            if down:
                del self.g[self.bot]; self.g.insert(self.top, [" "] * self.cols)
            else:
                del self.g[self.top]; self.g.insert(self.bot, [" "] * self.cols)

    def put(self, ch):
        w = cw(ch)
        if w == 0:
            if self.c: self.g[self.r][self.c - 1] += ch
        elif self.c + w <= self.cols:
            self.g[self.r][self.c] = ch
            if w == 2: self.g[self.r][self.c + 1] = ""
            self.c += w

    def csi(self, params, fin):
        p = [int(x) if x else 0 for x in params.split(";")] if params else []
        a, b = (p + [0, 0])[:2]
        if fin in "Hf": self.r, self.c = min(self.rows - 1, (a or 1) - 1), min(self.cols - 1, (b or 1) - 1)
        elif fin == "d": self.r = min(self.rows - 1, (a or 1) - 1)
        elif fin == "G": self.c = min(self.cols - 1, (a or 1) - 1)
        elif fin == "A": self.r = max(self.top, self.r - (a or 1))
        elif fin == "B": self.r = min(self.bot, self.r + (a or 1))
        elif fin == "C": self.c = min(self.cols - 1, self.c + (a or 1))
        elif fin == "D": self.c = max(0, self.c - (a or 1))
        elif fin == "E": self.r, self.c = min(self.bot, self.r + (a or 1)), 0
        elif fin == "F": self.r, self.c = max(self.top, self.r - (a or 1)), 0
        elif fin == "J":
            if a in (2, 3): self.g = [[" "] * self.cols for _ in range(self.rows)]
            elif a == 0:
                for x in range(self.c, self.cols): self.g[self.r][x] = " "
                for y in range(self.r + 1, self.rows): self.g[y] = [" "] * self.cols
            else:
                for y in range(self.r): self.g[y] = [" "] * self.cols
                for x in range(self.c + 1): self.g[self.r][x] = " "
        elif fin == "K":
            lo, hi = ((self.c, self.cols) if a == 0 else (0, self.c + 1) if a == 1 else (0, self.cols))
            self.g[self.r][lo:hi] = [" "] * (hi - lo)
        elif fin == "X": self.g[self.r][self.c:min(self.cols, self.c + (a or 1))] = [" "] * (a or 1)
        elif fin == "L":
            for _ in range(a or 1): del self.g[self.bot]; self.g.insert(self.r, [" "] * self.cols)
        elif fin == "M":
            for _ in range(a or 1): del self.g[self.r]; self.g.insert(self.bot, [" "] * self.cols)
        elif fin == "@":
            row = self.g[self.r]; row[self.c:self.c] = [" "] * (a or 1); del row[self.cols:]
        elif fin == "P":
            row = self.g[self.r]; del row[self.c:self.c + (a or 1)]; row.extend([" "] * (self.cols - len(row)))
        elif fin == "S": self.scroll(a or 1)
        elif fin == "T": self.scroll(a or 1, True)
        elif fin == "r": self.top, self.bot, self.r, self.c = (a or 1) - 1, min(self.rows - 1, (b or self.rows) - 1), 0, 0
        elif fin == "s": self.saved = (self.r, self.c)
        elif fin == "u": self.r, self.c = self.saved

    def feed(self, data):
        s = self.pend + data.decode("utf-8", "replace"); self.pend = ""; i = 0
        while i < len(s):
            ch = s[i]
            if ch == "\x1b":
                if i + 1 >= len(s): self.pend = s[i:]; return
                n = s[i + 1]
                if n == "[":
                    j = i + 2
                    while j < len(s) and not ("@" <= s[j] <= "~"): j += 1
                    if j >= len(s): self.pend = s[i:]; return
                    body = s[i + 2:j]
                    self.csi(body[1:] if body.startswith("?") else body, s[j]); i = j + 1
                elif n in "()":
                    if i + 2 >= len(s): self.pend = s[i:]; return
                    i += 3
                elif n == "]":
                    j = i + 2
                    while j < len(s) and s[j] != "\x07" and s[j:j + 2] != "\x1b\\": j += 1
                    if j >= len(s): self.pend = s[i:]; return
                    i = j + (2 if s[j:j + 2] == "\x1b\\" else 1)
                else:
                    if n == "7": self.saved = (self.r, self.c)
                    elif n == "8": self.r, self.c = self.saved
                    elif n == "M": self.scroll(1, True) if self.r == self.top else None; self.r = max(0, self.r - (self.r != self.top))
                    elif n == "D": self.scroll(1) if self.r == self.bot else None; self.r = min(self.rows - 1, self.r + (self.r != self.bot))
                    i += 2
                continue
            if ch == "\r": self.c = 0
            elif ch == "\n":
                if self.r == self.bot: self.scroll(1)
                else: self.r = min(self.rows - 1, self.r + 1)
            elif ch == "\b": self.c = max(0, self.c - 1)
            elif ch == "\t": self.c = min(self.cols - 1, (self.c // 8 + 1) * 8)
            elif ch >= " ": self.put(ch)
            i += 1

    def lines(self): return ["".join(row).rstrip() for row in self.g]
    def text(self): return "\n".join(self.lines())


class Session:
    def __init__(self, exe, resfile, cols, rows):
        self.resfile = resfile; self.sc = Screen(cols, rows); self.raw = b""
        pid, fd = pty.fork()
        if pid == 0:
            os.environ["TERM"] = "xterm-256color"; os.environ["LC_ALL"] = "C.UTF-8"
            os.execv(exe, [exe, resfile])
        self.pid, self.fd = pid, fd
        self.resize(cols, rows)

    def resize(self, cols, rows):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        self.sc.resize(cols, rows); os.kill(self.pid, signal.SIGWINCH); self.drain(0.3)

    def drain(self, t=0.15):
        end = time.time() + t
        while time.time() < end:
            if not select.select([self.fd], [], [], 0.02)[0]: continue
            try: d = os.read(self.fd, 65536)
            except OSError: return
            if not d: return
            self.raw += d; self.sc.feed(d)

    def send(self, k):
        os.write(self.fd, k.encode() if isinstance(k, str) else k); self.drain(0.12)

    def wait(self, pred, t=2.0):
        end = time.time() + t
        while time.time() < end:
            self.drain(0.05)
            if pred(self.sc): return True
        return False

    def finish(self, t=15.0):
        end = time.time() + t
        while time.time() < end:
            self.drain(0.05)
            if os.waitpid(self.pid, os.WNOHANG)[0]:
                self.drain(0.05)
                with open(self.resfile) as f: return f.read().strip()
        raise AssertionError("demo did not exit: " + self.sc.text())

    def close(self):
        try: os.kill(self.pid, 9); os.waitpid(self.pid, 0)
        except OSError: pass
        os.close(self.fd)


def tests(exe, tmp):
    n = [0]
    def sess(cols, rows):
        n[0] += 1
        return Session(exe, os.path.join(tmp, f"r{n[0]}"), cols, rows)
    def ok(s, pred): assert s.wait(pred), (s.sc.text(), s.raw[-300:])

    s = sess(40, 8)
    ok(s, lambda sc: "Demo" in sc.lines()[0] and "Stat" in sc.lines()[0])
    ls = s.sc.lines()
    assert ls[0].startswith("Demo") and ls[0].endswith("Stat") and "-- header section --" in ls[1]
    assert ls[2].startswith("alpha") and ls[2].endswith("right"), ls[2]
    assert "βeta 漢字" in ls[3] and ls[3].endswith("R"), ls[3]
    assert ls[4].startswith("ctl ") and ls[4].endswith("end") and "\x01" not in ls[4], ls[4]
    assert "? help" in ls[7]
    s.send("\n"); assert s.finish().startswith("cur=1 ")
    for keys, want in [("jjj\n", "cur=4 "), ("G\n", "cur=20 "), ("\x04\n", "cur=5 "),
                       ("Gkk\n", "cur=18 "), ("Gg\n", "cur=1 ")]:
        s = sess(40, 10); ok(s, lambda sc: "Demo" in sc.lines()[0]); s.send(keys)
        assert want in s.finish(), (keys, want)
    for keys, want in [("/needle\r", None), ("/β\r", "cur=2 ")]:
        s = sess(40, 10); ok(s, lambda sc: "Demo" in sc.lines()[0]); s.send(keys)
        ok(s, lambda sc: "? help" in sc.lines()[-1])
        if want is None:
            s.send("n\n"); out = s.finish()
            assert "cur=8 " in out, out
        else:
            s.send("\n"); assert want in s.finish()
    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0])
    s.send("m"); ok(s, lambda sc: "saved 1" in sc.lines()[-1])
    s.send("j"); ok(s, lambda sc: "? help" in sc.lines()[-1])
    s.send("m"); ok(s, lambda sc: "saved 2" in sc.lines()[-1]); s.send("q"); s.finish(); s.close()

    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0])
    s.send("p"); ok(s, lambda sc: "Name: init text" in sc.lines()[-1])
    s.send("\x7f" * 4); ok(s, lambda sc: sc.lines()[-1].strip() == "Name: init")
    s.send("\x01\x05é\x7f"); ok(s, lambda sc: sc.lines()[-1].strip() == "Name: init")
    s.send("\x1b"); ok(s, lambda sc: "got NULL err=[]" in sc.lines()[-1])
    s.send("p"); ok(s, lambda sc: "Name:" in sc.lines()[-1]); s.send("abc\r")
    ok(s, lambda sc: "got init textabc" in sc.lines()[-1]); s.send("q"); s.finish(); s.close()

    s = sess(10, 3); ok(s, lambda sc: "Demo" in sc.lines()[0])
    s.send("p"); ok(s, lambda sc: "Name:" in sc.lines()[-1]); s.send("X" * 40)
    ok(s, lambda sc: sc.lines()[-1].endswith("XXXX") and len(sc.lines()[-1]) <= 10)
    assert s.sc.c == 9, s.sc.c
    s.send("\r"); ok(s, lambda sc: "got " in sc.lines()[-1]); s.send("q"); s.finish(); s.close()

    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0])
    for k, want in [("c", "Sure 0? [y/N]"), ("n", "confirm 0 err=[]"), ("c", "Sure 0? [y/N]"),
                    ("Y", "confirm 1 err=[]"), ("c", "Sure 0? [y/N]"), ("\x1b", "confirm 0 err=[]")]:
        s.send(k); ok(s, lambda sc, w=want: w in sc.lines()[-1])
    s.send("q"); s.finish(); s.close()

    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0])
    s.send("M"); ok(s, lambda sc: "Pick" in sc.lines()[0] and "first" in sc.text())
    s.send("j\r"); ok(s, lambda sc: "menu 1 err=[]" in sc.lines()[-1])
    s.send("M"); ok(s, lambda sc: "Pick" in sc.lines()[0]); s.send("q")
    ok(s, lambda sc: "menu -1 err=[]" in sc.lines()[-1])
    s.send("M"); ok(s, lambda sc: "Pick" in sc.lines()[0]); s.send("l\r")
    ok(s, lambda sc: "menu 0 err=[]" in sc.lines()[-1])
    s.send("M"); ok(s, lambda sc: "Pick" in sc.lines()[0]); s.send("\x1b")
    ok(s, lambda sc: "menu -1 err=[]" in sc.lines()[-1]); s.send("q"); s.finish(); s.close()

    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0])
    s.send("u"); ok(s, lambda sc: "run 0" in sc.lines()[-1]); assert b"child-ok arg=a b'c" in s.raw
    s.send("U"); ok(s, lambda sc: "failed" in sc.lines()[-1] and "sh -c 'exit 3'" in sc.lines()[-1])
    s.send("q"); s.finish(); s.close()

    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0])
    s.send("t"); ok(s, lambda sc: "Fetch 漢字" in sc.lines()[-1] and "Esc cancels" in sc.lines()[-1])
    s.send("\x1b"); ok(s, lambda sc: "progress 1" in sc.lines()[-1]); s.send("q"); s.finish(); s.close()

    s = sess(40, 8); ok(s, lambda sc: "Demo" in sc.lines()[0]); s.resize(10, 3)
    ok(s, lambda sc: len(sc.lines()) == 3 and sc.lines()[0].startswith("Demo") and "? help" in sc.lines()[2])
    s.send("jjj"); ok(s, lambda sc: "a ve" in sc.lines()[1] and "RIGHT" in sc.lines()[1])
    assert s.sc.lines()[1] == "a ve RIGHT", s.sc.lines()[1]
    s.send("\n"); assert "cur=4 " in s.finish(); s.close()

    s = sess(12, 4); ok(s, lambda sc: "Demo" in sc.lines()[0]); s.resize(30, 12)
    ok(s, lambda sc: "Demo" in sc.lines()[0] and len(sc.lines()) == 12); s.resize(10, 3)
    ok(s, lambda sc: len(sc.lines()) == 3); s.send("q"); s.finish(); s.close()


if __name__ == "__main__":
    tmp = tempfile.mkdtemp(dir=os.path.join(ROOT, "tmp"), prefix="ui-test-")
    try:
        exe = build(tmp)
        tests(exe, tmp); print("ui pty tests passed")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
