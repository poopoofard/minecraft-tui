#!/usr/bin/env python3
"""PTY-driven offline tests for main.c."""
import concurrent.futures as cf, fcntl, hashlib, http.server, importlib.util, json, os, pty, select, shutil, signal, socket, stat, struct, subprocess, sys, tempfile, threading, time, termios, traceback, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
spec = importlib.util.spec_from_file_location("ui_helper", os.path.join(ROOT, "tests", "ui.py"))
ui = importlib.util.module_from_spec(spec); spec.loader.exec_module(ui)
Screen = ui.Screen


def build(tmp):
    libs = subprocess.check_output(["pkg-config", "--libs", "ncursesw", "libcurl", "libarchive", "libcrypto"], text=True).split()
    exe = os.path.join(tmp, "minecraft-tui")
    srcs = sorted(f for f in os.listdir(ROOT) if f.endswith(".c"))
    cmd = ["cc", "-std=c99", "-pedantic", "-Wall", "-Wextra", "-Wno-unused-parameter", "-D_DEFAULT_SOURCE",
           "-D_XOPEN_SOURCE=700", "-I", ROOT, "-g", "-fsanitize=address,undefined", '-DVERSION="0.2"', "-o", exe]
    cmd += [os.path.join(ROOT, f) for f in srcs] + libs
    subprocess.run(cmd, check=True)
    return exe


def mk(path, data="", mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data.encode() if isinstance(data, str) else data)
    os.chmod(path, mode)


def mzip(path, files):
    with zipfile.ZipFile(path, "w") as z:
        for name, data in files.items():
            if isinstance(data, tuple):
                zi = zipfile.ZipInfo(name); zi.external_attr = (0o100000 | data[1]) << 16; z.writestr(zi, data[0])
            else:
                z.writestr(name, data)


def cfg(d):
    return open(os.path.join(d, "instance.cfg")).read()


def E(root, **kw):
    for d in ("home", "xdg", "bin"):
        os.makedirs(os.path.join(root, d), exist_ok=True)
    e = {"HOME": os.path.join(root, "home"), "XDG_DATA_HOME": os.path.join(root, "xdg"),
         "MCTUI_DIR": os.path.join(root, "mctui"), "PATH": os.path.join(root, "bin") + ":/usr/bin:/bin",
         "PAGER": "cat", "MCTUI_CLIENT_ID": "", "JAVA_HOME": "",
         "HTTP_PROXY": "http://127.0.0.1:9", "HTTPS_PROXY": "http://127.0.0.1:9", "ALL_PROXY": "http://127.0.0.1:9",
         "http_proxy": "http://127.0.0.1:9", "https_proxy": "http://127.0.0.1:9", "all_proxy": "http://127.0.0.1:9",
         "NO_PROXY": "127.0.0.1,localhost", "no_proxy": "127.0.0.1,localhost"}
    e.update(kw); return e


class P:
    def __init__(self, exe, args, env, cols=90, rows=24):
        self.sc = Screen(cols, rows); self.raw = b""
        pid, fd = pty.fork()
        if pid == 0:
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
            os.environ.clear(); os.environ.update({"TERM": "xterm-256color", "LC_ALL": "C.UTF-8", **env})
            os.execv(exe, [exe] + args)
        self.pid, self.fd = pid, fd
        self.drain(0.12)

    def drain(self, t=0.12):
        end = time.time() + t
        while time.time() < end:
            if not select.select([self.fd], [], [], 0.02)[0]: continue
            try: d = os.read(self.fd, 65536)
            except OSError: return
            if not d: return
            self.raw += d; self.sc.feed(d)

    def send(self, s, t=0.10):
        os.write(self.fd, s.encode() if isinstance(s, str) else s); self.drain(t)

    def wait(self, pred, t=5.0):
        end = time.time() + t
        while time.time() < end:
            self.drain(0.04)
            if pred(self): return True
        return False

    def ok(self, pred, t=5.0):
        assert self.wait(lambda q: pred(q), t), (self.sc.text(), self.raw[-300:])

    def text(self): return self.sc.text()

    def resize(self, cols, rows):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        self.sc.resize(cols, rows); os.kill(self.pid, 28); self.drain(0.25)

    def exited(self, t=3.0):
        end = time.time() + t
        while time.time() < end:
            self.drain(0.04)
            pid, st = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.rc = os.waitstatus_to_exitcode(st); self.pid = 0; return True
        return False

    def close(self):
        try:
            if self.pid: os.kill(self.pid, 9); os.waitpid(self.pid, 0)
        except OSError: pass
        try: os.close(self.fd)
        except OSError: pass


def mkinst(data, id, name=None, mc=None, loader=None, lv=None, cfg=""):
    d = os.path.join(data, "instances", id); g = os.path.join(d, "minecraft"); os.makedirs(g, exist_ok=True)
    mk(os.path.join(d, "instance.cfg"), "[General]\nname=" + (name or id) + "\n" + cfg)
    if mc:
        comps = [{"uid": "net.minecraft", "version": mc}]
        if loader: comps.append({"uid": loader, "version": lv})
        mk(os.path.join(d, "mmc-pack.json"), json.dumps({"formatVersion": 1, "components": comps}))
    return d, g


def mkbase(root):
    data = os.path.join(root, "data")
    a, ag = mkinst(data, "Alpha", "Alpha", "1.20.1", "net.fabricmc.fabric-loader", "0.16.9", "JvmArgs=-X" + "a" * 80 + "\n")
    mk(ag + "/mods/example.jar", ""); mk(a + "/mctui.log", "LOG-MARKER-123\n")
    b, bg = mkinst(data, "Beta", "Beta")
    return data, a, b, ag, bg


