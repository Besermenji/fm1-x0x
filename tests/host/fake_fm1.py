#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A stand-in for $X0X_MIDI_PYTHON in the MCP server's tests: run as  fake_fm1.py TOOL.py ARGS...  it calls that
tool's main() (tools/fm1_install.py or tools/x0x_backup.py) on a simulated X0X instead of mido. Nothing touches USB.

The device is the directory $X0X_FAKE_FM1: device.json ({"present", "identity", "playing", "unsaved", "answer"}) and image.x0b
(the project it holds; a restore writes it). Every call is added to calls.log as one line: the tool and its command."""
import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tests"))
import fm1_install as I  # noqa: E402
import x0x_backup as B  # noqa: E402
from fake_x0x import FakeX0X  # noqa: E402

I.DELAY.update(open=0, hs=0.1, hs_full=0.1, retry=0.02)
B.DELAY.update(poll=0.02, idle=0.3, ask=0.5, first=0.3)


class Absent(FakeX0X):
    """no FM-1 on the Mac: another MIDI port only"""

    def input_names(self):
        return ["IAC Driver Bus 1"]

    output_names = input_names


def main():
    d = Path(os.environ["X0X_FAKE_FM1"])
    tool, args = Path(sys.argv[1]).stem, sys.argv[2:]
    st = json.loads((d / "device.json").read_text())
    image = (d / "image.x0b").read_bytes()
    with open(d / "calls.log", "a") as f:
        f.write(f"{tool} {args[0] if args and not args[0].startswith('-') else ' '.join(args)}\n")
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
