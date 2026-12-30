#!/usr/bin/env python3
"""The FTP sync, run natively against ftpd.py, well-behaved and otherwise:  python3 verify_sync.py"""
import concurrent.futures
import os
import subprocess
import sys
import tempfile
import time

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
import art
import ftpd

PICS = {k: v[0] for k, v in art.make().items() if k in ("1 Sphere", "2 Night", "3 Rings", "4 Chart")}
OLD = PICS["3 Rings"]
tmp = tempfile.TemporaryDirectory()
exe = os.path.join(tmp.name, "sync_test")
serial = iter(range(1000))


def put(folder, files, when=None):
    os.makedirs(folder, exist_ok=True)
    for n, d in files.items():
        p = os.path.join(folder, n)
        open(p, "wb").write(d)
        if when:
            os.utime(p, (when, when))


def look(folder):
    return {n: open(os.path.join(folder, n), "rb").read() for n in os.listdir(folder)} if os.path.isdir(folder) else None


class Case:
    """A server with four pictures, and a Mac with one stale picture and somebody's notes."""

    def __init__(self, fault="", pics=PICS, local=None, images=True):
        self.dir = os.path.join(tmp.name, str(next(serial)))
        self.remote, self.app = os.path.join(self.dir, "ftp", "MAC", "pics"), os.path.join(self.dir, "app")
        put(self.remote, pics, time.time() - 86400 * 3)
        os.makedirs(os.path.join(self.remote, "A folder"))
        put(self.app, {"Beside the app": OLD})
        self.images = os.path.join(self.app, "Images")
        self.before = {"Stale": OLD, "Read Me": b"Do not delete me"} if local is None else local
        if images:
            put(self.images, self.before)
        self.server = ftpd.Server(os.path.join(self.dir, "ftp"), fault)

    def run(self, *extra, abandon=False, user="easel", password="test", folder="/MAC/pics", env=None):
        r = subprocess.run([exe, self.app, "127.0.0.1:%d" % self.server.port, user, password, folder] +
                           [str(e) for e in extra], capture_output=True, text=True, errors="replace",
                           env=dict(os.environ, **(env or {})), timeout=50)
        assert r.returncode == 0, r.stderr[-3000:]
        self.text, a, d, f, ok = r.stdout.strip().rsplit("|", 4)
        self.counts, self.ok = (int(a), int(d), int(f)), ok == "1"
        assert os.path.exists(os.path.join(self.app, "Beside the app")), "deleted something outside Images"
        self.after = look(self.images)
        if self.after is not None:
            assert not [n for n in self.after if n.startswith(".")], "left a partial download"
        assert abandon or "RUDE" not in self.server.commands, "dropped a data connection instead of closing it"
        return self


NOTES = {"Read Me": b"Do not delete me"}
MIRROR = dict(PICS, **NOTES)


def mirrored(fault, *extra):
    def test():
        c = Case(fault).run(*extra)
        assert c.after == MIRROR and c.counts == (4, 1, 0) and c.ok, (c.text, c.counts, sorted(c.after))
        return c.text
    return test


def untouched(fault, say, **kw):
    """Nothing may be deleted, and the message should say what happened."""
    def test():
        c = Case(fault).run(**kw)
        assert c.after == c.before and not c.ok and say in c.text, (c.text, c.counts, sorted(c.after))
        return c.text
    return test


def second_time():
    c = Case().run()
    n = len(c.server.commands)
    c.run()
    assert c.counts == (0, 0, 0) and c.ok and not [x for x in c.server.commands[n:] if x.startswith("RETR")], c.text
    return c.text


def changes():
    c = Case().run()
    put(c.remote, {"1 Sphere": PICS["2 Night"]}, time.time() - 86400 * 3)       # another size
    put(c.remote, {"3 Rings": PICS["3 Rings"][::-1]}, time.time() - 86400)      # same size, another date
    put(c.remote, {"New one": OLD}, time.time() - 86400 * 400)                  # listed with a year
    os.remove(os.path.join(c.remote, "4 Chart"))
    c.run()
    assert c.counts == (3, 1, 0) and c.after == dict(look_files(c.remote), **NOTES), (c.text, c.counts)
    c.run()
    assert c.counts == (0, 0, 0), c.text
    return "changed, dated, added and removed files all followed"


def look_files(folder):
    return {n: open(os.path.join(folder, n), "rb").read() for n in os.listdir(folder)
            if os.path.isfile(os.path.join(folder, n))}


def names():
    long1, long2 = "A picture with a very long name number 1", "A picture with a very long name number 2"
    c = Case(pics={long1: PICS["1 Sphere"], long2: OLD, "caf\u00e9: noir": OLD, "Same": OLD, "SAME": PICS["1 Sphere"],
                   ".uploading": OLD, "two  spaces": OLD}).run()
    got = {n: d for n, d in c.after.items() if n != "Read Me"}
    assert len(got) == 6 and all(len(n) <= 31 and ":" not in n and n.isascii() for n in got), sorted(got)
    assert len({n.lower() for n in got}) == 6 and "two  spaces" in got, sorted(got)
    first = sorted(got)
    c.run()
    assert c.counts == (0, 0, 0) and sorted(n for n in c.after if n != "Read Me") == first, c.text
    return ", ".join(first)


