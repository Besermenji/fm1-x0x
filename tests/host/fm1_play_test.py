#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/fm1_play.py, with a fake port (nothing touches USB, mido is not needed):
 - a step chart as notes: the timing, the velocity of accents, slides as overlapping notes, ties, rests, loops, rates;
   the same as what the simulator's NOTES OUT sent for that chart (checked by hand at 120 BPM, see the comment);
 - only channel messages: clock, Start, Continue, Stop, SysEx and the other system bytes are refused, by the
   message check, the sender and the player, with nothing sent and the port not even opened;
 - the player's own time: the messages go out when the events say (a fast tempo, 275 BPM), and a stop lets go of
   what sounds;
 - the CC names and numbers are the firmware's (engine.c BASS_CC and STAB_CC0, the enums of bass303.h and stab.h);
 - a PC message is a PC on its channel, a CC is a CC on its channel; no FM-1 on the Mac says so (exit 3)."""
import io
import json
import random
import re
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import fm1_play as P  # noqa: E402
import x0x_song as xs  # noqa: E402

fails = []


def check(ok, what):
    print(("  ok  " if ok else "  FAIL ") + what)
    if not ok:
        fails.append(what)


def hexes(ev):
    return [(round(t * 1000, 1), " ".join(f"{b:02X}" for b in m)) for t, m in ev]


# ---- a chart as notes. 120 BPM, 1/16: a step is 125 ms; C2 is MIDI 36 (24), E2 40 (28), G2 43 (2B), C3 48 (30). The
# simulator's NOTES OUT for this chart at 120 BPM (a run of x0x_host with GLO > NOTES OUT on), against its first note-on:
#   +0 on C2 127 | +122 on E2 90, off C2 | +307 off E2 | +499 on G2 90 | +748 on C3 90, off G2 | +810 off C3
steps = xs.chart_parse("C2^~ E2 - . G2 -~ C3 .")
ev, end = P.chart_events(steps, 120, 2)
check(hexes(ev) == [(0.0, "91 24 7F"), (125.0, "91 28 5A"), (125.0, "81 24 00"), (312.5, "81 28 00"), (500.0, "91 2B 5A"),
                    (750.0, "91 30 5A"), (750.0, "81 2B 00"), (812.5, "81 30 00")] and end == 1.0,
      "a chart with an accent, a slide, a tie, a rest and a slide through a tie: the simulator's notes and times")
check([m[2] for _, m in ev if m[0] == 0x91 and m[2]] == [127, 90, 90, 90], "an accent is velocity 127, the others 90")
check(hexes(P.chart_events(steps, 120, 4)[0])[0] == (0.0, "93 24 7F"), "channel 4 is status 3 (0x93)")

# a slide: the new note first, then the old one's note-off (overlapping notes); on the same pitch, no note-off
ev, _ = P.chart_events(xs.chart_parse("C2~ C2 ."), 120, 2)
check(hexes(ev) == [(0.0, "91 24 5A"), (125.0, "91 24 5A"), (187.5, "81 24 00")],
      "a slide into the same note is a note-on again and no note-off in between")
ev, _ = P.chart_events(xs.chart_parse("C2~ E2~ G2 ."), 120, 2)
check(hexes(ev)[:5] == [(0.0, "91 24 5A"), (125.0, "91 28 5A"), (125.0, "81 24 00"), (250.0, "91 2B 5A"),
                        (250.0, "81 28 00")], "two slides in a row: each new note first, then the old one's note-off")
# a tie holds; one with nothing sounding is a note of its own
ev, _ = P.chart_events(xs.chart_parse("C2 - - ."), 120, 2)
check(hexes(ev) == [(0.0, "91 24 5A"), (312.5, "81 24 00")], "a note and two ties: one note, off half a step into the last")
ev, _ = P.chart_events(xs.chart_parse("C2 . -^ ."), 120, 2)
check(hexes(ev) == [(0.0, "91 24 5A"), (62.5, "81 24 00"), (250.0, "91 24 7F"), (312.5, "81 24 00")],
      "a tie after a rest sounds as a note of its own, with its accent")
ev, _ = P.chart_events(xs.chart_parse("C2~ ."), 120, 2)
check(hexes(ev) == [(0.0, "91 24 5A"), (125.0, "81 24 00")], "a slide into a rest is let go at the rest")
# loops and the end of a held line
ev, end = P.chart_events(xs.chart_parse("C2 E2~"), 120, 2, loops=2)
check(hexes(ev) == [(0.0, "91 24 5A"), (62.5, "81 24 00"), (125.0, "91 28 5A"), (250.0, "91 24 5A"), (250.0, "81 28 00"),
                    (312.5, "81 24 00"), (375.0, "91 28 5A"), (500.0, "81 28 00")] and end == 0.5,
      "two loops: the second starts at the end of the first, and the held last note is let go at the very end")
ev, end = P.chart_events(xs.chart_parse("C2 D2"), 90, 2, "1/16T")
check(abs(end - 2 * 60 / 90 * 4 / 24) < 1e-9 and abs(ev[2][0] - 60 / 90 * 4 / 24) < 1e-9, "1/16T: a step of 4 clocks of 24 a beat")
ev, _ = P.chart_events(xs.chart_parse("C2 B7^"), 120, 2, transpose=24)
check([m[1] for _, m in ev if m[0] == 0x91] == [60, 127], "transpose moves the notes (and stays within 0-127)")
# every chart: only channel messages, in time order, every note-on ended
rng = random.Random(1)
ok = True
for _ in range(200):
    toks = [rng.choice([".", "C2", "D#2^", "G1~", "F3^~", "-", "-~", "-^", "A#4"]) for _ in range(rng.randint(1, 16))]
    toks[0] = rng.choice(["C2", "G1~", "F3^"])
    st = xs.chart_parse(" ".join(toks))
    ev, end = P.chart_events(st, rng.choice([60, 120, 275]), rng.randint(1, 16), rng.choice(list(P.TICKS)), rng.randint(1, 3))
    held = set()
    for t, m in ev:
        P.check_message(m)
        ok &= m[0] < 0xF0 and m[0] >> 4 in (8, 9)
        if m[0] >> 4 == 9:
            held.add(m[1])
        else:
            held.discard(m[1])
    ok &= not held and [t for t, _ in ev] == sorted(t for t, _ in ev) and ev[-1][0] <= end + 1e-9
check(ok, "200 random charts: channel messages only, in time order, and every note is ended by the end")

# ---- a sweep, a PC, a CC, a panic
ev = P.sweep_events(2, 16, 10, 14, 2.0)
check(hexes(ev) == [(0.0, "B1 10 0A"), (500.0, "B1 10 0B"), (1000.0, "B1 10 0C"), (1500.0, "B1 10 0D"), (2000.0, "B1 10 0E")],
      "a sweep: a CC every value, evenly over the seconds")
check(P.cc(2, 16, 64) == [0xB1, 16, 64] and P.program_change(10, 3) == [0xC9, 3],
      "a CC is on its channel with its number and value; a PC on channel 10 is C9")
ev = P.panic_events([2, 3])
check(len(ev) == 2 * 130 and all(m[0] in (0xB1, 0xB2, 0x81, 0x82) for _, m in ev)
      and [m for _, m in ev[:2]] == [[0xB1, 120, 0], [0xB1, 123, 0]] and [m for _, m in ev[2:4]] == [[0x81, 0, 0], [0x81, 1, 0]],
      "a panic: all sound off, all notes off and every note off, on each channel")

# ---- nothing but channel messages
bad = {"clock F8": [0xF8], "Start FA": [0xFA], "Continue FB": [0xFB], "Stop FC": [0xFC], "SysEx F0": [0xF0, 0x7E, 0xF7],
       "active sensing FE": [0xFE], "reset FF": [0xFF], "song position F2": [0xF2, 0, 0], "tune F6": [0xF6]}
for what, msg in bad.items():
    try:
        P.check_message(msg)
        check(False, f"{what} is refused")
    except P.Refused as e:
        check("refused" in str(e), f"{what} is refused: {e}")
for f in (b for b in range(0xF0, 0x100)):
    try:
        P.check_message([f, 0, 0])
        check(False, f"{f:02X} refused")
    except P.Refused:
        pass
check(True, "every byte from F0 to FF is refused")
for msg in ([0x90, 128, 1], [0x90, 60], [0xC0, 1, 1], [60, 1, 1], [0x90, -1, 0], ["x"], [], [True, 1, 1]):
    try:
        P.check_message(msg)
        check(False, f"{msg!r} is refused")
    except P.Refused:
        pass
check(True, "a message with bad data bytes, a wrong length or no status is refused")


class Port:
    def __init__(self):
        self.sent, self.closed, self.at = [], False, []

    def send(self, msg):
        self.sent.append(list(msg))
        self.at.append(time.monotonic())

    def close(self):
        self.closed = True


class Backend:
    def __init__(self, names=("X0X FM-1",)):
        self.names, self.port, self.opened = list(names), Port(), 0

    def output_names(self):
        return self.names

    def open_out(self, name):
        self.opened += 1
        return self.port


s = P.Sender(Port())
for msg in ([0xF8], [0xFA], [0xFC], [0xF0, 1, 0xF7]):
    try:
        s.send(msg)
        check(False, "the sender refuses a realtime byte")
    except P.Refused:
        pass
check(s.port.sent == [], "the sender passes none of them to the port")

with tempfile.TemporaryDirectory() as td:
    td = Path(td)

    def run(events, backend, *extra):
        f = td / "e.json"
        f.write_text(json.dumps({"events": events}))
        out, err = io.StringIO(), io.StringIO()
        old = sys.stderr
        sys.stderr = err
        try:
            rc = P.main(["play", str(f)] + list(extra), backend=backend, out=out)
        finally:
            sys.stderr = old
        return rc, out.getvalue(), err.getvalue()

    # the player refuses a file with a realtime byte before it opens the port, whatever else is in it
    for msg in ([0xF8], [0xFA], [0xFB], [0xFC], [0xF0, 0x7E, 0xF7]):
        b = Backend()
        rc, out, err = run([[0.0, [0x90, 60, 90]], [0.1, msg]], b)
        check(rc == 2 and "refused" in err and b.opened == 0 and b.port.sent == [] and out == "",
              f"the player refuses a file with {msg[0]:02X}: nothing sent, the port not opened")
    b = Backend(["IAC Driver Bus 1"])
    rc, out, err = run([[0.0, [0xC9, 3]]], b)
    check(rc == 3 and "FM-1 not found" in err and "IAC Driver Bus 1" in err and b.opened == 0,
          "no FM-1 among the ports: exit 3, and the ports it saw")
    rc, out, err = run([[0.0, [0xC9, 3]]], Backend(["IAC Driver Bus 1", "Felucca"]))
    check(rc == 0, "a port named Felucca is the FM-1's")
    rc, out, err = run([[0.0, [0xC9, 3]]], Backend(["Felucca", "X0X FM-1"]))
    check(rc == 0 and "ready X0X FM-1 " in out, "the port named X0X comes first")

    # the player's time: a chart at 275 BPM (a step is 54.5 ms), the messages at the events' times
    st = xs.chart_parse("C2^~ E2 - . G2 -~ C3^ . D2^~ D2")
    events, end = P.chart_events(st, 275, 2)
    b = Backend()
    rc, out, err = run(events, b)
    t0 = b.port.at[0]
    errs = sorted(abs((t - t0) - (e[0] - events[0][0])) for t, e in zip(b.port.at, events))
    off = errs[-1]
    check(rc == 0 and out.startswith("ready X0X FM-1 ") and out.endswith("done\n") and b.port.closed
          and b.port.sent == [m for _, m in events], "the player sends every message of the chart, in order, and closes the port")
    check(errs[len(errs) // 2] < 0.005 and off < 0.1,
          f"each message goes out at its time (275 BPM): {errs[len(errs) // 2] * 1000:.1f} ms off in the median, {off * 1000:.1f} at worst")
    check(all(m[0] < 0xF0 for m in b.port.sent), "nothing but channel messages went out")

    # a stop (SIGTERM, as the server's) lets go of what sounds
    import signal
    import threading
    b = Backend()
    f = td / "long.json"
    f.write_text(json.dumps({"events": [[0.0, [0x91, 36, 127]], [0.0, [0x91, 40, 90]], [30.0, [0x81, 36, 0]]]}))
    th = threading.Timer(0.3, lambda: signal.pthread_kill(threading.main_thread().ident, signal.SIGTERM))   # (to the sleeping thread)
    th.start()
    out = io.StringIO()
    t = time.monotonic()
    rc = P.main(["play", str(f)], backend=b, out=out)
    th.join()
    check(rc == 0 and time.monotonic() - t < 3 and "stopped" in out.getvalue() and b.port.closed
          and b.port.sent[2:] == [[0x81, 40, 0], [0x81, 36, 0], [0xB1, 123, 0]],
          "a stop lets go of the notes sounding (the last first) and sends all notes off on their channel")

# a stop that lands right after a note-on went out (the port's send raises Stop, as the signal handler would): the note is let go
class StopAfterSend(Port):
    def send(self, msg):
        super().send(msg)
        if msg[0] == 0x91:
            raise P.Stop()


sp = StopAfterSend()
sender = P.Sender(sp)
try:
    sender.send([0x91, 36, 100])
except P.Stop:
    pass
sender.release()
check(sp.sent == [[0x91, 36, 100], [0x81, 36, 0], [0xB1, 123, 0]],
      "a stop between a note-on and the sender's books still lets the note go (off, all notes off)")

# a port that fails while playing (the FM-1 unplugged): the player says so, does not crash, and closes the port
class Dying(Port):
    def send(self, msg):
        if len(self.sent) >= 2:
            raise OSError("port gone")
        super().send(msg)


class DyingBackend(Backend):
    def __init__(self):
        super().__init__()
        self.port = Dying()


with tempfile.TemporaryDirectory() as td:
    f = Path(td) / "d.json"
    f.write_text(json.dumps({"events": [[0.0, [0x91, 36, 90]], [0.0, [0x91, 40, 90]], [0.05, [0x91, 43, 90]], [0.1, [0x81, 36, 0]]]}))
    b, err = DyingBackend(), io.StringIO()
    old, sys.stderr = sys.stderr, err
    try:
        rc = P.main(["play", str(f)], backend=b, out=io.StringIO())
    finally:
        sys.stderr = old
    check(rc == 1 and b.port.closed and "port failed" in err.getvalue() and "Traceback" not in err.getvalue(),
          "a port that fails while playing: exit 1 with the reason, no traceback, the port closed")

# ---- the CC names and numbers are the firmware's
eng = (ROOT / "firmware/src/app/engine.c").read_text()
bass_cc = [int(x) for x in re.search(r"BASS_CC\[BASS303_NPARAMS\] = \{([^}]*)\}", eng)[1].split(",")]
bass_names = re.findall(r"BASS303_([A-Z]+)", re.search(r"enum \{(.*?)BASS303_NPARAMS", (ROOT / "firmware/src/dsp/bass303.h").read_text(), re.S)[1])
stab_cc0 = int(re.search(r"#define STAB_CC0 (\d+)", eng)[1])
stab_names = re.findall(r"STAB_([A-Z]+)", re.search(r"enum \{(.*?)STAB_NPARAMS", (ROOT / "firmware/src/dsp/stab.h").read_text(), re.S)[1])
check(all(bass_cc[bass_names.index(k)] == v[0] for k, v in P.BASS_CCS.items()) and len(P.BASS_CCS) == 6,
      "the 303's CC numbers are engine.c's BASS_CC: cutoff 16, resonance 17, env mod 18, decay 19, accent 20, drive 22")
chord = {k: v for k, v in P.STAB_CCS.items() if k not in ("MOD", "FINE", "INDEX", "FDBK", "IENV", "IDECAY", "CAR", "DRIFT")}
fw = {"SUSTN": "SUSTAIN", "REL": "RELEASE"}
check(len(chord) == 12 and all(stab_cc0 + stab_names.index(fw.get(k, k)) == v[0] for k, v in chord.items()),
      "the STAB's CC numbers are STAB_CC0 and the order of stab.h's enum")
man = (ROOT / "docs/MANUAL.md").read_text()
check("| 16–19 | CUTOFF, RESO, ENVMOD, DECAY | CUTOFF, RESO, ENVMOD, FDECAY | MOD, FINE, INDEX, FDBK |" in man
      and "| 20–23 | ACCENT, WAVE, DRIVE, SLIDE |" in man and "| SUSTN, REL, DETUNE, DRIVE | SUSTN, REL, DETUNE, IENV |" in man
      and "IDECAY, CAR, DRIFT (the STAB too)" in man,
      "the manual's CC table is the one these names follow")
check({k: P.STAB_CCS[k][0] for k in ("MOD", "FINE", "INDEX", "FDBK", "IENV", "IDECAY", "CAR", "DRIFT")}
      == dict(MOD=16, FINE=17, INDEX=18, FDBK=19, IENV=27, IDECAY=28, CAR=29, DRIFT=30), "FM's names are the manual's CCs")
check(P.cc_lookup("303A", "Env Mod")[0] == 18 and P.cc_lookup("303B", "resonance")[0] == 17 and P.cc_lookup("STAB", "release")[0] == 25,
      "names are any case, with spaces, and the long forms")
try:
    P.cc_lookup("303A", "wobble")
    check(False, "an unknown name is refused")
except ValueError as e:
    check("CUTOFF" in str(e) and "DRIVE" in str(e), f"an unknown name is refused, naming the ones there are: {e}")
check(P.cc_words("303A", "cutoff", 0).endswith("fully closed") and P.cc_words("303A", "cutoff", 127).endswith("fully open")
      and "half way between closed and open" in P.cc_words("303A", "cutoff", 64)
      and "mostly open" in P.cc_words("303A", "cutoff", 100) and "(79 %)" in P.cc_words("303A", "cutoff", 100)
      and "chord m7" in P.cc_words("STAB", "shape", 32), "the words for a value: closed ... open, a chord for SHAPE")

print("fm1_play: all ok" if not fails else f"fm1_play: {len(fails)} failed")
sys.exit(1 if fails else 0)