def mkmeta(data):
    mk(data + "/meta/net.minecraft/index.json", json.dumps({"versions": [
        {"version": "1.21.1", "type": "release", "releaseTime": "2024-08-08T00:00:00+00:00", "recommended": True},
        {"version": "1.20.1", "type": "release", "releaseTime": "2023-06-12T00:00:00+00:00", "recommended": True},
        {"version": "24w01a", "type": "snapshot", "releaseTime": "2024-01-03T00:00:00+00:00"}]}))
    for uid, vs in (("net.fabricmc.fabric-loader", [("0.16.10", "1.21.1"), ("0.16.9", "1.20.1")]),
                    ("org.quiltmc.quilt-loader", [("0.27.0", "1.21.1")])):
        mk(data + "/meta/" + uid + "/index.json", json.dumps({"versions": [
            {"version": v, "type": "release", "releaseTime": "2024-08-01T00:00:00+00:00", "recommended": True,
             "requires": [{"uid": "net.minecraft", "equals": m}]} for v, m in vs]}))


def xdg(root, log):
    mk(os.path.join(root, "bin", "xdg-open"), '#!/bin/sh\nprintf "%s\\n" "$1" >> "$OPENER_LOG"\n', 0o755)
    return {"OPENER_LOG": log}


PATCH = {"mainClass": "TestMain",
         "minecraftArguments": "--username ${auth_player_name} --version ${version_name} --gameDir ${game_directory} --uuid ${auth_uuid} --accessToken ${auth_access_token} --userType ${user_type} --assetsDir ${assets_root}",
         "type": "release", "compatibleJavaMajors": ["21"], "+traits": ["feature:is_quick_play_singleplayer"],
         "mainJar": {"name": "net.minecraft:client:1.20.1", "MMC-hint": "local"}, "libraries": []}


def fakejdk(root, script=None, rel="21.0.1"):
    d = os.path.join(root, "fakejdk")
    mk(d + "/release", 'JAVA_VERSION="' + rel + '"\n')
    mk(d + "/bin/java", script or '#!/bin/sh\nexit 0\n', 0o755)
    return d


def cli(root, exe):
    data, a, b, ag, bg = mkbase(root)
    r = subprocess.run([exe, "-v"], capture_output=True, text=True)
    assert r.returncode == 0 and r.stdout.strip() == "minecraft-tui-0.2", (r.returncode, r.stdout, r.stderr)
    r = subprocess.run([exe, "-d", data, "-L"], capture_output=True, text=True)
    assert r.returncode == 0, r
    out = r.stdout.splitlines()
    assert len(out) == 2 and out[0].startswith("Alpha\tAlpha\t1.20.1\t") and out[1] == "Beta\tBeta\t\t", out
    for args in (["-Z"], ["-D"], ["-L", "-l", "Alpha"], ["-d", data, "extra"]):
        r = subprocess.run([exe] + args, capture_output=True, text=True)
        assert r.returncode == 1 and "usage:" in r.stderr, (args, r.returncode, r.stderr)
    r = subprocess.run([exe, "-d", data, "-l", "no-such"], capture_output=True, text=True)
    assert r.returncode == 1 and "no such instance" in r.stderr, r
    r = subprocess.run([exe, "-d", data, "-l", "Beta", "-D"], capture_output=True, text=True, env=E(root))
    assert r.returncode == 1 and "no components" in r.stderr, r
    d2 = os.path.join(root, "bad"); mk(d2 + "/mctui-accounts.json", "{}")
    r = subprocess.run([exe, "-d", d2, "-L"], capture_output=True, text=True)
    assert r.returncode == 1 and "invalid mctui-accounts.json" in r.stderr, r
    md = os.path.join(root, "mctui"); mkinst(md, "ViaEnv", "ViaEnv")
    r = subprocess.run([exe, "-L"], capture_output=True, text=True, env=E(root))
    assert r.returncode == 0 and "ViaEnv" in r.stdout, (r.returncode, r.stdout, r.stderr)


