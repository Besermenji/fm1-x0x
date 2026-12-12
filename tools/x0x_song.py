#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""X0X song files (.x0s): a song as text, compiled to the host simulator's commands (docs/SONGS.md).

A song file names lines, sounds, rows and PC map entries; it is applied on top of a base project and changes only
what it names. This module parses it (refusing what the simulator would, with the song's line), compiles it to the
simulator's script, and runs that. The simulator (host/x0x_host.c, host/chart.c) is the authority on step charts
and param names; the chart rules here are the same, so a bad chart is refused before the simulator runs.
It also builds a backup (.x0b, tools/x0x_backup.py) from a song, reads a backup back into one, and edits a song
file's lines, sounds and FX / master params, renders a song or a backup to a WAV, and rolls TB-3PO lines. Standard
library only.

  python3 tools/x0x_song.py script SONG      the simulator script a song compiles to
  python3 tools/x0x_song.py check SONG       parse it and apply it in the simulator (needs build/host/x0x_host)
  python3 tools/x0x_song.py build SONG OUT.x0b [--base X0B] [--overwrite]     the backup the FM-1 restores
  python3 tools/x0x_song.py import X0B OUT.x0s [--base X0B] [--overwrite]     a backup as a song
  python3 tools/x0x_song.py show FILE [--pattern N] [--base X0B]              a song's or a backup's contents
  python3 tools/x0x_song.py render FILE OUTDIR (--patterns 1,2 | --rows all) [--bars N] [--tempo BPM]
                                   [--parts 303A,STAB] [--click] [--base X0B]   OUTDIR/render.wav
                                   [--fx 'NAME=V'] [--master 'NAME=V']          one-off FX / master settings
  python3 tools/x0x_song.py fx [FILE] [--base X0B]    every FX and master param of a song, a backup or the factory's
  python3 tools/x0x_song.py generate [--root A1] [--scale MIN] [--length 16] [--seed N] ...   a TB-3PO chart
"""
import argparse
import os
import random
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "build" / "host" / "x0x_host"
sys.path.insert(0, str(ROOT / "tools"))
import x0x_backup  # noqa: E402

PARTS = ("303A", "303B", "STAB", "SUB", "PAD")
RATES = ("1/16", "1/16T", "1/32", "1/8T")
NPAT, NPC, NSONG, MAXSTEPS = 32, 128, 192, 64
NOTE_MIN, NOTE_MAX = 12, 108            # C0 .. C8
MIXER_NAMES = ("LEVEL", "REV", "DLY", "PAN")      # a part's mixer params, as dumpsound prints them
COMP_DETAILS = ("THRESH", "RATIO", "MAKEUP")     # what the master's one-knob COMP sets (the panel's knob does too)
MAXBARS = 128                           # a render's length
NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
LETTER_SEMI = {"A": 9, "B": 11, "C": 0, "D": 2, "E": 4, "F": 5, "G": 7}
NOTE_RE = re.compile(r"([A-G])(#?)(-?\d{1,3})")
TOKEN = re.compile(r"^(?:\.|(?P<tie>-)?(?P<note>[A-G]#?-?\d{1,3})?(?P<acc>\^)?(?P<slide>~)?)$")
COMMENT = re.compile(r"(^|\s)#.*$")     # '#' starts a comment as a word (D#2 is a note)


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
    fx: list = field(default_factory=list)          # ('fx' | 'master', name as written, value, line)
    patterns: dict = field(default_factory=dict)    # pattern -> {part: Line}
    rows: list = None                               # None: the song names no rows (the base's are kept)
    pcs: dict = field(default_factory=dict)         # PC -> pattern, or 0 for none
    script: list = field(default_factory=list)      # (simulator command, song line)


def _row_words(r):
    return " ".join(map(str, r.pats)) + (f" x{r.rep}" if r.rep > 1 else "") \
        + (" mute " + " ".join(r.mute) if r.mute else "")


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
        ln = COMMENT.sub("", raw).strip()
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
            if w[2].lower() == "engine":
                had = next((a for q, nm, _, a in sg.sounds if q == p and nm.lower() == "engine"), None)
                if had is not None:
                    bad(at, f"{p} has an Engine line already (line {had})")
            sg.sounds.append((p, w[2], w[3], at))
            emit(f"sound {p} {w[2]} {w[3]}", at)
            if w[2].lower() == "engine":            # it sets the part's whole sound: applied before the part's
                cmd = sg.script.pop()               # other params, wherever the file names it
                first = next((i for i, (c, _) in enumerate(sg.script)
                              if c.split()[:2] == ["sound", p] and c.split()[2].lower() != "engine"), len(sg.script))
                sg.script.insert(first, cmd)
        elif k in ("fx", "master"):                 # NAME is words, VALUE the last: the simulator knows the names
            if len(w) < 3:
                bad(at, f"{k} NAME VALUE")
            if any('"' in x for x in w):
                bad(at, f"{k}: a name or a value has no quotes")
            sg.fx.append((k, " ".join(w[1:-1]), w[-1], at))
            emit(f"{'fx' if k == 'fx' else 'mst'} {' '.join(w[1:])}", at)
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
            emit(f"songrow {len(sg.rows)} {_row_words(sg.rows[-1])}", at)
        elif k == "pc":
            if len(w) != 3:
                bad(at, "pc N PAT")
            n = num(at, w[1], 0, NPC - 1, "pc")
            p = 0 if w[2] == "-" else num(at, w[2], 1, NPAT, "pc pattern")
            sg.pcs[n] = p
            emit(f"pcmap {n} {w[2]}", at)
        else:
            bad(at, f"unknown keyword '{w[0]}' (tempo sound fx master pattern line rate transpose song row pc)")
    return sg


def to_script(sg, extra=(), pre=(), first=()):
    """(the simulator script text, the song line of each of its lines: None for the lead-in, PRE's and EXTRA's).
    FIRST's commands go before everything, the lead-in's wait too."""
    lines = [(c, None) for c in first] + [("wait 300", None)] + [(c, None) for c in pre] + list(sg.script) \
        + [(c, None) for c in extra]
    return "".join(c + "\n" for c, _ in lines), [a for _, a in lines]


def run(sg, extra=(), outdir=None, pre=(), first=()):
    """Apply the song in the simulator (after PRE's commands), then EXTRA's (dumps, expects). Returns its stdout; a
    refusal of the
    simulator is a SongError naming the song's line. Its files (the script, midi_out.txt) go to OUTDIR if given, else
    to a directory that is removed after."""
    if not HOST.exists():
        raise SongError("the simulator is not built: sh host/build_host.sh")
    script, lines = to_script(sg, extra, pre, first)
    with tempfile.TemporaryDirectory(prefix="x0x_song_") as tmp:
        od = Path(outdir) if outdir else Path(tmp)
        try:
            od.mkdir(parents=True, exist_ok=True)
            (od / "song.x0x").write_text(script, "utf-8")
            p = subprocess.run([str(HOST), str(od / "song.x0x"), str(od)], capture_output=True, text=True,
                               stdin=subprocess.DEVNULL, timeout=300)      # (the MCP server's stdin is its protocol)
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


# ------------------------------------------------------------------- backups ---
def data_format():
    """The data format this tree's firmware, and so its simulator, saves in."""
    m = re.search(r"^#define\s+DATA_FORMAT\s+(\d+)", (ROOT / "firmware" / "src" / "app" / "x0x.h").read_text("utf-8"),
                  re.M)
    if not m:
        raise SongError("no DATA_FORMAT in firmware/src/app/x0x.h")
    return int(m[1])


def read_backup(path):
    """The bytes of a backup this build loads whole. Checked here: a restore of another format's gives an empty project
    and says nothing."""
    try:
        image = Path(path).read_bytes()
        objs = x0x_backup.parse(image)[1]
    except (OSError, x0x_backup.BackupError) as e:
        raise SongError(f"{path}: {e}") from None
    why, got, want = x0x_backup.unusable(objs), x0x_backup.data_formats(objs), data_format()
    if not why and got != [want]:
        why = f"it is in data format {got[0]}, this build's is {want}" if got else \
            "no sounds or patterns in it (press SAVE on the FM-1, then back up again)"
    if why:
        raise SongError(f"{path}: {why}")
    return image


def _restore(tmp, image):
    """The lead-in that loads IMAGE (None: the factory project, an empty flash). The simulator's restore and backup take
    one word, so a path with a space would be cut: they only ever see names in TMP."""
    if image is None:
        return []
    (Path(tmp) / "base.x0b").write_bytes(image)
    return ["restore base.x0b", "expect restore_rc 0"]


def unsaved_note(path):
    """A line to say when a backup was taken while the FM-1 had changes it had not saved (playing), else ''."""
    if path and x0x_backup.parse(read_backup(path))[0] & 1:
        return f"note: {Path(path).name} was backed up with changes the FM-1 had not saved: they are not in it"
    return ""


def _write(path, data, new=False):
    """Whole or not at all: a file beside it, renamed over it. NEW: refused if it is there by now."""
    path = Path(path).resolve()                     # (a link stays a link)
    tmp = path.with_name(f".{path.name}.{os.getpid()}.tmp")
    try:
        tmp.write_bytes(data)
        if path.exists():
            if new:                                 # (it appeared while the simulator ran)
                raise SongError(f"{path}: exists already (overwrite to replace it)")
            os.chmod(tmp, path.stat().st_mode & 0o7777)
        os.replace(tmp, path)
    finally:
        if tmp.exists():
            tmp.unlink()


def _check_out(out, suffix, overwrite):
    """Refused before anything runs: so a device's backup is never replaced by accident."""
    if out.suffix.lower() != suffix:
        raise SongError(f"{out}: the name must end in {suffix}")
    if not out.parent.is_dir():
        raise SongError(f"{out}: no such directory: {out.parent}")
    if out.exists() and not overwrite:
        raise SongError(f"{out}: exists already (overwrite to replace it)")


def names(sg):
    """What a song names, in a few words."""
    got = [f"tempo {sg.tempo:g}"] if sg.tempo is not None else []
    got += [f"{len(sg.sounds)} sound params"] if sg.sounds else []
    got += [f"{len(sg.fx)} fx/master params"] if sg.fx else []
    got += ["patterns " + " ".join(map(str, sorted(sg.patterns)))] if sg.patterns else []
    got += [f"{len(sg.rows)} song rows"] if sg.rows is not None else []
    got += [f"{len(sg.pcs)} PC entries"] if sg.pcs else []
    return ", ".join(got) or "nothing"


def build(sg, out, base=None, overwrite=False):
    """Write OUT (.x0b): the song applied on BASE (a backup; none: the factory project). Returns what it did."""
    out = Path(out)
    _check_out(out, ".x0b", overwrite)
    image = read_backup(base) if base else None
    with tempfile.TemporaryDirectory(prefix="x0x_song_") as tmp:
        # a backup sends what the flash holds, and the factory project is on no flash until it is saved
        run(sg, ["tap SAVE", "backup out.x0b"], tmp, _restore(tmp, image))
        built = (Path(tmp) / "out.x0b").read_bytes()
    try:
        flags, objs = x0x_backup.parse(built)
    except x0x_backup.BackupError as e:
        raise SongError(f"{sg.name}: the simulator wrote no usable backup ({e}): nothing written") from None
    if flags & 1:                                   # not saved: the file holds the patterns as they were, or none
        raise SongError(f"{sg.name}: the project does not fit in the FM-1's memory (MEMORY FULL): nothing written")
    if x0x_backup.unusable(objs) or x0x_backup.data_formats(objs) != [data_format()] or not all(d for _, d in objs):
        raise SongError(f"{sg.name}: the simulator wrote an incomplete backup: nothing written")  # (a restore wipes)
    _write(out, built, not overwrite)
    did = f"{out}: {len(built)} bytes, {sg.name} on {base or 'the factory project'}; it names {names(sg)}"
    if not base:
        did += ("\nnote: restoring it replaces everything on the FM-1 with the factory project's, the GLO / MIDI settings, "
                "the FX and master params the song does not name and knob motion included. To keep them, build on a "
                "backup of the FM-1 (base)")
    return "\n".join(x for x in (did, unsaved_note(base)) if x)


# ------------------------------------------------------------ a project, read back ---
@dataclass
class Project:
    """A project in what a song can name, nothing more."""
    lines: dict                                     # pattern -> {part: (chart, rate, transpose)}
    sounds: dict                                    # part -> {name: value}, as dumpsound prints them
    tempo: float
    rows: list                                      # Row
    pcs: dict                                       # PC -> pattern, the ones set
    fx: dict = field(default_factory=dict)          # ('fx' | 'master', NAME) -> value, as dumpfx prints them (in order)


def dump(x0b=None, sg=None):
    """The Project of a backup (none: the factory's), with SG applied on it if given."""
    image = read_backup(x0b) if x0b else None
    ask = []
    for n in range(1, NPAT + 1):
        ask += [f"pattern {n}"] + [f"dumpline {p}" for p in PARTS]
    ask += [f"dumpsound {p}" for p in PARTS] + ["dumpsong", "dumpfx"]
    with tempfile.TemporaryDirectory(prefix="x0x_song_") as tmp:
        out = run(sg or Song(name=str(x0b or "the factory project")), ask, tmp, _restore(tmp, image))
    got = {k: [] for k in ("rate", "transpose", "steps", "sound", "tempo", "songlen", "songrow", "pcmap", "fx", "mst")}
    for ln in out.splitlines():
        k = ln.split(" ", 1)[0]
        if k in got:
            got[k].append(ln)
    if any(len(got[k]) != NPAT * len(PARTS) for k in ("rate", "transpose", "steps")) or len(got["tempo"]) != 1 \
            or not got["fx"] or not got["mst"]:
        raise SongError("the simulator's dump is not what this tool expects (rebuild it: sh host/build_host.sh)")
    each = zip(got["steps"], got["rate"], got["transpose"])     # in the order asked: no markers needed
    lines = {n: {} for n in range(1, NPAT + 1)}
    for n in lines:
        for p in PARTS:
            steps, rate, tr = next(each)
            lines[n][p] = (steps.split('"')[1], rate.split()[2], int(tr.split()[2]))
    sounds = {p: {} for p in PARTS}
    for ln in got["sound"]:
        _, p, name, value = ln.split()
        sounds[p][name] = value
    # rows and PCs: the song file's own statements by other names
    song = parse("\n".join(["song"] + ["row " + ln.split(None, 2)[2] for ln in got["songrow"]]
                           + ["pc" + ln[len("pcmap"):] for ln in got["pcmap"]]), "dumpsong")
    fx = {}
    for ln in got["fx"] + got["mst"]:               # (dumpfx prints the fx before the master's)
        w = ln.split()
        fx[("fx" if w[0] == "fx" else "master", " ".join(w[1:-1]))] = w[-1]
    return Project(lines, sounds, float(got["tempo"][0].split()[1]), song.rows, song.pcs, fx)


def diff(proj, base):
    """The Song that makes BASE into PROJ."""
    sg = Song(tempo=proj.tempo if proj.tempo != base.tempo else None)
    # another engine on the STAB or the PAD sets its whole sound, so then every one of its knobs is named
    other = {p for p in PARTS if proj.sounds[p].get("Engine") != base.sounds[p].get("Engine")}
    sg.sounds = [(p, k, v, 0) for p in PARTS for k, v in proj.sounds[p].items()
                 if base.sounds[p].get(k) != v or (p in other and k not in MIXER_NAMES)]
    for n in range(1, NPAT + 1):
        for p in PARTS:
            (chart, rate, tr), (b_chart, b_rate, b_tr) = proj.lines[n][p], base.lines[n][p]
            if (chart, rate, tr) == (b_chart, b_rate, b_tr):
                continue
            ent = Line(rate=rate if rate != b_rate else "", transpose=tr if tr != b_tr else None)
            if chart != b_chart:
                try:                                # (the panel's keyboard and TB-3PO reach past C0..C8)
                    ent.chart = chart_canon(chart)
                except ValueError as e:
                    raise SongError(f"pattern {n} {p}: a song cannot carry this line: {e}") from None
            sg.patterns.setdefault(n, {})[p] = ent
    if [(r.pats, r.rep, r.mute) for r in proj.rows] != [(r.pats, r.rep, r.mute) for r in base.rows]:
        sg.rows = list(proj.rows)
    sg.pcs = {n: proj.pcs.get(n, 0) for n in range(NPC) if proj.pcs.get(n, 0) != base.pcs.get(n, 0)}
    # in dumpfx's order: COMP sets THRESH RATIO MAKEUP, so then they are named too (after it), as the project has them
    differ = {k for k, v in proj.fx.items() if base.fx.get(k) != v}
    if ("master", "COMP") in differ:
        differ |= {("master", n) for n in COMP_DETAILS}
    sg.fx = [(s, n, v, 0) for (s, n), v in proj.fx.items() if (s, n) in differ]
    return sg


def song_text(sg):
    """The song as text in one canonical form: tempo, sounds by part and name, patterns and their parts in order, the
    song's rows, the PCs."""
    out = [f"tempo {sg.tempo:g}"] if sg.tempo is not None else []
    sounds = {(PARTS.index(p), k.lower()): f"sound {p} {k} {v}" for p, k, v, _ in sg.sounds}  # (the last wins)
    out += [sounds[k] for k in sorted(sounds, key=lambda k: (k[0], k[1] != "engine", k[1]))]  # (Engine first)
    fx = {}                                     # in the order given (COMP before THRESH): a param said twice
    for s, n, v, _ in sg.fx:                    # goes where its last line is, as that is the one that applies
        fx.pop((s, n.upper()), None)
        fx[(s, n.upper())] = f"{s} {n.upper()} {v}"
    out += list(fx.values())
    for n in sorted(sg.patterns):
        out += ["", f"pattern {n}"]
        for p in (p for p in PARTS if p in sg.patterns[n]):
            ent = sg.patterns[n][p]
            out += [f"  line {p}  {ent.chart}"] if ent.chart else []
            out += [f"  rate {p} {ent.rate}"] if ent.rate else []
            out += [f"  transpose {p} {ent.transpose}"] if ent.transpose is not None else []
    if sg.rows is not None:
        out += ["", "song"] + [f"  row {_row_words(r)}" for r in sg.rows]
    if sg.pcs:
        out += [""] + [f"pc {n} {sg.pcs[n] or '-'}" for n in sorted(sg.pcs)]
    return "\n".join(out).strip("\n") + "\n"


def _import_text(sg, source, base):
    one = lambda p: " ".join(Path(p).name.split())          # (a name stays inside its comment)
    return (f"# from {one(source)}: what differs from {one(base) if base else 'the factory project'}\n"
            f"# build it on {one(source)} (or a newer backup of that FM-1): on the factory project, a restore gives up\n"
            "# what a song does not carry\n"
            "# a song does not carry: swing, direction, TB-3PO settings, MIDI settings, knob motion\n\n"
            + song_text(sg))


def _song_text(sg, source, base):
    """A song file as text: what it changes on BASE, without the advice for a backup (_import_text's)."""
    one = lambda p: " ".join(Path(p).name.split())
    return (f"# {one(source)} on {one(base) if base else 'the factory project'}: what it changes there\n"
            "# a song does not carry: swing, direction, TB-3PO settings, MIDI settings, knob motion\n\n" + song_text(sg))


def import_(x0b, base=None):
    """The song text of a backup: what differs from BASE (none: the factory project)."""
    notes = [unsaved_note(f) for f in (x0b, base)]  # (and both refused here, before the simulator runs)
    return "".join(f"# {n}\n" for n in notes if n) + _import_text(diff(dump(x0b), dump(base)), x0b, base)


def import_file(x0b, out, base=None, overwrite=False):
    """Write OUT (.x0s): import_ of the backup. Returns what it did."""
    out = Path(out)
    _check_out(out, ".x0s", overwrite)
    text = import_(x0b, base)
    _write(out, text.encode("utf-8"), not overwrite)
    did = f"{out}: from {x0b} on {base or 'the factory project'}; it names {names(parse(text, out.name))}"
    return "\n".join([did] + [n for n in (unsaved_note(x0b), unsaved_note(base)) if n])


def grid(lines, parts=PARTS):
    """A pattern's lines as one step grid: a column a step, padded to its widest token, '|' every 4."""
    toks = {p: lines[p][0].replace("|", " ").split() for p in parts}
    width = [max(len(t[i]) for t in toks.values() if i < len(t)) for i in range(max(map(len, toks.values())))]
    out = []
    for p in parts:
        cells = "".join((" | " if i and i % 4 == 0 else " " if i else "") + t.ljust(width[i])
                        for i, t in enumerate(toks[p]))
        _, rate, tr = lines[p]
        note = ([f"rate {rate}"] if rate != "1/16" else []) + ([f"transpose {tr:+d}"] if tr else [])
        out.append(f"  {p:4}  {cells.rstrip()}" + (f"   ({', '.join(note)})" if note else ""))
    return "\n".join(out)


def show(path, pattern=None, base=None):
    """A song (applied on BASE) or a backup as text: one pattern's five lines as it will play, or the whole as a song
    (what differs from BASE) with the lines it names as grids."""
    path = Path(path)
    if pattern is not None and not 1 <= pattern <= NPAT:
        raise SongError(f"pattern N: '{pattern}' is not 1..{NPAT}")
    if path.suffix.lower() == ".x0b":
        proj = dump(path)
    else:
        try:
            text = path.read_text("utf-8")
        except (OSError, UnicodeDecodeError) as e:
            raise SongError(f"{path}: {e}") from None
        proj = dump(base, parse(text, path.name))
    if pattern is not None:
        return f"pattern {pattern}\n{grid(proj.lines[pattern])}\n"
    sg = diff(proj, dump(base))
    out = _import_text(sg, path, base) if path.suffix.lower() == ".x0b" else _song_text(sg, path, base)
    for n in sorted(sg.patterns):
        out += f"\npattern {n}\n{grid(proj.lines[n], [p for p in PARTS if p in sg.patterns[n]])}\n"
    return out


# ------------------------------------------------------------------ hearing it ---
def _row_range(rows, total):
    """(first, last), 1-based, of 'all', 'N' or 'N-M' in a song of TOTAL rows."""
    if not total:
        raise SongError("the song has no rows: give patterns instead")
    if str(rows).lower() == "all":
        return 1, total
    m = re.fullmatch(r"(\d+)(?:-(\d+))?", str(rows))
    a, b = (int(m[1]), int(m[2] or m[1])) if m else (0, 0)
    if not 1 <= a <= b <= total:
        raise SongError(f"rows: '{rows}' is not all, N or N-M within 1..{total}")
    return a, b


def _fx_overrides(fx, master):
    """The simulator's commands for one-off FX / master settings ({name: value} each), in the order given."""
    out = []
    for sec, given in (("fx", fx), ("master", master)):
        for name, value in (given or {}).items():
            name, value = " ".join(str(name).split()), str(value).strip()
            for what, word, pat in (("name", name, r"[^\s\"#]+(?: [^\s\"#]+)*"), ("value", value, r"[^\s\"#]+")):
                if not re.fullmatch(pat, word):
                    raise SongError(f"{sec}: the {what} '{word}' is not words of letters, digits and signs")
            out.append(f"{'fx' if sec == 'fx' else 'mst'} {name} {value}")
    return out


def _check_overrides(over, what):
    """Refuse a one-off setting the simulator refuses (a name, a value) in a short run of its own: before the long
    ones."""
    if over:
        try:
            run(Song(name=what), over)
        except SongError as e:                      # (the simulator names no song line for it)
            m = re.search(r"^.*?: (.*) \(simulator line \d+\)$", str(e), re.S)
            raise SongError(f"{what}: {m[1]}" if m else str(e)) from None


def render(src, out_dir, base=None, patterns=None, rows=None, bars=None, tempo=None, parts=None, click=False,
           fx=None, master=None):
    """OUT_DIR/render.wav: a song (.x0s, on BASE) or a backup (.x0b) as it plays. PATTERNS: each for BARS bars (4), in
    the order given. ROWS ('all', 'N', 'N-M'): the song's own rows from N, BARS bars or the rows' own length. PARTS: only
    these are heard. FX, MASTER ({name: value}): set after the song's own statements, for this render only (the file is
    not changed). Returns (the WAV's path, what to say about it: a list of lines)."""
    src, out_dir = Path(src), Path(out_dir)
    over = _fx_overrides(fx, master)
    if (patterns is None) == (rows is None):
        raise SongError("give patterns or rows, one of them")
    if bars is not None and not 1 <= bars <= MAXBARS:
        raise SongError(f"bars: '{bars}' is not 1..{MAXBARS}")
    if tempo is not None and not (20 <= tempo <= 275 and round(tempo, 1) == tempo):
        raise SongError("tempo: 20..275, one decimal at most")
    if parts is not None and not parts:
        raise SongError("parts: name at least one")
    heard = PARTS if parts is None else tuple(dict.fromkeys(_part_name(p) for p in parts))
    if src.suffix.lower() == ".x0b":
        if base:
            raise SongError("a backup is rendered as it is: base goes with a song")
        sg, base = Song(name=src.name), src
    else:
        try:
            sg = parse(src.read_text("utf-8"), src.name)
        except (OSError, UnicodeDecodeError) as e:
            raise SongError(f"{src}: {e}") from None
    _check_overrides(over, sg.name)
    proj = dump(base, sg)                           # the lines and the rows, as they will play
    unheard = tuple(p for p in PARTS if p not in heard)

    def mutes(r):
        return tuple(p for p in PARTS if p in r.mute or p in unheard)

    if patterns is not None:
        if not patterns or any(not 1 <= n <= NPAT for n in patterns):
            raise SongError(f"patterns: 1..{NPAT}, at least one")
        each = 4 if bars is None else bars
        total, start = each * len(patterns), 1
        if total > MAXBARS:
            raise SongError(f"{total} bars: a render takes at most {MAXBARS}")
        played = []                                 # a throwaway song: a row plays a pattern 1 to 8 times
        for n in patterns:
            played += [Row((n,) * 6, min(8, each - k), unheard) for k in range(0, each, 8)]
        script = ["songlen 0"] + [f"songrow {i} {_row_words(r)}" for i, r in enumerate(played, 1)]
    else:
        start, last = _row_range(rows, len(proj.rows))
        chosen = proj.rows[start - 1:last]
        total = sum(r.rep for r in chosen) if bars is None else bars
        if total > MAXBARS:
            raise SongError(f"{total} bars: a render takes at most {MAXBARS} (give bars, or fewer rows)")
        # BARS past the chosen rows plays on, as the song does: into the next ones, then from row 1
        order, played, left, i = proj.rows, [], total, start - 1
        while left > 0:
            played.append(order[i % len(order)])
            left -= order[i % len(order)].rep
            i += 1
        script = [f"songrow {i} {_row_words(Row(r.pats, r.rep, mutes(r)))}" for i, r in enumerate(proj.rows, 1)
                  if mutes(r) != r.mute]

    extra = over + ([f"tempo {tempo:g}"] if tempo is not None else []) + script + (["click on"] if click else []) \
        + ["wav render.wav", f"playsong {start}", f"waitbars {total} stop", "wait 2000", "wavstop"]
    try:
        out_dir.mkdir(parents=True, exist_ok=True)
    except OSError as e:
        raise SongError(f"{out_dir}: {e}") from None
    wav = out_dir / "render.wav"
    wav.unlink(missing_ok=True)
    run(sg, extra, out_dir, _restore(out_dir, read_backup(base) if base else None), first=["load 0"])
    if not wav.is_file():
        raise SongError(f"{sg.name}: the simulator wrote no WAV")

    bpm = proj.tempo if tempo is None else tempo
    what = f"patterns {' '.join(map(str, patterns))}" if patterns is not None else f"rows from {start}"
    notes = [f"{what}: {total} bars at {bpm:g} BPM" + (f", only {' '.join(heard)}" if unheard else "")]
    notes += ["for this render: " + ", ".join(("master" + c[3:]) if c.startswith("mst ") else c for c in over)] \
        if over else []
    notes += [n for n in (unsaved_note(base),) if n]
    return wav, notes


def line_generate(root="A1", scale="MIN", length=16, octaves=2, seed=None, density=70, accent=40, slide=25):
    """(chart, seed): a TB-3PO line from the firmware's own generator. The same settings and seed give the same line;
    without a seed one is picked. The defaults are the panel's."""
    if seed is None:
        seed = random.randrange(1, 100000)
    for what, v, lo, hi in (("length", length, 1, MAXSTEPS), ("octaves", octaves, 1, 3), ("seed", seed, 0, 2**32 - 1),
                            ("density", density, 0, 100), ("accent", accent, 0, 100), ("slide", slide, 0, 100)):
        if not lo <= v <= hi:
            raise SongError(f"{what}: '{v}' is not {lo}..{hi}")
    for what, word in (("root", root), ("scale", scale)):
        if not re.fullmatch(r"[A-Za-z0-9#]+", word):    # (it goes into the script; the simulator knows the names)
            raise SongError(f"{what}: '{word}' is not a name")
    out = run(Song(name="line_generate"),
              [f"line 303A {seed} {density} {accent} {slide} root {root} scale {scale} len {length} oct {octaves}",
               "dumpline 303A"])
    m = re.search(r'^steps 303A "(.*)"$', out, re.M)
    if not m:
        raise SongError("the simulator gave no line (rebuild it: sh host/build_host.sh)")
    try:
        return chart_canon(m[1]), seed
    except ValueError as e:                             # (a root up high: notes past C8)
        raise SongError(f"this line does not fit in a chart: {e}") from None


# ------------------------------------------------------------- editing a song file ---
def _load(path):
    """([text, ending] of each line, the file's newline); a file that is not there is an empty song."""
    if path.suffix.lower() != ".x0s":               # (an edit never lands in some other kind of file)
        raise SongError(f"{path}: the name must end in .x0s")
    try:
        text = path.read_bytes().decode("utf-8") if path.exists() else ""    # (bytes: its newlines are kept)
    except (OSError, UnicodeDecodeError) as e:
        raise SongError(f"{path}: {e}") from None
    if not path.parent.is_dir():
        raise SongError(f"{path}: no such directory: {path.parent}")
    rows = [[b, f[len(b):]] for b, f in zip(text.splitlines(), text.splitlines(keepends=True))]
    return rows, next((e for _, e in rows if e), "\n")


def _statements(rows):
    """(line index, keyword, words, the pattern block it is in) of each statement, as parse reads them."""
    out, pat = [], None
    for i, (body, _) in enumerate(rows):
        w = COMMENT.sub("", body).split()
        if not w:
            continue
        k = w[0].lower()
        if k == "pattern":
            pat = int(w[1]) if len(w) > 1 and w[1].lstrip("+").isdecimal() else None
        elif k == "song":
            pat = None
        out.append((i, k, w, pat))
    return out


def _replace(rows, i, keep, value):
    """Line I's statement with VALUE after its first KEEP words: its indent, spacing and comment stay."""
    body = rows[i][0]
    m = COMMENT.search(body)
    code, comment = (body[:m.start()], body[m.start():]) if m else (body, "")
    head = re.match(r"\s*\S+" + r"(?:\s+\S+)" * (keep - 1), code)[0]
    gap = re.match(r"\s*", code[len(head):])[0] or " "
    rows[i][0] = head + gap + value + code[len(code.rstrip()):] + comment


def _insert(rows, at, texts, nl):
    if at and not rows[at - 1][1]:                  # (the last line had no newline)
        rows[at - 1][1] = nl
    rows[at:at] = [[t, nl] for t in texts]


def _indent(rows, i):
    return re.match(r"\s*", rows[i][0])[0]


def _new_block(rows, n, texts, nl):
    """'pattern N' and its statements: before the first higher pattern, else before the song or the PCs, else last."""
    st = _statements(rows)
    at = next((i for i, k, w, pat in st if k == "pattern" and pat is not None and pat > n), None)
    if at is None:
        def ends_blocks(i):         # no line or row of an open block after line I: it would move to the new one
            words = ("pattern", "song", "line", "rate", "transpose", "row")
            return next((k for j, k, _, _ in st if j > i and k in words), "song") in ("pattern", "song")
        at = next((i for i, k, _, _ in st if k == "song" or (k == "pc" and ends_blocks(i))), None)
    if at is None:
        at = len(rows)
    else:
        above = at                                  # the comments heading that statement stay with it
        while above and rows[above - 1][0].lstrip().startswith("#"):
            above -= 1
        at = above or at                            # (comments from the top of the file are the file's)
    block = [f"pattern {n}"] + ["  " + t for t in texts]
    if at and rows[at - 1][0].strip():
        block.insert(0, "")
    if at < len(rows) and rows[at][0].strip():
        block.append("")
    _insert(rows, at, block, nl)


def _commit(path, rows):
    """Write the edited song only if it applies: the simulator is the authority on param names and values."""
    text = "".join(b + e for b, e in rows)
    run(parse(text, path.name))
    _write(path, text.encode("utf-8"))


def _part_name(part):
    if part.upper() not in PARTS:
        raise SongError(f"no part '{part}' ({' '.join(PARTS)})")
    return part.upper()


def line_write(path, pattern, part, chart, rate=None, transpose=None):
    """Set a part's line (and rate, transpose) in a pattern of a song file, keeping its comments and layout. Returns
    what it did; a refusal (SongError) leaves the file as it was."""
    path, p = Path(path), _part_name(part)
    if not 1 <= pattern <= NPAT:
        raise SongError(f"pattern N: '{pattern}' is not 1..{NPAT}")
    try:
        chart = chart_canon(chart)
    except ValueError as e:
        raise SongError(f"line {p}: {e}") from None
    if rate is not None and rate not in RATES:      # (checked here: they go into the file's text)
        raise SongError(f"rate PART {'|'.join(RATES)}")
    if transpose is not None and not -24 <= transpose <= 24:
        raise SongError(f"transpose: '{transpose}' is not -24..24")
    rows, nl = _load(path)
    did, new = [], []
    for kw, value, gap in (("line", chart, "  "), ("rate", rate, " "), ("transpose", transpose, " ")):
        if value is None:
            continue
        st = _statements(rows)
        same = [i for i, k, w, pat in st if pat == pattern and k == kw and len(w) > 1 and w[1].upper() == p]
        block = [(i, k) for i, k, _, pat in st if pat == pattern and k in ("pattern", "line", "rate", "transpose")]
        text = f"{kw} {p}{gap}{value}"
        if same:
            _replace(rows, same[-1], 2, str(value))             # (the last one is what applies)
            did.append(f"{kw} replaced")
        elif block:
            i, k = block[-1]
            _insert(rows, i + 1, [_indent(rows, i) + ("  " if k == "pattern" else "") + text], nl)
            did.append(f"{kw} added")
        else:
            new.append(text)
            did.append(f"{kw} added")
    if new:                                         # no block yet: the line makes it, rate and transpose with it
        _new_block(rows, pattern, new, nl)
    _commit(path, rows)
    return f"{path}: pattern {pattern} {p}: {', '.join(did)}\n  {chart}"


def sound_set(path, part, name, value):
    """Set a sound param in a song file. Returns what it did; a refusal (SongError) leaves the file as it was."""
    path, p, value = Path(path), _part_name(part), str(value)
    for what, word in (("name", name), ("value", value)):
        if not re.fullmatch(r"(?!#)\S+", word):
            raise SongError(f"sound PART NAME VALUE: the {what} is one word, not '{word}'")
    rows, nl = _load(path)
    st = _statements(rows)
    same = [i for i, k, w, _ in st if k == "sound" and len(w) > 2 and w[1].upper() == p
            and w[2].lower() == name.lower()]
    part_first = [i for i, k, w, _ in st if k == "sound" and len(w) > 2 and w[1].upper() == p]
    if same:
        _replace(rows, same[-1], 3, value)
    elif name.lower() == "engine" and part_first:       # before the part's other params
        _insert(rows, part_first[0], [_indent(rows, part_first[0]) + f"sound {p} {name} {value}"], nl)
    else:
        after = [i for i, k, _, _ in st if k == "sound"] or [i for i, k, _, _ in st if k == "tempo"]
        if after:
            _insert(rows, after[-1] + 1, [_indent(rows, after[-1]) + f"sound {p} {name} {value}"], nl)
        else:
            at = 0
            while at < len(rows) and rows[at][0].lstrip().startswith("#"):
                at += 1
            _insert(rows, at, [f"sound {p} {name} {value}"], nl)
    _commit(path, rows)
    return f"{path}: sound {p} {name} {value} ({'replaced' if same else 'added'})"


def _fxinfo(sg, base=None, names=()):
    """The simulator's fxinfo on SG applied on BASE: a dict a param (section, name, max, labels, value, readout), in
    order. With NAMES ((section, name) each): what each resolves to, the param's dict or the refusal's text."""
    image = read_backup(base) if base else None
    ask = [f"fxinfo {s} {n}" for s, n in names] or ["fxinfo"]
    with tempfile.TemporaryDirectory(prefix="x0x_song_") as tmp:
        out = run(sg, ask, tmp, _restore(tmp, image))
    got = []
    for ln in out.splitlines():
        f = ln.split("\t")
        if f[0] == "?" and len(f) == 2:
            got.append(f[1])
        elif f[0] in ("fx", "master") and len(f) == 6:
            got.append(dict(section=f[0], name=f[1], max=int(f[2]), labels=[] if f[3] == "-" else f[3].split(" "),
                            value=int(f[4]), readout=f[5]))
    if (len(got) != len(names)) if names else (not got or any(isinstance(g, str) for g in got)):
        raise SongError("the simulator's fxinfo is not what this tool expects (rebuild it: sh host/build_host.sh)")
    return got


def fx_set(path, section, name, value):
    """Set an FX or master param (SECTION 'fx' | 'master'; NAME the screen's, or the end of only one) in a song file:
    written in full, after the song's other fx and master lines. COMP sets THRESH, RATIO and MAKEUP, so a new COMP goes
    above the song's lines of those, and one of those set goes below the COMP. Returns what it did; a refusal
    (SongError) leaves the file as it was."""
    path, sec, value = Path(path), str(section).lower(), str(value).strip()
    if sec not in ("fx", "master"):
        raise SongError(f"section: '{section}' is not fx or master")
    name = " ".join(str(name).split())
    for what, word, pat in (("name", name, r"[^\s\"#]+(?: [^\s\"#]+)*"), ("value", value, r"[^\s\"#]+")):
        if not re.fullmatch(pat, word):
            raise SongError(f"{sec} NAME VALUE: the {what} '{word}' is not words of letters, digits and signs")
    rows, nl = _load(path)
    st = _statements(rows)
    mine = [(i, k, w) for i, k, w, _ in st if k in ("fx", "master") and len(w) >= 3]
    got = _fxinfo(Song(name=path.name), names=[(sec, name)] + [(k, " ".join(w[1:-1])) for _, k, w in mine])
    if isinstance(got[0], str):
        raise SongError(f"{path}: {got[0]}")
    full = got[0]["name"]
    known = [(i, (g["section"], g["name"])) for (i, _, _), g in zip(mine, got[1:]) if isinstance(g, dict)]
    same = [i for i, k in known if k == (sec, full)]
    comps = [i for i, k in known if k == ("master", "COMP")]        # COMP sets its details: a line of one above
    details = [i for i, k in known if k[0] == "master" and k[1] in COMP_DETAILS]   # it does nothing
    how = "replaced" if same else "added"
    if same:
        _replace(rows, same[-1], 1, f"{full} {value}")      # (the last one is what applies; a short name made whole)
        if sec == "master" and full in COMP_DETAILS and comps and comps[-1] > same[-1]:
            row = rows.pop(same[-1])                        # below the COMP, so that it applies; its comment goes along
            if not rows[comps[-1] - 1][1]:                  # (the COMP was the last line, with no newline)
                rows[comps[-1] - 1][1], row[1] = row[1] or nl, ""
            rows.insert(comps[-1], row)
            how = "moved below master COMP, which sets it"
    else:
        after = [i for i, _, _ in mine] or [i for i, k, _, _ in st if k == "sound"] \
            or [i for i, k, _, _ in st if k == "tempo"]
        if (sec, full) == ("master", "COMP") and details:  # above the details, so that they still apply
            _insert(rows, details[0], [_indent(rows, details[0]) + f"{sec} {full} {value}"], nl)
            named = list(dict.fromkeys(k[1] for i, k in known if i in details))
            how = f"added above the song's {' and '.join(named)}, so that " \
                + ("they still apply" if len(named) > 1 else "it still applies")
        elif after:
            _insert(rows, after[-1] + 1, [_indent(rows, after[-1]) + f"{sec} {full} {value}"], nl)
        else:
            at = 0
            while at < len(rows) and rows[at][0].lstrip().startswith("#"):
                at += 1
            _insert(rows, at, [f"{sec} {full} {value}"], nl)
    _commit(path, rows)
    return f"{path}: {sec} {full} {value} ({how})"


def fx_params(path=None, base=None):
    """Every FX and master param of a song (on BASE), a backup or (no PATH) BASE or the factory project: name, value,
    what it takes and the screen's readout, as text."""
    if path is None:
        sg = Song(name=str(base or "the factory project"))
    elif Path(path).suffix.lower() == ".x0b":
        if base:
            raise SongError("a backup is read as it is: base goes with a song")
        sg, base = Song(name=Path(path).name), path
    else:
        try:
            sg = parse(Path(path).read_text("utf-8"), Path(path).name)
        except (OSError, UnicodeDecodeError) as e:
            raise SongError(f"{path}: {e}") from None
    out = [f"{'':7}{'NAME':15} {'VALUE':>6}  {'SCREEN':8}  TAKES"]
    for g in _fxinfo(sg, base):
        shown = g["labels"][g["value"]] if g["labels"] and g["value"] <= g["max"] else str(g["value"])
        takes = " ".join(g["labels"]) + f" (or 0..{g['max']})" if g["labels"] else f"0..{g['max']}"
        takes += " or DIGI (0)" if g["name"] == "DELAY TAPE" else ""
        out.append(f"{g['section']:7}{g['name']:15} {shown:>6}  {g['readout']:8}  {takes}")
    return "\n".join(out) + "\n"


def main(argv):
    ap = argparse.ArgumentParser(prog="x0x_song.py", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for cmd, args in (("script", ["song"]), ("check", ["song"]), ("build", ["song", "out"]),
                      ("import", ["x0b", "out"]), ("show", ["file"])):
        sp = sub.add_parser(cmd)
        for a in args:
            sp.add_argument(a)
        if cmd in ("build", "import", "show"):
            sp.add_argument("--base", metavar="X0B", help="the backup it is applied on (default: the factory project)")
        if cmd in ("build", "import"):
            sp.add_argument("--overwrite", action="store_true", help="replace OUT if it is there")
        if cmd == "show":
            sp.add_argument("--pattern", type=int, metavar="N")
    sp = sub.add_parser("render")
    sp.add_argument("file")
    sp.add_argument("outdir")
    sp.add_argument("--base", metavar="X0B")
    sp.add_argument("--patterns", type=lambda v: [int(n) for n in v.split(",")], metavar="N,N")
    sp.add_argument("--rows", metavar="all|N|N-M")
    sp.add_argument("--bars", type=int)
    sp.add_argument("--tempo", type=float)
    sp.add_argument("--parts", type=lambda v: v.split(","), metavar="P,P")
    sp.add_argument("--click", action="store_true")
    for sec in ("fx", "master"):
        sp.add_argument("--" + sec, action="append", default=[], metavar="'NAME=V'",
                        help=f"a {sec} param for this render only (again for more)")
    sp = sub.add_parser("fx")
    sp.add_argument("file", nargs="?")
    sp.add_argument("--base", metavar="X0B")
    sp = sub.add_parser("generate")
    for name, kind in (("root", str), ("scale", str), ("length", int), ("octaves", int), ("seed", int),
                       ("density", int), ("accent", int), ("slide", int)):
        sp.add_argument("--" + name, type=kind)
    a = ap.parse_args(argv[1:])
    try:
        if a.cmd == "render":
            over = {}
            for sec in ("fx", "master"):
                for kv in getattr(a, sec):
                    if "=" not in kv:
                        raise SongError(f"--{sec} '{kv}': NAME=VALUE")
                    k, v = kv.rsplit("=", 1)
                    over.setdefault(sec, {})[k] = v
            wav, notes = render(a.file, a.outdir, a.base, a.patterns, a.rows, a.bars, a.tempo, a.parts, a.click,
                                over.get("fx"), over.get("master"))
            print("\n".join([str(wav)] + notes))
        elif a.cmd == "fx":
            sys.stdout.write(fx_params(a.file, a.base))
        elif a.cmd == "generate":
            chart, seed = line_generate(**{k: v for k, v in vars(a).items() if k != "cmd" and v is not None})
            print(f"seed {seed}: {chart}")
        elif a.cmd == "import":
            print(import_file(a.x0b, a.out, a.base, a.overwrite))
        elif a.cmd == "show":
            sys.stdout.write(show(a.file, a.pattern, a.base))
        else:
            sg = parse(Path(a.song).read_text("utf-8"), a.song)
            if a.cmd == "script":
                sys.stdout.write(to_script(sg)[0])
            elif a.cmd == "build":
                print(build(sg, a.out, a.base, a.overwrite))
            else:
                run(sg)
                print(f"{a.song}: ok ({len(sg.script)} commands applied)")
    except (SongError, OSError, UnicodeDecodeError) as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
