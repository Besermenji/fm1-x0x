#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A stand-in for $X0X_MIDI_PYTHON in the MCP server's tests: run as  fake_fm1.py TOOL.py ARGS...  it calls that
tool's main() (tools/fm1_install.py, tools/x0x_backup.py or tools/fm1_play.py) on a simulated X0X instead of mido.
Nothing touches USB.

The device is the directory $X0X_FAKE_FM1: device.json ({"present", "identity", "playing", "unsaved", "answer", "loader",
"flash"}) and image.x0b (the project it holds; a restore writes it). "loader": it is in the update loader (an update cut
off: it answers as ota-IDENTITY on the port "Felucca Update"). "flash": "cut": the cable goes in the middle of the write;
"flash": "noloader": after the check the update loader never appears (the port goes: the installer's exit 5).
fm1_install.py PACKAGE flashes it: the check, the loader, the write, and the package's identity, which device.json then
holds (the project in image.x0b is not touched). Every call is added to calls.log as one line: the tool and its command.
fm1_play's output port is a list: each message it sends is added to sent.log as "seconds-on-the-clock status data..."
(hex), and "closed" when the port is closed. The port's name is "X0X FM-1" (device.json "present": false: "IAC Driver
Bus 1" only)."""
import json
import os
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tests"))
import fm1_install as I  # noqa: E402
import fm1_play as P  # noqa: E402
import x0x_backup as B  # noqa: E402
from fake_x0x import FakeX0X  # noqa: E402

I.DELAY.update(open=0, hs=0.1, hs_full=0.1, retry=0.02, start=0.01, reply=0, loader=0.01, reboot=0.01, poll=0.05,
               idle_check=0.4, idle_write=0.4, wait_loader=2, wait_reboot=2)
B.DELAY.update(poll=0.02, idle=0.3, ask=0.5, first=0.3)


class Flasher(FakeX0X):
    """an X0X that takes an update (fm1_install.py: the device asks, the host answers): running -> after the check the
    update loader -> after the write the package's identity. The cut: the cable goes after three reads of the write."""

    def __init__(self, image, st, package=None, **kw):
        loader = st.get("loader", False)
        super().__init__(image, identity=("ota-" if loader else "") + st["identity"], **kw)
        self.cut, self.noloader = st.get("flash") == "cut", st.get("flash") == "noloader"
        self.queue, self.waiting, self.gone, self.links, self.writes = [], None, False, [], 0
        self.logical = self.product = None
        if package:
            raw = Path(package).read_bytes()
            self.product, self.logical = I.product_of(raw), I.logical_image(raw)

    def input_names(self):
        return [] if self.gone else ["Felucca Update" if self.identity.startswith("ota-") else "X0X FM-1"]

    output_names = input_names

    def open(self, i, o):
        link = super().open(i, o)
        self.links.append(link)
        return link

    def step(self, link):
        if not self.queue:
            return
        self.waiting = addr, n = self.queue.pop(0)
        u = bytearray([0, 0x59, 0x30, 0, 0, 0, 0]) + addr.to_bytes(4, "little") + bytes([n & 0xFF, n >> 8, 0])
        u.append(~sum(u[6:14]) & 0xFF)
        link.q.put(b"\xF0" + I.pack7(u) + b"\xF7")

    def rx(self, link, d):
        if d == I.UPGRADE and self.logical:
            self.queue = ([(k * 512, 512) for k in range(6)] + [(I.FINISH_WRITE, 8)] if self.identity.startswith("ota-")
                          else [(0, 64), (0x40, 160), (0x1000, 512), (I.FINISH_CHECK, 8)])
            self.step(link)
        elif self.waiting:
            u = I.unpack7(d[1:-1])
            if len(u) < 15 or u[2] != 0x30:
                return
            addr, n = self.waiting
            self.waiting = None
            if addr == I.FINISH_CHECK and self.noloader:
                self.gone = True                                 # (nothing comes back)
                for lk in self.links:
                    lk.lost = True
            elif addr == I.FINISH_CHECK:
                self.identity = "ota-" + self.identity           # (the loader is another port)
            elif addr == I.FINISH_WRITE:
                self.identity = self.product
            elif self.identity.startswith("ota-"):
                self.writes += 1
                if self.cut and self.writes >= 3:
                    self.gone = True
                    for lk in self.links:
                        lk.lost = True
                    return
                self.step(link)
            else:
                self.step(link)
        else:
            super().rx(link, d)


class Absent(FakeX0X):
    """no FM-1 on the Mac: another MIDI port only"""

    def input_names(self):
        return ["IAC Driver Bus 1"]

    output_names = input_names


class FakeOut:
    """fm1_play's backend: the output ports of a Mac with an FM-1 (or without), the messages sent kept in sent.log"""

    def __init__(self, d, present):
        self.log, self.names = d / "sent.log", ["X0X FM-1"] if present else ["IAC Driver Bus 1"]

    def output_names(self):
        return self.names

    def open_out(self, name):
        log = self.log

        class Port:
            def send(self, msg):
                with open(log, "a") as f:
                    f.write(f"{time.monotonic():.4f} " + " ".join(f"{b:02X}" for b in msg) + "\n")

            def close(self):
                with open(log, "a") as f:
                    f.write("closed\n")

        return Port()


def main():
    d = Path(os.environ["X0X_FAKE_FM1"])
    tool, args = Path(sys.argv[1]).stem, sys.argv[2:]
    st = json.loads((d / "device.json").read_text())
    image = (d / "image.x0b").read_bytes()
    with open(d / "calls.log", "a") as f:
        f.write(f"{tool} {args[0] if args and not args[0].startswith('-') else ' '.join(args)}\n")
    if tool == "fm1_play":
        return P.main(args, backend=FakeOut(d, st.get("present", True)))
    pkg = next((a for a in args if not a.startswith("-") and Path(a).is_file()), None) if tool == "fm1_install" else None
    if not st.get("present", True):
        dev = Absent(image)
    else:
        dev = Flasher(image, st, pkg, playing=st.get("playing", False), answer=st.get("answer", True),
                      flags=1 if st.get("unsaved") else 0)    # (bit 0: not saved: playing, or a save failed)
    mod = {"fm1_install": I, "x0x_backup": B}[tool]
    rc = mod.main(args, backend=dev, ask=lambda _p: True)
    if dev.image != image:
        (d / "image.x0b").write_bytes(dev.image)
    if isinstance(dev, Flasher) and pkg:                  # what the update left: the loader, or the package's identity
        loader = dev.identity.startswith("ota-")
        st.update(identity=dev.identity[4:] if loader else dev.identity, loader=loader)
        st.pop("flash", None)
        (d / "device.json").write_text(json.dumps(st))
    return rc


sys.exit(main())