def core(root, exe):
    data, a, b, ag, bg = mkbase(root)
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); ls = p.sc.lines()
        assert any("Alpha" in x and "1.20.1 Fabric" in x for x in ls), ls
        assert any("Beta" in x for x in ls) and "no account" in ls[0], ls
        p.send("?"); p.ok(lambda q: "Help" in q.sc.lines()[0] and "play offline" in q.text() and "browse modpacks" in q.text())
        p.send("\n"); p.ok(lambda q: "Help" not in q.sc.lines()[0] and "Alpha" in q.text())
        p.send("?"); p.ok(lambda q: "Help" in q.sc.lines()[0]); p.send("\x1b"); p.ok(lambda q: "Help" not in q.sc.lines()[0])
        p.send("?"); p.ok(lambda q: "Help" in q.sc.lines()[0]); p.send("q"); p.ok(lambda q: "Help" not in q.sc.lines()[0])
        p.send("K"); p.ok(lambda q: "Kill Alpha?" in q.text()); p.send("y"); p.ok(lambda q: "not running" in q.sc.lines()[-1])
        p.send("L"); p.ok(lambda q: b"LOG-MARKER-123" in q.raw); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("A"); p.ok(lambda q: "Accounts" in q.sc.lines()[0]); p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("J"); p.ok(lambda q: q.sc.lines()[0].startswith("Java")); p.send("q"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("q"); assert p.exited() and p.rc == 0, p.rc
    finally: p.close()
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("\x1b"); assert p.exited() and p.rc == 0
    finally: p.close()


def content(root, exe):
    data, a, b, ag, bg = mkbase(root)
    for sub in ("resourcepacks/res.zip", "shaderpacks/sh.zip", "screenshots/shot.png", "saves/World/level.dat"):
        mk(ag + "/" + sub, "x")
    mk(os.path.join(root, "home", "local.jar"), "")
    mzip(os.path.join(root, "MyWorld.zip"), {"MyWorld/level.dat": "MARK"})
    log = os.path.join(root, "opened.log")
    p = P(exe, ["-d", data], E(root, **xdg(root, log)))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("l"); p.ok(lambda q: "[Mods]" in q.sc.lines()[0] and "example" in q.text())
        p.send(" "); p.ok(lambda q: "(disabled)" in q.text()); assert os.path.exists(ag + "/mods/example.jar.disabled")
        p.send(" "); p.ok(lambda q: "(disabled)" not in q.text()); assert os.path.exists(ag + "/mods/example.jar")
        p.send("u"); p.ok(lambda q: "0 updated" in q.sc.lines()[-1])
        p.send("f"); p.ok(lambda q: "File:" in q.sc.lines()[-1]); p.send("~/local.jar\n"); p.ok(lambda q: "local.jar" in q.text())
        assert os.path.exists(ag + "/mods/local.jar")
        p.send("f"); p.ok(lambda q: "File:" in q.sc.lines()[-1]); p.send("/nonexistent/x.jar\n"); p.ok(lambda q: "No such file" in q.text())
        p.send("d"); p.ok(lambda q: "Delete example.jar" in q.text() and "[y/N]" in q.text()); p.send("n"); assert os.path.exists(ag + "/mods/example.jar")
        p.send("d"); p.send("y"); p.ok(lambda q: "example.jar" not in q.text()); assert not os.path.exists(ag + "/mods/example.jar")
        p.send("4"); p.ok(lambda q: "[Worlds]" in q.sc.lines()[0] and "World" in q.text())
        p.send("f"); p.ok(lambda q: "File:" in q.sc.lines()[-1]); p.send(os.path.join(root, "MyWorld.zip") + "\n")
        p.ok(lambda q: "MyWorld" in q.text() and os.path.exists(ag + "/saves/MyWorld/level.dat"))
        p.send("f"); p.ok(lambda q: "File:" in q.sc.lines()[-1]); p.send(os.path.join(root, "MyWorld.zip") + "\n")
        p.ok(lambda q: "already exists" in q.text()); assert open(ag + "/saves/MyWorld/level.dat").read() == "MARK"
        p.send("\n"); p.ok(lambda q: "no account" in q.text())
        p.send("5"); p.ok(lambda q: "[Screenshots]" in q.sc.lines()[0] and "shot.png" in q.text()); p.send("\n")
        p.ok(lambda q: os.path.exists(log) and open(log).read().strip().endswith("screenshots/shot.png"))
        p.send("3"); p.ok(lambda q: "[Shaders]" in q.sc.lines()[0]); p.send(" ")
        p.ok(lambda q: "(disabled)" in q.text()); p.send(" ")
        p.send("\t"); p.ok(lambda q: "[Worlds]" in q.sc.lines()[0])
        p.send("6"); p.ok(lambda q: "[Settings]" in q.sc.lines()[0])
        p.send("\x1b[Z"); p.ok(lambda q: "[Screenshots]" in q.sc.lines()[0])
        p.send("1"); p.ok(lambda q: "[Mods]" in q.sc.lines()[0]); p.send("\t"); p.ok(lambda q: "[Resource packs]" in q.sc.lines()[0] and "res.zip" in q.text())
        p.send("a"); p.ok(lambda q: "Search Modrinth:" in q.sc.lines()[-1]); p.send("\x1b"); p.ok(lambda q: "[Resource packs]" in q.sc.lines()[0])
        p.send("o"); p.ok(lambda q: os.path.exists(log) and "resourcepacks" in open(log).read())
        p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("j"); p.send("l"); p.ok(lambda q: "Beta" in q.sc.lines()[0]); p.send("1")
        p.ok(lambda q: "[Mods]" in q.sc.lines()[0])
        p.send("a"); p.ok(lambda q: "mods need a loader" in q.sc.lines()[-1])
        p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
    finally: p.close()


def settings(root, exe):
    data, a, b, ag, bg = mkbase(root); mkmeta(data)
    fakejdk(data); mk(os.path.join(data, "java", "fakejdk", "bin", "java"), "#!/bin/sh\nexit 0\n", 0o755)
    mk(os.path.join(data, "java", "fakejdk", "release"), 'JAVA_VERSION="21.0.1"\n')
    mk(os.path.join(root, "bin", "edit"), '#!/bin/sh\ncp "$EDITOR_SRC" "$1"\n', 0o755)
    nsrc = os.path.join(root, "note.txt"); mk(nsrc, "note1\n\n")
    p = P(exe, ["-d", data], E(root, EDITOR=os.path.join(root, "bin", "edit"), EDITOR_SRC=nsrc))
    try:
        def jump(label):
            p.send("/" + label + "\r", 0.18); p.ok(lambda q: "? help" in q.sc.lines()[-1])
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("l"); p.ok(lambda q: "[Mods]" in q.sc.lines()[0]); p.send("6")
        p.ok(lambda q: "[Settings]" in q.sc.lines()[0] and "default" in q.text() and "Fabric 0.16.9" in p.text())
        jump("JVM arguments"); p.send("\n"); p.ok(lambda q: "JVM arguments:" in q.sc.lines()[-1]); p.send("\x05Z\n")
        p.ok(lambda q: 'JvmArgs="-X' + "a" * 80 + 'Z"' in cfg(a)); p.send("d"); p.ok(lambda q: "JvmArgs=" not in cfg(a))
        jump("Min memory"); p.send("\n"); p.ok(lambda q: "Min memory (MiB):" in q.sc.lines()[-1])
        p.send("0\n"); p.ok(lambda q: "not a valid number" in q.text()); assert "MinMemAlloc" not in cfg(a)
        p.send("\n"); p.ok(lambda q: "Min memory (MiB):" in q.sc.lines()[-1]); p.send("abc\n"); p.ok(lambda q: "not a valid number" in q.text())
        p.send("\n"); p.ok(lambda q: "Min memory (MiB):" in q.sc.lines()[-1]); p.send("256\n")
        p.ok(lambda q: 'MinMemAlloc="256"' in cfg(a) and 'OverrideMemory="true"' in cfg(a)); p.send("d"); p.ok(lambda q: "MinMemAlloc=" not in cfg(a))
        for label, key, val in [("Max memory", "MaxMemAlloc", "2048"), ("Window width", "MinecraftWinWidth", "1024"),
                                ("Window height", "MinecraftWinHeight", "600"), ("Join server", "JoinServerOnLaunchAddress", "mc.example:25565"),
                                ("Pre-launch command", "PreLaunchCommand", "echo pre"), ("Wrapper command", "WrapperCommand", "wrap"),
                                ("Post-exit command", "PostExitCommand", "echo post")]:
            jump(label); p.send("\n"); p.ok(lambda q, l=label: l in q.sc.lines()[-1] and q.sc.lines()[-1].rstrip().endswith(":")); p.send(val + "\n")
            p.ok(lambda q, k=key, v=val: k + '="' + v + '"' in cfg(a))
            if key in ("MaxMemAlloc", "MinecraftWinWidth", "MinecraftWinHeight"): p.send("d"); p.ok(lambda q, k=key: k + "=" not in cfg(a))
        jump("JVM arguments"); p.send("\n"); p.ok(lambda q: "JVM arguments:" in q.sc.lines()[-1]); p.send("junk\x1b")
        p.ok(lambda q: "[Settings]" in q.sc.lines()[0] and "JvmArgs=" not in cfg(a))
        jump("Minecraft version"); p.send("\n"); p.ok(lambda q: q.sc.lines()[0] == "Minecraft" and "1.21.1" in q.text())
        assert "24w01a" not in p.text(); p.send("\n"); p.ok(lambda q: "Fabric" in q.sc.lines()[0] and "0.16.10" in q.text())
        p.send("\n"); p.ok(lambda q: "[Settings]" in q.sc.lines()[0] and '"version": "1.21.1"' in open(a + "/mmc-pack.json").read() and '"version": "0.16.10"' in open(a + "/mmc-pack.json").read())
        jump("Loader"); p.send("\n"); p.ok(lambda q: "Loader" in q.sc.lines()[0] and "Vanilla" in q.text()); p.send("jj\n")
        p.ok(lambda q: "Quilt" in q.sc.lines()[0]); p.send("\n")
        p.ok(lambda q: "[Settings]" in q.sc.lines()[0] and "quilt-loader" in open(a + "/mmc-pack.json").read())
        jump("Java path"); p.send("\n"); p.ok(lambda q: "Java" in q.sc.lines()[0] and "Automatic" in q.text()); p.send("j\n")
        p.ok(lambda q: 'JavaPath="' + data + '/java/fakejdk/bin/java"' in cfg(a) and 'OverrideJavaLocation="true"' in cfg(a))
        jump("Java path"); p.send("\n"); p.ok(lambda q: "Java" in q.sc.lines()[0]); p.send("G\n"); p.ok(lambda q: "Path:" in q.sc.lines()[-1])
        p.send("\x15~/myjava\n"); p.ok(lambda q: 'JavaPath="' + os.path.join(root, "home", "myjava") + '"' in cfg(a))
        p.send("d"); p.ok(lambda q: "JavaPath=" not in cfg(a) and "OverrideJavaLocation=" not in cfg(a))
        jump("Java path"); p.send("\n"); p.ok(lambda q: "Java" in q.sc.lines()[0]); p.send("\x1b"); p.ok(lambda q: "[Settings]" in q.sc.lines()[0])
        jump("Notes"); p.send("\n"); p.ok(lambda q: 'notes="note1"' in cfg(a)); assert not os.path.exists(a + "/mctui.notes")
        mk(nsrc, ""); jump("Notes"); p.send("\n"); p.ok(lambda q: "notes=" not in cfg(a))
        p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
    finally: p.close()


def accounts(root, exe):
    data = os.path.join(root, "data"); os.makedirs(data, exist_ok=True)
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0] and "no account" in q.sc.lines()[0]); p.send("A")
        p.ok(lambda q: "Accounts" in q.sc.lines()[0])
        p.send("a"); p.ok(lambda q: "no Microsoft client id" in q.sc.lines()[-1])
        p.send("f"); p.ok(lambda q: "Offline name:" in q.sc.lines()[-1]); p.send("bad name!\n"); p.ok(lambda q: "offline name must be" in q.text())
        p.send("f"); p.send("\n"); p.ok(lambda q: "offline name must be" in q.text())
        p.send("f"); p.send("Steve\n"); p.ok(lambda q: "requires a Microsoft account" in q.text())
        p.send("p"); p.ok(lambda q: "no usable accounts" in q.text())
        ppath = os.path.join(root, "xdg", "PrismLauncher", "accounts.json")
        mk(ppath, json.dumps({"accounts": [{"type": "MSA", "entitlement": {"canPlayMinecraft": True}, "ygg": {"token": "old", "exp": 1}, "profile": {"id": "1" * 32, "name": "Old"}}]}))
        p.send("p"); p.ok(lambda q: "expired" in q.text())
        mk(ppath, json.dumps({"accounts": [{"type": "MSA", "active": True, "entitlement": {"canPlayMinecraft": True},
                                            "ygg": {"token": "tok", "exp": 9999999999}, "profile": {"id": "1" * 32, "name": "Online"}}]}))
        p.send("p"); p.ok(lambda q: "Online" in q.text() and "MSA" in q.text() and "Online *" in q.text())
        accfile = os.path.join(data, "mctui-accounts.json")
        assert stat.S_IMODE(os.stat(accfile).st_mode) == 0o600
        p.send("f"); p.send("Steve\n"); p.ok(lambda q: "Steve *" in q.text())
        accs = json.load(open(accfile))["accounts"]
        m = hashlib.md5(b"OfflinePlayer:Steve").digest(); b = bytearray(m); b[6] = (b[6] & 0xf) | 0x30; b[8] = (b[8] & 0x3f) | 0x80
        assert any(x["name"] == "Steve" and x["type"] == "offline" and x["uuid"] == bytes(b).hex() and x["active"] for x in accs), accs
        p.send("f"); p.send("Steve\n"); p.ok(lambda q: len(json.load(open(accfile))["accounts"]) == 2)
        p.send("g\n"); p.ok(lambda q: json.load(open(accfile))["accounts"][0]["active"] is True and "Online *" in q.text())
        p.send("j"); p.send("d"); p.ok(lambda q: "Remove Steve?" in q.text() and "[y/N]" in q.text()); p.send("n")
        assert any(x["name"] == "Steve" for x in json.load(open(accfile))["accounts"])
        p.send("d"); p.send("y"); p.ok(lambda q: all(x["name"] != "Steve" for x in json.load(open(accfile))["accounts"]))
        p.send("q"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0] and "Online" in q.sc.lines()[0])
    finally: p.close()


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass


