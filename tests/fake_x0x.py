#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A simulated X0X on USB-MIDI for the tests of tools/x0x_backup.py and of the MCP server's fm1_* tools (no hardware,
no mido): its identity on the handshake, a backup streamed in backup.c's frames, a restore pulled as restore_rx()
does. Used by tests/x0x_backup_test.py, tests/x0x_backup_record.py and tests/host/fake_fm1.py."""
import queue
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import fm1_install as I  # noqa: E402
import x0x_backup as B  # noqa: E402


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
