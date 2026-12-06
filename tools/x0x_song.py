#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""X0X song files (.x0s): a song as text, compiled to the host simulator's commands (docs/SONGS.md).

A song file names lines, sounds, rows and PC map entries; it is applied on top of a base project and changes only
what it names. This module parses it (refusing what the simulator would, with the song's line), compiles it to the
simulator's script, and runs that. The simulator (host/x0x_host.c, host/chart.c) is the authority on step charts
and param names; the chart rules here are the same, so a bad chart is refused before the simulator runs.
Standard library only.

  python3 tools/x0x_song.py script SONG      the simulator script a song compiles to
  python3 tools/x0x_song.py check SONG       parse it and apply it in the simulator (needs build/host/x0x_host)
"""
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "build" / "host" / "x0x_host"

PARTS = ("303A", "303B", "STAB", "SUB", "PAD")
RATES = ("1/16", "1/16T", "1/32", "1/8T")
NPAT, NPC, NSONG, MAXSTEPS = 32, 128, 192, 64
NOTE_MIN, NOTE_MAX = 12, 108            # C0 .. C8
NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
LETTER_SEMI = {"A": 9, "B": 11, "C": 0, "D": 2, "E": 4, "F": 5, "G": 7}
NOTE_RE = re.compile(r"([A-G])(#?)(-?\d{1,3})")
TOKEN = re.compile(r"^(?:\.|(?P<tie>-)?(?P<note>[A-G]#?-?\d{1,3})?(?P<acc>\^)?(?P<slide>~)?)$")


class SongError(Exception):
    """A song the tools refuse; the text names the file and the line."""


# ------------------------------------------------------------------- step chart ---
def _note(t, tok):
    m = NOTE_RE.fullmatch(t)
    if m[2] and m[1] in "EB":
        raise ValueError(f"bad step '{tok}'")
    n = 12 * (int(m[3]) + 1) + LETTER_SEMI[m[1]] + (1 if m[2] else 0)
    if not NOTE_MIN <= n <= NOTE_MAX:
        raise ValueError(f"note out of range C0..C8: '{tok}'")
    return n


def chart_parse(text):
    """The chart's steps as (kind, note, accent, slide), kind 'note' | 'tie' | 'rest'. A tie or a rest carries the note
    before it (the first ones, the chart's last) unless the tie names its own; ValueError says why a chart is refused."""
    toks = text.replace("|", " ").split()
    if not toks:
        raise ValueError("no steps")
    if len(toks) > MAXSTEPS:
        raise ValueError(f"more than {MAXSTEPS} steps (at '{toks[MAXSTEPS]}')")
    steps = []
    for t in toks:
        m = TOKEN.match(t)
        if not m or (t != "." and not m["tie"] and not m["note"]):        # (a bare ^ or ~ matches the pattern)
            raise ValueError(f"bad step '{t}'")
        if t == ".":
            steps.append(["rest", None, False, False])
        elif m["tie"]:
            steps.append(["tie", _note(m["note"], t) if m["note"] else None, bool(m["acc"]), bool(m["slide"])])
        else:
            steps.append(["note", _note(m["note"], t), bool(m["acc"]), bool(m["slide"])])
    notes = [s[1] for s in steps if s[0] == "note"]
    run = notes[-1] if notes else 0
    for s in steps:
        if s[0] == "note":
            run = s[1]
        elif s[0] == "tie" and s[1] is None and not notes:
            raise ValueError("a tie with no note to hold")
        elif s[0] == "rest" or s[1] is None:
            s[1] = run if notes else 0
    return [tuple(s) for s in steps]


def chart_print(steps):
    """The canonical chart: a space between steps, ' | ' every 4 (what the simulator's dumpline prints). A tie names
    its note only when it is not the carried one."""
    notes = [s[1] for s in steps if s[0] == "note"]
    run = notes[-1] if notes else 0
    out = []
    for i, (kind, note, acc, slide) in enumerate(steps):
        if kind == "rest":
            t = "."
        else:
            named = kind == "note" or not notes or note != run
            if kind == "note":
                run = note
            t = ("-" if kind == "tie" else "") + (f"{NOTE_NAMES[note % 12]}{note // 12 - 1}" if named else "") \
                + ("^" if acc else "") + ("~" if slide else "")
        out.append((" | " if i and i % 4 == 0 else " " if i else "") + t)
    return "".join(out)


def chart_canon(text):
    return chart_print(chart_parse(text))


# -------------------------------------------------------------------- the song ---
@dataclass
class Line:
    chart: str = ""                     # canonical; "" = this song names no chart for the part
    rate: str = ""
    transpose: int = None
    at: int = 0                         # the song's line


@dataclass
class Row:
    pats: tuple                         # six patterns, 1-based: the five parts, then the bar's
    rep: int = 1
    mute: tuple = ()
    at: int = 0


@dataclass
class Song:
    name: str = "song"
    tempo: float = None
    sounds: list = field(default_factory=list)      # (part, name, value, line)
    patterns: dict = field(default_factory=dict)    # pattern -> {part: Line}
    rows: list = None                               # None: the song names no rows (the base's are kept)
    pcs: dict = field(default_factory=dict)         # PC -> pattern, or 0 for none
    script: list = field(default_factory=list)      # (simulator command, song line)


def parse(text, name="song"):
    """A Song from the text of a song file; SongError names the line of what it refuses."""
    sg = Song(name=name)
    pat = None                          # the pattern block open
    in_song = False

    def bad(at, msg):
        raise SongError(f"{name}:{at}: {msg}")

    def num(at, s, lo, hi, what):
        if not re.fullmatch(r"[+-]?\d+", s) or not lo <= int(s) <= hi:
            bad(at, f"{what}: '{s}' is not {lo}..{hi}")
        return int(s)

    def part(at, s):
        if s.upper() not in PARTS:
            bad(at, f"no part '{s}' ({' '.join(PARTS)})")
        return s.upper()

    def emit(cmd, at):
        sg.script.append((cmd, at))

    for at, raw in enumerate(text.splitlines(), 1):
        ln = re.sub(r"(^|\s)#.*$", "", raw).strip()     # '#' starts a comment as a word (D#2 is a note)
        if not ln:
            continue
        w = ln.split()
        k = w[0].lower()
        if k == "tempo":
            if len(w) != 2 or not re.fullmatch(r"\d{1,3}(\.\d)?", w[1]) or not 20 <= float(w[1]) <= 275:
                bad(at, "tempo BPM: 20..275, one decimal at most")
            sg.tempo = float(w[1])
            emit(f"tempo {w[1]}", at)
        elif k == "sound":
            if len(w) != 4:
                bad(at, "sound PART NAME VALUE")
            p = part(at, w[1])
            sg.sounds.append((p, w[2], w[3], at))
            emit(f"sound {p} {w[2]} {w[3]}", at)
        elif k == "pattern":
            if len(w) != 2:
                bad(at, "pattern N")
            n = num(at, w[1], 1, NPAT, "pattern N")
            pat = sg.patterns.setdefault(n, {})
            in_song = False
            emit(f"pattern {n}", at)
        elif k in ("line", "rate", "transpose"):
            if pat is None:
                bad(at, f"'{k}' belongs in a pattern: put 'pattern N' before it")
            if len(w) < 2:
                bad(at, f"{k} PART ...")
            p = part(at, w[1])
            ent = pat.setdefault(p, Line(at=at))
            if k == "line":
                if ent.chart:
                    bad(at, f"{p} has a line in this pattern already (line {ent.at})")
                body = ln.split(None, 2)[2] if len(w) > 2 else ""
                try:
                    ent.chart = chart_canon(body)
                except ValueError as e:
                    bad(at, f"line {p}: {e}")
                ent.at = at
                emit(f'steps {p} "{ent.chart}"', at)
            elif k == "rate":
                if len(w) != 3 or w[2] not in RATES:
                    bad(at, f"rate PART {'|'.join(RATES)}")
                ent.rate = w[2]
                emit(f"rate {p} {w[2]}", at)
            else:
                if len(w) != 3:
                    bad(at, "transpose PART N")
                ent.transpose = num(at, w[2], -24, 24, "transpose")
                emit(f"transpose {p} {ent.transpose}", at)
        elif k == "song":
            if len(w) != 1:
                bad(at, "song (alone on its line; rows follow)")
            if sg.rows is not None:
                bad(at, "a second 'song' block")
            sg.rows, in_song, pat = [], True, None
            emit("songlen 0", at)
        elif k == "row":
            if not in_song:
                bad(at, "'row' belongs in the song block: put 'song' before it")
            if len(sg.rows) >= NSONG:
                bad(at, f"more than {NSONG} rows")
            if len(w) < 7:
                bad(at, "row P303A P303B PSTAB PSUB PPAD PBAR [xR] [mute PART...]: six patterns")
            pats = tuple(num(at, s, 1, NPAT, "row pattern") for s in w[1:7])
            rep, mute, i = 1, [], 7
            while i < len(w):
                if re.fullmatch(r"x\d+", w[i]):
                    rep = num(at, w[i][1:], 1, 8, "repeats")
                elif w[i] == "mute":
                    mute = sorted({part(at, s) for s in w[i + 1:]}, key=PARTS.index)    # (in part order: as dumpsong prints)
                    i = len(w)
                    continue
                else:
                    bad(at, f"row: '{w[i]}': expected xR or mute PART...")
                i += 1
            sg.rows.append(Row(pats, rep, tuple(mute), at))
            emit(f"songrow {len(sg.rows)} {' '.join(map(str, pats))}" + (f" x{rep}" if rep > 1 else "")
                 + (" mute " + " ".join(mute) if mute else ""), at)
        elif k == "pc":
            if len(w) != 3:
                bad(at, "pc N PAT")
            n = num(at, w[1], 0, NPC - 1, "pc")
            p = 0 if w[2] == "-" else num(at, w[2], 1, NPAT, "pc pattern")
            sg.pcs[n] = p
            emit(f"pcmap {n} {w[2]}", at)
        else:
            bad(at, f"unknown keyword '{w[0]}' (tempo sound pattern line rate transpose song row pc)")
    return sg


def to_script(sg, extra=()):
    """(the simulator script text, the song line of each of its lines: None for the lead-in and EXTRA's)."""
    lines = [("wait 300", None)] + list(sg.script) + [(c, None) for c in extra]
    return "".join(c + "\n" for c, _ in lines), [a for _, a in lines]


def run(sg, extra=(), outdir=None):
    """Apply the song in the simulator, then EXTRA's commands (dumps, expects). Returns its stdout; a refusal of the
    simulator is a SongError naming the song's line. Its files (the script, midi_out.txt) go to OUTDIR if given, else
    to a directory that is removed after."""
    if not HOST.exists():
        raise SongError("the simulator is not built: sh host/build_host.sh")
    script, lines = to_script(sg, extra)
    with tempfile.TemporaryDirectory(prefix="x0x_song_") as tmp:
        od = Path(outdir) if outdir else Path(tmp)
        try:
            od.mkdir(parents=True, exist_ok=True)
            (od / "song.x0x").write_text(script, "utf-8")
            p = subprocess.run([str(HOST), str(od / "song.x0x"), str(od)], capture_output=True, text=True,
                               timeout=300)
        except subprocess.TimeoutExpired:
            raise SongError(f"{sg.name}: the simulator did not finish in 300 s") from None
        except OSError as e:
            raise SongError(f"{sg.name}: the simulator could not run: {e}") from None
    m = re.search(r"^line (\d+): (.*)$", p.stdout, re.M) if p.returncode == 2 else None
    if m:
        at = lines[int(m[1]) - 1] if 0 < int(m[1]) <= len(lines) else None
        raise SongError(f"{sg.name}:{at}: {m[2]}" if at else f"{sg.name}: {m[2]} (simulator line {m[1]})")
    if p.returncode:
        raise SongError(f"{sg.name}: the simulator exited {p.returncode}:\n{p.stdout[-600:]}{p.stderr[-300:]}")
    return p.stdout


def main(argv):
    if len(argv) != 3 or argv[1] not in ("script", "check"):
        print(__doc__)
        return 2
    try:
        sg = parse(Path(argv[2]).read_text("utf-8"), argv[2])
        if argv[1] == "script":
            sys.stdout.write(to_script(sg)[0])
        else:
            run(sg)
            print(f"{argv[2]}: ok ({len(sg.script)} commands applied)")
    except (SongError, OSError, UnicodeDecodeError) as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