def java_screen(root, exe):
    data = os.path.join(root, "data"); os.makedirs(data, exist_ok=True)
    srvdir = os.path.join(root, "srv"); os.makedirs(srvdir, exist_ok=True)
    rt = os.path.join(srvdir, "rt.zip")
    mzip(rt, {"jdk/": "", "jdk/bin/": "", "jdk/bin/java": ("#!/bin/sh\nexit 0\n", 0o755),
              "jdk/release": ('JAVA_VERSION="21.0.1"\n', 0o644)})
    sha1 = hashlib.sha1(open(rt, "rb").read()).hexdigest()
    handler = lambda *a, **k: Quiet(*a, directory=srvdir, **k)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        arch = "linux-arm64" if os.uname().machine == "aarch64" else "linux-x64"
        mk(data + "/meta/net.adoptium.java/java21.json", json.dumps({"runtimes": [
            {"runtimeOS": arch, "name": "jdktest21", "url": "http://127.0.0.1:%d/rt.zip" % srv.server_address[1],
             "checksum": {"hash": sha1}}]}))
        ext = os.path.join(root, "extjdk"); mk(ext + "/release", 'JAVA_VERSION="17.0.2"\n'); mk(ext + "/bin/java", "#!/bin/sh\nexit 0\n", 0o755)
        p = P(exe, ["-d", data], E(root, JAVA_HOME=ext), cols=160)
        try:
            p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("J"); p.ok(lambda q: q.sc.lines()[0].startswith("Java"))
            p.send("?"); p.ok(lambda q: "Help" in q.sc.lines()[0] and "install" in q.text()); p.send("q"); p.ok(lambda q: q.sc.lines()[0].startswith("Java"))
            p.send("/extjdk\r", 0.2); p.send("d"); p.ok(lambda q: "only what was installed from here" in q.text()); assert os.path.isdir(ext)
            p.send("i"); p.ok(lambda q: "Java version:" in q.sc.lines()[-1]); p.send("\x1b"); p.ok(lambda q: q.sc.lines()[0].startswith("Java"))
            p.send("i"); p.ok(lambda q: "Java version:" in q.sc.lines()[-1]); p.send("\n", 0.3)
            p.ok(lambda q: "installed" in q.text() or os.path.isdir(data + "/java/jdktest21"), 15)
            p.ok(lambda q: os.path.isdir(data + "/java/jdktest21") and os.access(data + "/java/jdktest21/bin/java", os.X_OK))
            p.ok(lambda q: "installed" in q.text())
            p.send("/jdktest21\r", 0.2); p.send("d"); p.ok(lambda q: "Delete" in q.text() and "jdktest21" in q.text() and "[y/N]" in q.text())
            p.send("y"); p.ok(lambda q: not os.path.exists(data + "/java/jdktest21"))
            p.send("q"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        finally: p.close()
    finally:
        srv.shutdown(); srv.server_close()


def create(root, exe):
    data = os.path.join(root, "data"); os.makedirs(data, exist_ok=True); mkmeta(data)
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0] and "(empty)" in q.text())
        p.send("\n"); p.ok(lambda q: "(empty)" in q.text())
        p.send("a"); p.ok(lambda q: q.sc.lines()[0] == "Minecraft" and "Show snapshots and old versions" in q.text() and "1.21.1" in q.text())
        assert "24w01a" not in p.text(); p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("a"); p.ok(lambda q: q.sc.lines()[0] == "Minecraft"); p.send("k\n"); p.ok(lambda q: "24w01a" in q.text()); p.send("\n")
        p.ok(lambda q: "Loader" in q.sc.lines()[0] and "Vanilla" in q.text() and "Fabric" in q.text()); p.send("\n")
        p.ok(lambda q: "Name: 1.21.1 Vanilla" in q.sc.lines()[-1]); p.send("\x1b")
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0] and "(empty)" in q.text())
        p.send("a"); p.ok(lambda q: q.sc.lines()[0] == "Minecraft"); p.send("\n"); p.ok(lambda q: "Loader" in q.sc.lines()[0])
        p.send("j\n"); p.ok(lambda q: "Fabric" in q.sc.lines()[0] and "0.16.10" in q.text()); p.send("\n")
        p.ok(lambda q: "Name: 1.21.1 Fabric" in q.sc.lines()[-1]); p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0] and "(empty)" in q.text())
        p.send("a"); p.ok(lambda q: q.sc.lines()[0] == "Minecraft"); p.send("\n"); p.ok(lambda q: "Loader" in q.sc.lines()[0])
        p.send("\n"); p.ok(lambda q: "Name: 1.21.1 Vanilla" in q.sc.lines()[-1]); p.send("\x15My New Inst\n")
        p.ok(lambda q: "My New Inst" in q.text() and "1.21.1 Vanilla" in q.text())
        d = data + "/instances/My New Inst"
        assert os.path.exists(d + "/instance.cfg") and '"version": "1.21.1"' in open(d + "/mmc-pack.json").read()
        assert 'name="My New Inst"' in cfg(d)
        p.send("q"); assert p.exited() and p.rc == 0
    finally: p.close()

