#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/x0x_backup.py against a simulated X0X (no hardware, no mido; after Polly's test). Its stored project is the
image the device's code made in tests/backup_test.c (firmware/src/backup.c's format, read by the tool's parser); it
streams a backup in backup.c's frames (128 bytes, then the end frame) and pulls a restore as restore_rx() does (the
head, each record, its payload in 512s, the tail, then the question and the result). Checked: the backup written
byte for byte; a restore sent whole and taken only on SEL; playing (STOP FIRST), HOME, a damaged file, another
version's and Polly's (nothing sent), not X0X, X0X's own releases, ours before 1.4, an X0X that stops asking; the
data formats: another one than the FM-1's, mixed, another magic and a dev build (nothing sent), a backup the FM-1
could not take back (warned), and the tool's table against x0x.h.
Run from the repo root:  python3 tests/x0x_backup_test.py IMAGE"""
import io
import os
import queue
import re
import shutil
import struct
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import fm1_install as I  # noqa: E402
import x0x_backup as B  # noqa: E402

I.DELAY.update(open=0, hs=0.1, hs_full=0.1, retry=0.02)
B.DELAY.update(poll=0.02, idle=0.3, ask=0.5, first=0.3)
failed = 0


def ok(cond, what):
    global failed
    print(f"{what:<66} {'ok' if cond else 'FAIL'}")
    failed += not cond


class Link:
    def __init__(self, dev):
        self.dev, self.q, self.lost = dev, queue.Queue(), False

    def send(self, pkt):
        self.dev.rx(self, bytes(pkt))
        return True

    def read(self, timeout):
        try:
            return self.q.get(timeout=max(timeout, 0))
        except queue.Empty:
            return None

    def drain(self):
        while not self.q.empty():
            self.q.get_nowait()

    def close(self):
        pass


def dev_frame(cmd, body):
    """backup.c's bu_frame"""
    n = len(body)
    return b"\xF0" + I.pack7(bytes([0, 0x59, cmd, n & 0xFF, n >> 8, 0]) + body + bytes([~sum(body) & 0xFF])) + b"\xF7"


class FakeX0X:
    def __init__(self, image, identity="FM-1_8010500", playing=False, answer=True, stall_after=None, flags=0):
        self.image, self.identity, self.playing, self.answer = image, identity, playing, answer
        self.stall_after, self.flags = stall_after, flags
        self.req, self.asked, self.pull, self.wanted, self.reads = None, 0, None, None, 0

    def input_names(self):
        return ["X0X FM-1"]

    output_names = input_names

    def open(self, i, o):
        return Link(self)

    # ---- backup: the stored image in 128-byte frames, then the end frame (bu_step)
    def stream(self, link):
        img = bytearray(self.image)
        if self.flags:                            # (playing: flagged in the head)
            img[8] = self.flags
            img[12:16] = struct.pack("<I", zlib.crc32(img[:12]))
            img[-4:] = struct.pack("<I", zlib.crc32(img[:-4]))
        for off in range(0, len(img), 128):
            link.q.put(dev_frame(B.BU_REQ, struct.pack("<I", off) + bytes(img[off:off + 128])))
        link.q.put(dev_frame(B.BU_END, struct.pack("<IIBB", len(img), zlib.crc32(img), 0, self.flags)))

    # ---- restore: restore_rx()'s reads
    def puller(self, n, crc):
        if self.playing:
            yield (B.FAIL_ADDR | B.PLAYING, 8)
            return
        got = bytearray((yield (0, 16)))
        pos = 16
        for _ in range(B.NOBJ):
            r = yield (pos, 8)
            got += r
            ln = struct.unpack_from("<H", r, 2)[0]
            pos += 8
            for k in range(0, ln, 512):
                got += (yield (pos + k, min(512, ln - k)))
            pos += ln
        got += (yield (pos, 4))
        if len(got) != n or zlib.crc32(got) != crc:
            yield (B.FAIL_ADDR | 6, 8)
            return
        try:
            B.parse(bytes(got))
        except B.BackupError:
            yield (B.FAIL_ADDR | 5, 8)
            return
        yield (B.ASK_ADDR, 8)
        self.asked += 1
        if not self.answer:
            yield (B.FAIL_ADDR | B.DECLINED, 8)
            return
        self.image = bytes(got)
        yield (B.OK_ADDR, 8)

    def ask(self, link, addr, n):
        q = bytes([0]) + addr.to_bytes(4, "little") + bytes([n & 0xFF, n >> 8, 0])
        link.q.put(b"\xF0" + I.pack7(bytes([0, 0x59, 0x30, 8, 0, 0]) + q + bytes([~sum(q) & 0xFF])) + b"\xF7")
        self.wanted = (addr, n)

    def next(self, link, data):
        try:
            addr, n = self.pull.send(data)
        except StopIteration:
            self.pull = None
            return
        self.ask(link, addr, n)

    def rx(self, link, d):
        if d == I.HS_QUERY:
            t = self.identity.encode()
            link.q.put(b"\xF0" + I.pack7(bytes([0, 0x59, 0x11, 0, 0, 0]) + t + bytes(28 - len(t))) + b"\xF7")
            return
        f = B.parse_frame(d)
        if f and f[0] == B.BU_REQ and f[1] == B.MAGIC:
            self.stream(link)
            return
        if f and f[0] == B.RS_REQ and len(f[1]) == 8:   # ota_take()'s checks passed; the request
            self.req = struct.unpack("<II", f[1])
            self.pull = self.puller(*self.req)
            self.next(link, None)
            return
        u = I.unpack7(d[1:-1])
        if self.pull and self.wanted and len(u) >= 15 and u[2] == 0x30:
            addr, n = self.wanted
            if int.from_bytes(u[7:11], "little") != addr or u[11] | u[12] << 8 != n:
                return
            self.reads += 1
            if self.stall_after is not None and self.reads > self.stall_after:
                return                            # (stops asking)
            self.next(link, bytes(u[14:14 + n]))