def no_folder_yet():
    c = Case(images=False).run()
    assert c.after == PICS and c.counts == (4, 0, 0), c.text
    c = Case("empty", images=False).run()
    assert c.after is None, "made a folder for nothing"
    return "Images made only when there is something to put in it"


def one_bad(fault):
    def test():
        c = Case(fault).run()
        want = {n: d for n, d in MIRROR.items() if n != "2 Night"}
        assert c.after == want and c.counts == (3, 1, 1) and not c.ok, (c.text, c.counts, sorted(c.after))
        return c.text
    return test


def keeps_old_version():
    c = Case("file cut", local={"2 Night": OLD}).run()
    assert c.after["2 Night"] == OLD, "lost the old picture when the new one failed"
    return c.text


def interrupted(fault):
    def test():
        c = Case(fault).run()
        assert c.after == MIRROR and c.ok, (c.text, sorted(c.after))
        assert c.server.connections == (3 if fault == "refuse twice" else 2)
        fetched = [x for x in c.server.commands if x.startswith("RETR 1")]
        assert len(fetched) == 1, "fetched something twice"
        return "%s (%d connections)" % (c.text, c.server.connections)
    return test


def disk_full():
    c = Case().run(abandon=True, env={"SPACE": "20000"})
    assert "disk is full" in c.text and "Stale" in c.after and not c.ok, c.text
    return c.text


def stopped():
    for n in (1, 3, 8, 15, 20, 25, 30, 33, 36, 40, 45, 50, 60):
        c = Case().run(0, n, abandon=True)
        assert all(c.after[k] == MIRROR.get(k, OLD) for k in c.after), n
    return "at 13 different points: no partial files, connections or memory left"


def many():
    c = Case(pics={"Picture %04d" % i: OLD for i in range(300)}).run()
    assert c.counts == (300, 1, 0), c.text
    c = Case(pics={"P%04d" % i: b"" for i in range(1005)}, local={"Stale": OLD})
    c.run()
    assert "Stale" in c.after and not c.ok, "deleted on the strength of an incomplete list"
    return "300 files; and past the 1000 limit nothing is deleted"


def nobody_home():
    c = Case()
    c.server.port = 1
    c.run()
    assert c.after == c.before and "Can't connect" in c.text, c.text
    return c.text


TESTS = {
    "a plain sync": mirrored(""),
    "second time, nothing to do": second_time,
    "changes on the server": changes,
    "awkward names": names,
    "no Images folder yet": no_folder_yet,
    "one byte at a time": mirrored("slow replies", 1),
    "seven bytes at a time": mirrored("", 7),
    "multi-line greeting": mirrored("long greeting"),
    "a container's own address in PASV": mirrored("container address"),
    "226 before the data": mirrored("early 226"),
    "a 'total' line": mirrored("total"),
    "links in the folder": mirrored("links"),
    "no reply to QUIT": mirrored("no goodbye"),
    "empty folder": lambda: check_empty(),
    "wrong password": untouched("", "refused the login: 530", password="nope"),
    "no such folder": untouched("", "No folder on the picture server called /MAC/nope", folder="/MAC/nope"),
    "no passive mode": untouched("no pasv", "no passive mode"),
    "server busy": untouched("busy", "busy"),
    "listing cut off": untouched("listing cut", "listing broke off"),
    "silent server": untouched("silent", "stopped answering"),
    "nobody home": nobody_home,
    "a file it won't give us": one_bad("one forbidden"),
    "a file cut off": one_bad("file cut"),
    "a file cut off, says all is well": one_bad("file cut quietly"),
    "a file that grew": one_bad("file grew"),
    "a failed update keeps the old one": keeps_old_version,
    "refused twice, then works": interrupted("refuse twice"),
    "connection dies mid-file": interrupted("dies"),
    "connection stalls mid-file": interrupted("stalls"),
    "disk full": disk_full,
    "stopped part-way": stopped,
    "many files": many,
    "a line it can't read": lambda: not_understood("strange line"),
    "listing cut mid-line, says all is well": lambda: not_understood("listing cut quietly"),
}


def check_empty():
    c = Case("empty").run()
    assert c.after == c.before and "empty" in c.text, c.text
    return c.text


def not_understood(fault):
    c = Case(fault).run()
    assert "Stale" in c.after and c.counts[1] == 0 and not c.ok, (c.text, c.counts)
    return c.text


def attempt(item):
    try:
        return item[0], True, item[1]()
    except Exception as e:                              # noqa: BLE001
        return item[0], False, "%s: %s" % (type(e).__name__, e)


subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-function", "-Wno-unused-parameter",
                "-Wno-multichar", "-D_GNU_SOURCE", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                os.path.join(here, "sync_test.c"), "-o", exe], check=True)
bad = 0
with concurrent.futures.ThreadPoolExecutor(16) as pool:
    for name, ok, text in pool.map(attempt, TESTS.items()):
        print("%s %-40s %s" % ("ok  " if ok else "FAIL", name, text))
        bad += not ok
print("FAILED %d" % bad if bad else "all ok (%d)" % len(TESTS))
sys.exit(bad != 0)