def launch(root, exe):
    data = os.path.join(root, "data"); os.makedirs(data, exist_ok=True)
    d, g = mkinst(data, "Play", "Play", "1.20.1", cfg="JavaPath=" + os.path.join(root, "fakejdk", "bin", "java") + "\n"
                  + "OverrideJavaLocation=true\nOverrideCommands=true\nPreLaunchCommand=echo PRE >> $FAKE_LOG\nPostExitCommand=echo POST >> $FAKE_LOG\n")
    mk(d + "/patches/net.minecraft.json", json.dumps(PATCH))
    mk(g + "/saves/W/level.dat", "x")
    flog = os.path.join(root, "fake.log"); fpid = os.path.join(root, "fake.pid")
    script = '#!/bin/sh\necho $$ > "$FAKE_PID"\nprintf "%s\\n" "$@" >> "$FAKE_LOG"\nexec sleep "${FAKE_SLEEP:-0}"\n'
    fakejdk(root, script)
    mk(data + "/mctui-accounts.json", json.dumps({"accounts": [{"type": "MSA", "name": "Tester", "uuid": "1" * 32,
        "token": "old", "expires": 1, "active": True}]}))
    env = E(root, FAKE_LOG=flog, FAKE_PID=fpid)
    p = P(exe, ["-d", data], env)
    try:
        p.ok(lambda q: "Play" in q.text() and "no account" not in q.sc.lines()[0])
        p.send("\n"); p.ok(lambda q: "Play offline?" in q.text()); p.send("n"); p.ok(lambda q: not os.path.exists(flog))
        p.send("\n"); p.ok(lambda q: "Play offline?" in q.text()); p.send("y"); p.ok(lambda q: "started Play" in q.text())
        p.ok(lambda q: os.path.exists(flog) and "PRE" in open(flog).read())
        p.ok(lambda q: "POST" in open(flog).read(), 6)
        log1 = open(flog).read(); assert "--username" in log1 and "Tester" in log1, log1
        p.ok(lambda q: "running" not in q.text(), 4); p.send("O"); p.ok(lambda q: "started Play" in q.text())
        p.ok(lambda q: open(flog).read().count("PRE") >= 2, 6)
        p.ok(lambda q: "running" not in q.text(), 4)
        p.send("D"); p.ok(lambda q: "started Play" in q.text()); p.ok(lambda q: "--demo" in open(flog).read(), 6)
        log2 = open(flog).read(); assert log2.count("PRE") >= 2, log2
        p.send("L"); p.ok(lambda q: b"--demo" in q.raw); p.ok(lambda q: "Play" in q.text())
        p.send("l"); p.ok(lambda q: "[Mods]" in q.sc.lines()[0]); p.send("4"); p.ok(lambda q: "[Worlds]" in q.sc.lines()[0] and "W" in q.text())
        p.send("\n"); p.ok(lambda q: "Play offline?" in q.text()); p.send("y"); p.ok(lambda q: "started" in q.text() or "started Play" in q.text())
        p.ok(lambda q: "--quickPlaySingleplayer" in open(flog).read(), 6)
        p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("d"); p.ok(lambda q: "Delete Play?" in q.text()); p.send("n"); assert os.path.isdir(d)
        p.send("d"); p.send("y"); p.ok(lambda q: not os.path.exists(d) and "Play" not in q.text())
        p.send("q"); assert p.exited() and p.rc == 0
    finally: p.close()
    # kill a running game (separate session, short sleep)
    d, g = mkinst(data, "Play", "Play", "1.20.1", cfg="JavaPath=" + os.path.join(root, "fakejdk", "bin", "java") + "\nOverrideJavaLocation=true\n")
    mk(d + "/patches/net.minecraft.json", json.dumps(PATCH))
    mk(data + "/mctui-accounts.json", "{\"accounts\":[]}")
    if os.path.exists(flog): os.unlink(flog)
    if os.path.exists(fpid): os.unlink(fpid)
    p = P(exe, ["-d", data], E(root, FAKE_LOG=flog, FAKE_PID=fpid, FAKE_SLEEP="3"))
    try:
        p.ok(lambda q: "Play" in q.text()); p.send("D"); p.ok(lambda q: "started Play" in q.text())
        p.ok(lambda q: "running" in q.text())
        p.send("K"); p.ok(lambda q: "Kill Play?" in q.text()); p.send("y")
        p.ok(lambda q: "running" not in q.text(), 6)
        if os.path.exists(fpid):
            pid = int(open(fpid).read().strip())
            for _ in range(50):
                try: os.kill(pid, 0); time.sleep(0.05)
                except OSError: break
            else: raise AssertionError("fake java still alive")
        p.send("q")
    finally: p.close()