img = open(sys.argv[1], "rb").read()
flags, objs = B.parse(img)
ok(len(objs) == 6 and [o for o, _ in objs] == [0, 1, 2, 3, 5, 6], "the device's image (backup_test) parses: 6 parts")
tmp = tempfile.mkdtemp()
path = os.path.join(tmp, "x0x.x0b")

dev = FakeX0X(img)
out = io.StringIO()
rc = B.main(["backup", path], backend=dev, out=out)
ok(rc == 0 and open(path, "rb").read() == img and "done" in out.getvalue(), "backup: exit 0, the file byte for byte")
out = io.StringIO()
ok(B.main(["info", path], out=out) == 0 and "settings" in out.getvalue() and "motion" in out.getvalue(),
   "info: the file's parts")
out = io.StringIO()
dev = FakeX0X(img, flags=1)
rc = B.main(["backup", path + "2"], backend=dev, out=out)
ok(rc == 0 and "not saved" in out.getvalue(), "backup with changes not saved (playing): written, the note said")

other = B.build([(o, d[::-1] if d else b"x" * 10) for o, d in objs])   # another project on the device
dev = FakeX0X(other)
out = io.StringIO()
rc = B.main(["restore", path, "--yes"], backend=dev, out=out)
ok(rc == 0 and dev.image == img and "done" in out.getvalue(), "restore: exit 0, the device holds the backup")
ok(dev.req == (len(img), zlib.crc32(img)) and dev.asked == 1, "... the request: its size and CRC-32; asked once")
ok("SEL yes" in out.getvalue(), "... the host says to answer on the FM-1")

dev = FakeX0X(other, playing=True)
ok(B.main(["restore", path, "--yes"], backend=dev, out=io.StringIO()) == B.EXIT["playing"] and dev.image == other,
   "playing: STOP FIRST (exit 5), nothing changed")
dev = FakeX0X(other, answer=False)
ok(B.main(["restore", path, "--yes"], backend=dev, out=io.StringIO()) == 1 and dev.image == other and dev.asked == 1,
   "HOME on the FM-1: exit 1, nothing changed")
