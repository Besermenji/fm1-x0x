#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A stand-in for $X0X_MIDI_PYTHON in the MCP server's tests: run as  fake_fm1.py TOOL.py ARGS...  it calls that
tool's main() (tools/fm1_install.py, tools/x0x_backup.py or tools/fm1_play.py) on a simulated X0X instead of mido.
Nothing touches USB.

The device is the directory $X0X_FAKE_FM1: device.json ({"present", "identity", "playing", "unsaved", "answer"}) and image.x0b
(the project it holds; a restore writes it). Every call is added to calls.log as one line: the tool and its command.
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

I.DELAY.update(open=0, hs=0.1, hs_full=0.1, retry=0.02)
B.DELAY.update(poll=0.02, idle=0.3, ask=0.5, first=0.3)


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
    if not st.get("present", True):
        dev = Absent(image)
    else:
        dev = FakeX0X(image, identity=st["identity"], playing=st.get("playing", False), answer=st.get("answer", True),
                      flags=1 if st.get("unsaved") else 0)    # (bit 0: not saved: playing, or a save failed)
    mod = {"fm1_install": I, "x0x_backup": B}[tool]
    rc = mod.main(args, backend=dev, ask=lambda _p: True)
    if dev.image != image:
        (d / "image.x0b").write_bytes(dev.image)
    return rc


sys.exit(main())