def kill_hanging(root, exe):
    """games that ignore SIGTERM: killed after a while, at once by a second K, and when started without the interface"""
    data = os.path.join(root, "data"); os.makedirs(data, exist_ok=True); fpid = os.path.join(root, "fake.pid")
    java = fakejdk(root, '#!/bin/sh\ntrap "" TERM\necho $$ > "$FAKE_PID"\nexec sleep 60\n') + "/bin/java"
    d, g = mkinst(data, "Play", "Play", "1.20.1", cfg="JavaPath=" + java + "\nOverrideJavaLocation=true\n"
                  + "OverrideCommands=true\nPostExitCommand=echo POST >> post.log\n")
    mk(d + "/patches/net.minecraft.json", json.dumps(PATCH))
    env = E(root, FAKE_PID=fpid)
    p = P(exe, ["-d", data], env)
    try:
        p.ok(lambda q: "Play" in q.text())
        for n, how in enumerate(("wait", "twice", "cli")):
            if os.path.exists(fpid): os.unlink(fpid)
            if how == "cli": c = subprocess.Popen([exe, "-d", data, "-l", "Play", "-D"], env={**os.environ, **env}, stderr=subprocess.DEVNULL)
            else: p.send("D"); p.ok(lambda q: "started Play" in q.text())
            p.ok(lambda q: os.path.exists(fpid) and open(fpid).read().strip() and "running" in q.text())
            pid = int(open(fpid).read()); t = time.time()
            p.send("K"); p.send("y"); p.ok(lambda q: "stopping Play" in q.text())
            if how != "wait": time.sleep(0.5); os.kill(pid, 0); p.send("K"); p.send("y")
            p.ok(lambda q: "running" not in q.text(), 15); t = time.time() - t
            assert (9 < t < 14) if how == "wait" else t < 5, (how, t)
            try: os.kill(pid, 0); raise AssertionError("still alive: " + how)
            except ProcessLookupError: pass
            if how == "cli": assert c.wait(5) == 1
            assert open(g + "/post.log").read().count("POST") == n + 1, how
        p.send("q"); assert p.exited() and p.rc == 0
    finally: p.close()