bad = bytearray(img)
bad[len(bad) // 2] ^= 1
open(path + ".bad", "wb").write(bad)
dev = FakeX0X(other)
ok(B.main(["restore", path + ".bad", "--yes"], backend=dev, out=io.StringIO()) == 2 and dev.req is None,
   "a damaged file: refused here (exit 2), nothing sent")
for what, magic, ver, want in (("another version (2)", B.MAGIC, 2, "another version"),
                               ("Polly's backup", b"PLYB", 2, "Polly")):
    o = bytearray(img)                            # its CRCs right
    o[0:4] = magic
    struct.pack_into("<H", o, 4, ver)
    struct.pack_into("<I", o, 12, zlib.crc32(o[:12]))
    struct.pack_into("<I", o, len(o) - 4, zlib.crc32(o[:-4]))
    open(path + ".o", "wb").write(o)
    dev = FakeX0X(other)
    msg = io.StringIO()
    rc = B.main(["restore", path + ".o", "--yes"], backend=dev, out=msg)
    try:
        B.parse(bytes(o))
        said = ""
    except B.BackupError as e:
        said = str(e)
    ok(rc == 2 and dev.req is None and dev.image == other and want in said,
       f"{what}: refused here (exit 2), nothing sent: {said[:30]}")
ok(B.VERSION == 1 and struct.unpack_from("<H", img, 4)[0] == 1, "the device's backups: version 1")
dev = FakeX0X(other, identity="FM-1_3000401")
ok(B.main(["restore", path, "--yes"], backend=dev, out=io.StringIO()) == I.EXIT["model"] and dev.image == other,
   "not X0X (Polly's identity): refused")

# ---- the data formats: 1.4 saved format 1, 1.5 format 2 (the device's image, backup_test)
def restamped(fmt, only=None):
    """the image's objects with the sound's and the stream's format words set (only: of these objects)"""
    return B.build([(o, struct.pack("<I", fmt) + d[4:] if d and o and (only is None or o in only) else d)
                    for o, d in objs])


def run(args, dev):
    msg, err = io.StringIO(), io.StringIO()
    old, sys.stderr = sys.stderr, err
    try:
        rc = B.main(args, backend=dev, out=msg)
    finally:
        sys.stderr = old
    return rc, msg.getvalue() + err.getvalue()


ok(B.data_formats(objs) == [2] and B.settings_ok(objs), "the device's image: data format 2, this build's settings")
rc, said = run(["info", path], None)
ok(rc == 0 and "data format 2: restores into X0X 1.5 and later" in said, "info: the data format and where it goes")
v1 = path + ".v1"
open(v1, "wb").write(restamped(1))
rc, said = run(["info", v1], None)
ok(rc == 0 and "data format 1: restores into X0X 1.4.x only" in said, "info: a 1.4 backup")
for what, file, ident, want in (("a 1.4 backup into 1.5", v1, "FM-1_8010500", "data format 1"),
                                ("a 1.5 backup into 1.4.1", path, "FM-1_8010401", "runs 1.4.1, data format 1"),
                                ("a restore into a dev build", path, "FM-1_800", "dev build")):
    dev = FakeX0X(other, identity=ident)
    rc, said = run(["restore", file, "--yes"], dev)
    ok(rc == 2 and dev.req is None and dev.image == other and want in said, f"{what}: refused, nothing sent")
dev = FakeX0X(other, identity="FM-1_8010401")
ok(run(["restore", v1, "--yes"], dev)[0] == 0 and dev.image == open(v1, "rb").read(), "a 1.4 backup into 1.4.1")
dev = FakeX0X(other, identity="FM-1_8010600")
ok(run(["restore", path, "--yes"], dev)[0] == 0 and dev.image == img, "a 1.5 backup into a later release")
ok(B.format_of((1, 6, 0)) == 2, "1.6 stays on data format 2: its new voices sit behind the engine tag")
ok(B.format_of((1, 7, 0)) == 2, "1.7 stays on data format 2: FM sits behind the engine tag, the slots took no format")
empty = path + ".set"
open(empty, "wb").write(B.build([(o, d if o == 0 else b"") for o, d in objs]))
dev = FakeX0X(other, identity="FM-1_8010401")
ok(run(["restore", empty, "--yes"], dev)[0] == 0, "settings only: no data format to differ")
for what, image, want in (("mixed data formats", restamped(1, only={1}), "mixes data formats (1, 2)"),
                          ("a data format of the future", restamped(9), "does not know"),
                          ("another magic", B.build([(o, d[:4] + b"X0X0" + d[8:] if o == 0 else d) for o, d in objs]),
                           "another format")):
    open(path + ".m", "wb").write(image)
    dev = FakeX0X(other)
    rc, said = run(["restore", path + ".m", "--yes"], dev)
    ok(rc == 2 and dev.req is None and dev.asked == 0 and want in said, f"{what}: refused, nothing sent")
dev = FakeX0X(restamped(1))                       # flashed to 1.5, nothing saved since
rc, said = run(["backup", path + ".stale"], dev)
ok(rc == 1 and open(path + ".stale", "rb").read() == restamped(1) and "Press SAVE" in said,
   "a project the FM-1's firmware does not load: written, warned (exit 1)")
dev = FakeX0X(img, identity="FM-1_800")
ok(run(["backup", path + ".dev"], dev)[0] == 0, "a dev build backs up")
for what, ident, want in (("X0X's own release", "FM-1_9001008", "X0X's own release"),
                          ("our 1.3.2", "FM-1_8010302", "needs 1.4 or later")):
    for args in (["backup", path + ".no"], ["restore", path, "--yes"]):
        dev = FakeX0X(img, identity=ident)
        rc, said = run(args, dev)
        ok(rc == I.EXIT["model"] and dev.req is None and want in said and not os.path.exists(path + ".no"),
           f"{what}, {args[0]}: refused")

head = (ROOT / "firmware/src/app/x0x.h").read_text()


def defined(name):
    return int(re.search(rf"#define {name} +(0x[0-9A-Fa-f]+|\d+)u", head)[1], 0)


ok((B.PROJ_MAGIC, B.SET_FORMAT, B.DATA_FORMATS[-1][1]) ==
   (defined("PROJ_MAGIC"), defined("SET_FORMAT"), defined("DATA_FORMAT")),
   "the tool's formats are x0x.h's (a new one: a DATA_FORMATS line)")
table = "[" + ", ".join("[[%d, %d, %d], %d]" % (*v, f) for v, f in B.DATA_FORMATS) + "]"
ok(f"const DATA_FORMATS = {table};" in (ROOT / "web/backup/index.html").read_text(), "... and the web page's")

dev = FakeX0X(other, stall_after=5)
ok(B.main(["restore", path, "--yes"], backend=dev, out=io.StringIO()) == I.EXIT["stopped"] and dev.image == other,
   "the FM-1 stops asking: exit 4, nothing changed")
dev = FakeX0X(other)
ok(B.main(["restore", path], backend=dev, out=io.StringIO(), ask=lambda p: False) == 1 and dev.req is None,
   "not confirmed here: cancelled, nothing sent")
shutil.rmtree(tmp)
print("x0x backup test %s" % ("FAILED" if failed else "passed"))
sys.exit(1 if failed else 0)
