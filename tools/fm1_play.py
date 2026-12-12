#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Plays a timed list of MIDI channel messages on the FM-1: what the MCP server's fm1_audition, fm1_pattern, fm1_cc and
fm1_panic send. The server is standard-library Python and has no mido; it writes the events to a JSON file and runs

  python3 tools/fm1_play.py play EVENTS.json [--port NAME]      (on a Python with mido and python-rtmidi: X0X_MIDI_PYTHON)

This process keeps the time. EVENTS.json is {"events": [[seconds, [status, data...]], ...]} with the seconds from the
start, in order. It prints "ready PORT SECONDS" once the port is open, "done" at the end. SIGTERM stops it: the notes it
sounds are let go (their note-offs, and all-notes-off on their channels) before it exits.

Only channel messages go out (0x80-0xEF: notes, CCs, program changes). Clock, Start, Continue, Stop (F8-FC), SysEx and
every other system byte are refused, before the port is opened: the TR-8S keeps the transport. The FM-1 is found by its
port name alone (nothing is sent to ask who it is); the port is named in what is printed.

Also here, as the MCP server's helpers (no MIDI): chart_events (a step chart as timed notes), the 303 and STAB CC names
and cc_words (what a CC value means, in musical words).
Exit codes: 0 done or stopped, 2 refused or bad arguments, 3 no FM-1 on this Mac, 1 other.
"""
import argparse
import json
import re
import signal
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fm1_install as I  # noqa: E402

PART_CH = {"303A": 2, "303B": 3, "STAB": 4, "SUB": 5, "PAD": 6}      # GLO's default channels, 1-16
TICKS = {"1/16": 6, "1/16T": 4, "1/32": 3, "1/8T": 8}              # clocks (24 a quarter) in a step, as the sequencer
VEL_ACCENT, VEL_NORMAL = 127, 90                                    # what NOTES OUT sends; the FM-1 takes 100+ as accent
GATE = 0.5                                                          # a note's gate: half its step, unless held
ALL_SOUND_OFF, ALL_NOTES_OFF = 120, 123


class Refused(ValueError):
    """A message this tool never sends."""


# ------------------------------------------------------------------ messages ---
def check_message(msg):
    """A channel message (status 0x80-0xEF and its data bytes) as a list of ints; Refused for anything else."""
    if not isinstance(msg, (list, tuple)) or not msg or any(not isinstance(b, int) or isinstance(b, bool) for b in msg):
        raise Refused(f"not a MIDI message: {msg!r}")
    st = msg[0]
    if st >= 0xF0:
        what = {0xF0: "SysEx", 0xF8: "clock", 0xFA: "Start", 0xFB: "Continue", 0xFC: "Stop"}.get(st, "a system message")
        raise Refused(f"refused: {st:02X} is {what}; these tools send notes, CCs and program changes only (the TR-8S "
                      f"keeps the clock and the transport)")
    if not 0x80 <= st:
        raise Refused(f"not a status byte: {st:02X}")
    need = 2 if st >> 4 in (0xC, 0xD) else 3
    if len(msg) != need or any(not 0 <= b <= 127 for b in msg[1:]):
        raise Refused(f"bad message {[f'{b:02X}' for b in msg]}: {need - 1} data bytes of 0-127 after the status")
    return list(msg)


def check_events(events):
    """The events as [(seconds, message)], in time order, every message checked; Refused / ValueError if not."""
    out, last = [], 0.0
    for e in events:
        if not isinstance(e, (list, tuple)) or len(e) != 2 or isinstance(e[0], bool) or not isinstance(e[0], (int, float)):
            raise ValueError(f"not an event [seconds, message]: {e!r}")
        if e[0] < last or e[0] < 0:
            raise ValueError(f"events out of time order at {e[0]} s")
        last = float(e[0])
        out.append((last, check_message(e[1])))
    return out


def note_on(ch, note, vel):
    return [0x90 | (ch - 1), note, vel]


def note_off(ch, note):
    return [0x80 | (ch - 1), note, 0]


def cc(ch, num, val):
    return [0xB0 | (ch - 1), num, val]


def program_change(ch, pc):
    return [0xC0 | (ch - 1), pc]


# --------------------------------------------------------------------- chart ---
def step_seconds(bpm, rate="1/16"):
    return 60.0 / bpm * TICKS[rate] / 24.0


def chart_events(steps, bpm, ch, rate="1/16", loops=1, transpose=0):
    """A step chart (x0x_song.chart_parse's steps) as timed notes on channel CH (1-16): [(seconds, message)], and the
    seconds the line lasts. The same rules as the FM-1's own NOTES OUT (sequencer.c fire_bass), so what goes in is what
    the sequencer would have played:
      - a note step: note-on at the step, velocity 127 when accented, else 90; its note-off half a step later;
      - a slide (C2~) or a tie after the step holds the note: no note-off, the gate stays open to the next step. A slide
        into a note is two overlapping notes: the new note-on goes first, then the old note-off (legato, which the FM-1
        takes as a slide); the same note again is no new note-off;
      - a tie (-) with a note sounding adds nothing: no new note, its step is held too; a tie with nothing sounding is a
        note of its own;
      - a rest lets go of what sounds, at its step.
    A line held at its very end (a slide or tie into the start) is let go at the end of the last loop."""
    step = step_seconds(bpm, rate)
    n, ev = len(steps), []
    sounding, out = False, None
    for i in range(n * loops):
        t = i * step
        kind, note, acc, slide = steps[i % n]
        nxt = steps[(i + 1) % n][0]
        if kind == "rest":
            if sounding:
                ev.append((t, note_off(ch, out)))
            sounding, out = False, None
            continue
        if kind == "note" or not sounding:
            pitch = min(127, max(0, note + transpose))
            ev.append((t, note_on(ch, pitch, VEL_ACCENT if acc else VEL_NORMAL)))
            if out is not None and out != pitch:
                ev.append((t, note_off(ch, out)))
            out, sounding = pitch, True
        if not (slide or nxt == "tie"):
            ev.append((t + step * GATE, note_off(ch, out)))
            sounding, out = False, None
    end = n * loops * step
    if sounding:
        ev.append((end, note_off(ch, out)))
    return sorted(ev, key=lambda e: e[0]), end


def sweep_events(ch, num, a, b, secs):
    """A CC moved from value A to B in SECS seconds, one message per value."""
    k = abs(b - a)
    if not k:
        return [(0.0, cc(ch, num, a))]
    return [(secs * j / k, cc(ch, num, a + round(j * (b - a) / k))) for j in range(k + 1)]


def panic_events(channels):
    """All sound off, all notes off and a note-off for every note, on each channel."""
    ev = []
    for ch in channels:
        ev += [(0.0, cc(ch, ALL_SOUND_OFF, 0)), (0.0, cc(ch, ALL_NOTES_OFF, 0))]
        ev += [(0.0, note_off(ch, n)) for n in range(128)]
    return ev


# ------------------------------------------------------------------ CC names ---
def _key(name):
    return re.sub(r"[^A-Z0-9]", "", str(name).upper())


# the manual's map (docs/MANUAL.md, MIDI CC) = engine.c's BASS_CC and STAB_CC0; tests/host/fm1_play_test.py checks it
# against the firmware. name -> (CC, the screen's name, what 0 is, what 127 is)
BASS_CCS = {
    "CUTOFF": (16, "CUTOFF", "closed", "open"),
    "RESO": (17, "RESO", "none", "screaming"),
    "ENVMOD": (18, "ENVMOD", "none", "deep"),
    "DECAY": (19, "DECAY", "short", "long"),
    "ACCENT": (20, "ACCENT", "flat", "hard"),
    "DRIVE": (22, "DRIVE", "clean", "hot"),
}
BASS_ALIASES = {"RESONANCE": "RESO", "ENVELOPEMOD": "ENVMOD", "ENVMOD": "ENVMOD", "ENV": "ENVMOD"}
# the STAB's, the Chord engine's names first, then FM's (the same CCs: 16-19 and 27 differ, 28-30 are FM's)
STAB_CCS = {
    "CUTOFF": (16, "CUTOFF", "closed", "open"), "RESO": (17, "RESO", "none", "screaming"),
    "ENVMOD": (18, "ENVMOD", "none", "deep"), "FDECAY": (19, "FDECAY", "short", "long"),
    "SHAPE": (20, "SHAPE", None, None), "ATTACK": (21, "ATTACK", "snappy", "slow"),
    "DECAY": (22, "DECAY", "short", "long"), "VOLUME": (23, "VOLUME", "quiet", "loud"),
    "SUSTN": (24, "SUSTN", "none", "full"), "REL": (25, "REL", "short", "long"),
    "DETUNE": (26, "DETUNE", "none", "wide"), "DRIVE": (27, "DRIVE", "clean", "hot"),
    "MOD": (16, "MOD", None, None), "FINE": (17, "FINE", None, None), "INDEX": (18, "INDEX", None, None),
    "FDBK": (19, "FDBK", None, None), "IENV": (27, "IENV", None, None), "IDECAY": (28, "IDECAY", None, None),
    "CAR": (29, "CAR", None, None), "DRIFT": (30, "DRIFT", None, None),
}
STAB_ALIASES = {"RESONANCE": "RESO", "ENVELOPEMOD": "ENVMOD", "SUSTAIN": "SUSTN", "RELEASE": "REL", "FILTERDECAY": "FDECAY"}
STAB_FM = {16: "MOD", 17: "FINE", 18: "INDEX", 19: "FDBK", 27: "IENV"}     # where FM's name is not the Chord engine's
STAB_CHORD = {16: "CUTOFF", 17: "RESO", 18: "ENVMOD", 19: "FDECAY", 27: "DRIVE"}
SHAPES = ("min", "m7", "fifth", "sus4", "phryg")


def cc_lookup(part, name):
    """(cc number, the screen's name, low word, high word) of NAME on PART ('303A', '303B' or 'STAB'); ValueError says
    which names there are."""
    bass = part in ("303A", "303B")
    table, alias = (BASS_CCS, BASS_ALIASES) if bass else (STAB_CCS, STAB_ALIASES)
    k = _key(name)
    k = alias.get(k, k)
    if k not in table:
        raise ValueError(f"{part} has no CC named {str(name)!r}; it has: " + ", ".join(
            sorted(v[1] for v in table.values())))
    return table[k]


def cc_words(part, name, value):
    """What setting NAME on PART to VALUE (0-127) means, in words."""
    num, label, low, high = cc_lookup(part, name)
    pct = round(100 * value / 127)
    head = f"{part} {label} = {value}/127 ({pct} %)"
    if label == "SHAPE":
        return f"{head}: chord {SHAPES[(value * (len(SHAPES) - 1) + 63) // 127]}"
    if not low:
        return f"{head}: {pct} % of its range"
    if value == 0:
        word = f"fully {low}"
    elif value == 127:
        word = f"fully {high}"
    elif pct <= 10:
        word = f"almost fully {low}"
    elif pct <= 35:
        word = f"mostly {low}"
    elif pct < 65:
        word = f"half way between {low} and {high}"
    elif pct < 90:
        word = f"mostly {high}"
    else:
        word = f"almost fully {high}"
    return f"{head}: {word}"


# ----------------------------------------------------------------------- MIDI ---
class Sender:
    """The port, and what sounds on it: nothing else than channel messages gets through."""

    def __init__(self, port):
        self.port, self.on = port, {}

    def send(self, msg):
        msg = check_message(msg)
        t, ch = msg[0] >> 4, msg[0] & 15
        if t == 0x9 and msg[2]:
            # a note is on the books BEFORE it goes out: a stop (SIGTERM) between the two must still let it go. An
            # off is taken off the books after it went: a stop between them only sends it twice.
            if msg[1] not in self.on.setdefault(ch, []):         # (the same note again is still one note)
                self.on[ch].append(msg[1])
            self.port.send(msg)
            return
        self.port.send(msg)
        if t == 0x8 or (t == 0x9 and not msg[2]):
            if msg[1] in self.on.get(ch, []):
                self.on[ch].remove(msg[1])

    def release(self):
        """Let go of every note this sent and has not ended: the last first (the FM-1 follows the last one held), then
        all notes off on their channels."""
        on, self.on = self.on, {}
        for ch, notes in sorted(on.items()):
            for n in reversed(notes):
                self.port.send(note_off(ch + 1, n))
            if notes:
                self.port.send(cc(ch + 1, ALL_NOTES_OFF, 0))


class MidoOut:
    """mido's output ports, the default backend."""

    def __init__(self):
        import mido
        self.mido = mido

    def output_names(self):
        return list(dict.fromkeys(self.mido.get_output_names()))

    def open_out(self, name):
        mido = self.mido

        class Port:
            def __init__(self):
                self.p = mido.open_output(name)

            def send(self, msg):
                self.p.send(mido.Message.from_bytes(msg))

            def close(self):
                self.p.close()

        return Port()


def find_port(backend, want=None):
    """(the name of the FM-1's output port, every output): by its name, nothing is sent to ask. The ports of X0X's own
    name first, then the ones I.PORT_RE knows (FM-1, Felucca, USB-MIDI...)."""
    outs = backend.output_names()
    pool = [n for n in outs if (want.lower() in n.lower() if want else I.PORT_RE.search(n))]
    pool.sort(key=lambda n: "x0x" not in n.lower())
    return (pool[0] if pool else None), outs


class Stop(Exception):
    pass


def wait_until(t_abs):
    """Sleep until the last few ms, then spin: a sleep alone is late by several ms now and then."""
    while True:
        d = t_abs - time.monotonic()
        if d <= 0:
            return
        if d > 0.006:
            time.sleep(d - 0.005)


def play(sender, events):
    t0 = time.monotonic()
    for t, msg in events:
        wait_until(t0 + t)
        sender.send(msg)


def main(argv=None, backend=None, out=sys.stdout):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["play"])
    ap.add_argument("events", help="the events file (JSON)")
    ap.add_argument("--port", metavar="NAME", help="MIDI output to use (part of its name; default: the FM-1's)")
    a = ap.parse_args(argv)
    try:
        events = check_events(json.loads(Path(a.events).read_text("utf-8"))["events"])
    except Refused as e:
        print(f"error: {e}", file=sys.stderr)
        return 2
    except (OSError, ValueError, KeyError, TypeError) as e:
        print(f"error: {a.events}: {e}", file=sys.stderr)
        return 2
    if backend is None:
        try:
            backend = MidoOut()
        except ImportError:
            print("error: needs mido and python-rtmidi (pip install mido python-rtmidi)", file=sys.stderr)
            return 2
    name, outs = find_port(backend, a.port)
    if not name:
        print(f"error: FM-1 not found (USB data cable? another app using it?)\n  MIDI outputs: "
              f"{', '.join(outs) if outs else '(none)'}", file=sys.stderr)
        return 3
    try:
        port = backend.open_out(name)
    except Exception as e:
        print(f"error: cannot open {name}: {e} (another app using it?)", file=sys.stderr)
        return 3
    sender, rc = Sender(port), 0

    def stop(*_):
        raise Stop()

    old = signal.signal(signal.SIGTERM, stop)
    try:
        print(f"ready {name} {events[-1][0] if events else 0:.2f}", file=out, flush=True)
        play(sender, events)
        print("done", file=out, flush=True)
    except Stop:
        print("stopped", file=out, flush=True)
    except Refused as e:
        print(f"error: {e}", file=sys.stderr)
        rc = 2
    except Exception as e:                                  # the port failed (the FM-1 unplugged, another app took it)
        print(f"error: the port failed while playing: {e}", file=sys.stderr)
        rc = 1
    finally:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)       # (the note-offs go out even if a second one comes)
        try:
            sender.release()
        except Exception as e:                              # (a port that failed fails here too: the close still runs)
            print(f"error: the notes could not be let go: {e}", file=sys.stderr)
            rc = rc or 1
        try:
            port.close()
        except Exception:
            pass
        signal.signal(signal.SIGTERM, old)
    return rc


if __name__ == "__main__":
    sys.exit(main())