def import_export(root, exe):
    data, a, b, ag, bg = mkbase(root)
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("x"); p.ok(lambda q: "Export to:" in q.sc.lines()[-1] and "~/Alpha.zip" in q.sc.lines()[-1]); p.send("\n")
        p.ok(lambda q: "exported to" in q.sc.lines()[-1]); zpath = os.path.join(root, "home", "Alpha.zip")
        assert os.path.exists(zpath) and "instance.cfg" in zipfile.ZipFile(zpath).namelist()
        p.send("x"); p.ok(lambda q: "Export to:" in q.sc.lines()[-1]); p.send("\n"); p.ok(lambda q: "Overwrite" in q.text()); p.send("n")
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("i"); p.ok(lambda q: "Import" in q.sc.lines()[-1]); p.send("\x1b"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("i"); p.send(zpath + "\n"); p.ok(lambda q: "imported" in q.text())
        assert os.path.exists(data + "/instances/Alpha-1/instance.cfg")
        pack = os.path.join(root, "pack.mrpack")
        mzip(pack, {"modrinth.index.json": json.dumps({"formatVersion": 1, "game": "minecraft", "name": "PackTest",
                                                       "dependencies": {"minecraft": "1.20.1"}, "files": []})})
        p.send("i"); p.send(pack + "\n"); p.ok(lambda q: "imported" in q.text())
        assert os.path.exists(data + "/instances/PackTest/instance.cfg") and "PackTest" in p.text()
        p.send("i"); p.send("/nonexistent/foo.zip\n"); p.ok(lambda q: "imported" not in q.sc.lines()[-1] and len(q.sc.lines()[-1]) > 0)
        p.send("q"); assert p.exited() and p.rc == 0
    finally: p.close()


def small(root, exe):
    data, a, b, ag, bg = mkbase(root)
    p = P(exe, ["-d", data], E(root), cols=20, rows=5)
    try:
        p.ok(lambda q: len(q.sc.lines()) == 5 and "minecraft" in q.sc.lines()[0] and "Alpha" in q.text())
        p.send("?") ; p.ok(lambda q: "Help" in q.sc.lines()[0]); p.send("\x1b"); p.ok(lambda q: "Alpha" in q.text())
        p.resize(60, 15); p.ok(lambda q: len(q.sc.lines()) == 15 and "minecraft-tui" in q.sc.lines()[0] and "no account" in q.sc.lines()[0])
        p.resize(20, 5); p.ok(lambda q: len(q.sc.lines()) == 5 and "Alpha" in q.text())
        p.send("r"); p.ok(lambda q: "Name:" in q.sc.lines()[-1]); p.resize(30, 8); p.ok(lambda q: len(q.sc.lines()) == 8 and "Name:" in q.sc.lines()[-1])
        p.send("\x15Alp\n"); p.ok(lambda q: "Alp" in q.text())
        p.resize(20, 5); p.send("l"); p.ok(lambda q: "[Mods]" in q.sc.lines()[0]); p.send("6"); p.ok(lambda q: "Minecraft ve" in q.text())
        p.send("/JVM arguments\r", 0.2); p.send("\n"); p.ok(lambda q: "JVM argum" in q.sc.lines()[-1])
        assert all(len(x) <= 20 for x in p.sc.lines()); p.send("X\x1b"); p.ok(lambda q: "JVM argum" in q.text() and "? help" in q.sc.lines()[-1])
        p.send("\x1b"); p.ok(lambda q: "minecraft" in q.sc.lines()[0]); p.send("q"); assert p.exited() and p.rc == 0
    finally: p.close()


def instops(root, exe):
    data, a, b, ag, bg = mkbase(root); log = os.path.join(root, "opened.log")
    p = P(exe, ["-d", data], E(root, **xdg(root, log)), cols=160)
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("r"); p.ok(lambda q: "Name: Alpha" in q.sc.lines()[-1]); p.send("\x15Renamed\n")
        p.ok(lambda q: "Renamed" in q.text() and 'name="Renamed"' in cfg(a))
        p.send("j"); p.send("m"); p.ok(lambda q: "Group:" in q.sc.lines()[-1]); p.send("Grp\n")
        p.ok(lambda q: "Alpha" in json.load(open(data + "/instgroups.json"))["groups"]["Grp"]["instances"])
        p.send("m"); p.ok(lambda q: "Group:" in q.sc.lines()[-1]); p.send("\x15\n")
        p.ok(lambda q: "Grp" not in open(data + "/instgroups.json").read())
        p.send("c"); p.ok(lambda q: "Name of the copy: Renamed copy" in q.sc.lines()[-1]); p.send("\n")
        p.ok(lambda q: "Renamed copy" in q.text()); cp = data + "/instances/Renamed copy"
        assert os.path.exists(cp + "/instance.cfg") and os.path.exists(cp + "/minecraft/mods/example.jar")
        p.send("o"); p.ok(lambda q: os.path.exists(log) and "instances/Alpha" in open(log).read())
        p.send("l"); p.ok(lambda q: "Renamed" in q.sc.lines()[0]); p.send("h"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        p.send("b"); p.ok(lambda q: "Search Modrinth:" in q.sc.lines()[-1]); p.send("test\n", 0.2)
        p.ok(lambda q: "https://api.modrinth.com" in q.sc.lines()[-1] or "Could not connect" in q.text())
        p.send("q"); assert p.exited() and p.rc == 0
    finally: p.close()


def open_folder_mkdir(root, exe):
    data, a, b, ag, bg = mkbase(root)
    log = os.path.join(root, "opened.log")
    p = P(exe, ["-d", data], E(root, **xdg(root, log)))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("j"); p.send("l"); p.ok(lambda q: "Beta" in q.sc.lines()[0])
        p.send("4"); p.ok(lambda q: "[Worlds]" in q.sc.lines()[0]); p.send("o")
        p.ok(lambda q: os.path.exists(log) and "saves" in open(log).read())
        assert os.path.isdir(bg + "/saves"), "saves directory was not created"
    finally: p.close()


def java_traversal(root, exe):
    data = os.path.join(root, "data"); os.makedirs(data + "/java", exist_ok=True)
    mk(data + "/bin/java", "#!/bin/sh\nexit 0\n", 0o755); mk(data + "/release", 'JAVA_VERSION="21.0.1"\n')
    p = P(exe, ["-d", data], E(root, JAVA_HOME=data + "/java/.."), cols=200)
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("J")
        p.ok(lambda q: q.sc.lines()[0].startswith("Java") and "java/../bin/java" in q.text())
        p.send("/java/..\r", 0.2); p.send("d")
        p.ok(lambda q: "only what was installed from here" in q.text())
        assert "Delete" not in p.text(), p.text()
    finally: p.close()
    assert os.path.isdir(data), "data directory was deleted"


def create_empty_name(root, exe):
    data = os.path.join(root, "data"); os.makedirs(data, exist_ok=True); mkmeta(data)
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "(empty)" in q.text()); p.send("a"); p.ok(lambda q: q.sc.lines()[0] == "Minecraft")
        p.send("j\n"); p.ok(lambda q: "Loader" in q.sc.lines()[0]); p.send("\n"); p.ok(lambda q: "Name:" in q.sc.lines()[-1])
        p.send("\x15\n"); p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0])
        assert not os.path.exists(data + "/instances") or not os.listdir(data + "/instances"), os.listdir(data + "/instances")
    finally: p.close()


def loader_without_mcver(root, exe):
    data, a, b, ag, bg = mkbase(root); mkmeta(data)
    p = P(exe, ["-d", data], E(root))
    try:
        p.ok(lambda q: "minecraft-tui" in q.sc.lines()[0]); p.send("j"); p.send("l"); p.ok(lambda q: "Beta" in q.sc.lines()[0])
        p.send("6"); p.ok(lambda q: "[Settings]" in q.sc.lines()[0]); p.send("/Loader\r", 0.2); p.send("\n")
        p.ok(lambda q: q.sc.lines()[0] == "Minecraft"); p.send("\n")
        p.ok(lambda q: "Loader" in q.sc.lines()[0]); p.send("j\n"); p.ok(lambda q: "Fabric" in q.sc.lines()[0]); p.send("\n")
        p.ok(lambda q: "[Settings]" in q.sc.lines()[0] and "Fabric" in q.text())
        pack = json.load(open(b + "/mmc-pack.json"))
        assert any(c["uid"] == "net.minecraft" and c.get("version") for c in pack["components"]), pack
    finally: p.close()


def main():
    os.makedirs(os.path.join(ROOT, "tmp"), exist_ok=True)
    tmp = tempfile.mkdtemp(dir=os.path.join(ROOT, "tmp"), prefix="main-test-")
    try:
        exe = build(tmp)
        tests = [cli, core, instops, content, settings, accounts, java_screen, create, launch, kill_hanging, import_export, small,
                 open_folder_mkdir, java_traversal, create_empty_name, loader_without_mcver]
        fails = []
        with cf.ThreadPoolExecutor(max_workers=len(tests)) as pool:
            futs = {}
            for fn in tests:
                root = os.path.join(tmp, "r_" + fn.__name__); os.makedirs(root)
                futs[pool.submit(fn, root, exe)] = fn.__name__
            for f in cf.as_completed(futs):
                name = futs[f]
                try: f.result()
                except Exception as e:
                    fails.append((name, e)); traceback.print_exc()
        if fails:
            print("FAILED:", ", ".join(n + ": " + ((str(e).splitlines() or [type(e).__name__])[0]) for n, e in fails))
            sys.exit(1)
        print("main pty tests passed")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
