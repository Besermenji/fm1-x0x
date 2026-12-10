#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/x0x_song.py and the simulator's song commands, with made-up songs only:
 - the step chart in Python, and Python and the simulator agreeing on it (200 random charts printed back exactly, and
   accepting / refusing the same bad ones);
 - tests/songs/madeup.x0s (a 303 line and a STAB line among others) parsed and applied in the simulator, every field
   read back (dumpline, dumpsound, dumpsong);
 - what the parser and the simulator refuse, each naming the song's line;
 - a song that names no rows leaves the base's alone.
Needs build/host/x0x_host (run after host-build)."""
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import x0x_song as xs  # noqa: E402

fails = []


def check(ok, what):
    print(("  ok  " if ok else "  FAIL ") + what)
    if not ok:
        fails.append(what)


def refused(text, want_line, want_text, name="t.x0s", sim=False):
    """The song is refused at want_line with want_text in the message (by the parser, or by the simulator if sim)."""
    try:
        sg = xs.parse(text, name)
        if sim:
            xs.run(sg)
        check(False, f"refused: {want_text}")
    except xs.SongError as e:
        check(str(e).startswith(f"{name}:{want_line}:") and want_text in str(e), f"refused at {want_line}: {e}")


def sim_script(src):
    with tempfile.TemporaryDirectory(prefix="x0x_song_t_") as t:
        d = Path(t)
        (d / "s.x0x").write_text("wait 300\n" + src, "utf-8")
        p = subprocess.run([str(xs.HOST), str(d / "s.x0x"), str(d)], capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout


# ---------------------------------------------------------------- the chart, in Python ---
ST = xs.chart_parse("C2 C2^ D#3~ G1^~ - -~ . C8 | C0")
check(len(ST) == 9 and ST[0] == ("note", 36, False, False) and ST[3] == ("note", 31, True, True), "chart tokens")
check(ST[4] == ("tie", 31, False, False) and ST[5] == ("tie", 31, False, True) and ST[6] == ("rest", 31, False, False), "tie, tie slide, rest (each carries the note before)")
check(ST[7][1] == 108 and ST[8][1] == 12, "C8 and C0 are the ends")
check(xs.chart_canon("C2|D2 -  .  E2 F2") == "C2 D2 - . | E2 F2", "canonical form: single spaces, a bar mark every 4")
# a tie plays as a note of its own when nothing sounds (after a rest, or turned round): it can name its note, accent
check(xs.chart_canon("C2 -E2^ - -G2~ -^ -D2") == "C2 -E2^ - -G2~ | -^ -D2", "a tie names its own note / accent only when needed")
check(xs.chart_canon("-E2 -G2 -D2^ .") == "-E2 -G2 -D2^ ." and xs.chart_parse("-E2 -G2 .")[1][1] == 43, "ties that name their notes need no note step")
check(xs.chart_canon("-E2 C3 - -C3") == "-E2 C3 - -", "a tie naming the carried note prints plain")
for bad, why in [("", "no steps"), ("H2", "bad step"), ("C2^^", "bad step"), ("C2~^", "bad step"), ("E#2", "bad step"),
                 ("B#1", "bad step"), ("Db2", "bad step"), ("C9", "range"), ("C-1", "range"), ("- -", "tie"),
                 ("-C9", "range"), ("-^C2", "bad step"), ("-E#2", "bad step"), ("--", "bad step"), ("-.", "bad step"),
                 ("^", "bad step"), ("~", "bad step"), ("C2 x", "bad step"),
                 ("c2", "bad step"), (" ".join(["."] * 65), "64")]:
    try:
        xs.chart_parse(bad)
        check(False, f"chart '{bad[:20]}' refused")
    except ValueError as e:
        check(why in str(e), f"chart '{bad[:20]}' refused: {e}")

# ---------------------------------------------------- Python and the simulator agree on charts ---
rnd = random.Random(2026)
TOK = [".", "-", "-~", "-^", "-^~", "-E2", "-G#3^", "-C0~", "-B4^~", "C2", "C2^", "C2~", "C2^~", "G#1", "A3^", "B4~", "C0", "C8", "F#5^~", "D#2"]
charts = []
for _ in range(200):
    n = rnd.randint(1, 64)
    charts.append(" ".join(["C3"] + [rnd.choice(TOK) for _ in range(n - 1)]) if n > 1 else "C3")
src = "".join(f'steps 303A "{c}"\ndumpline 303A\n' for c in charts)
rc, out = sim_script(src)
got = re.findall(r'^steps 303A "(.*)"$', out, re.M)
check(rc == 0 and len(got) == 200, f"simulator ran 200 charts (rc {rc})")
check(got == [xs.chart_canon(c) for c in charts], "dumpline prints what Python's chart_print prints, 200 charts")
check(all(xs.chart_canon(g) == g for g in got), "and printing is stable")
BADTOK = ["H2", "C", "C#", "C2^^", "C2~^", "E#2", "Db2", "C9", "C-1", "-^C2", "-C9", "-E#2", "--", "-.", "..", ".~", "10", "c2", "C2^~~", "x", "B#3", "^", "~"]
agree = 0
for _ in range(60):
    toks = [rnd.choice(TOK) for _ in range(rnd.randint(2, 9))]
    toks[rnd.randrange(len(toks))] = rnd.choice(BADTOK)
    chart = " ".join(["C3"] + toks)
    try:
        xs.chart_parse(chart)
        py = True
    except ValueError:
        py = False
    rc, out = sim_script(f'steps 303A "{chart}"\n')
    agree += (rc == 0) == py and (rc in (0, 2))
check(agree == 60, f"Python and the simulator accept / refuse the same 60 charts with a bad token ({agree})")

# ---------------------------------------------------------------- a made-up song, read back ---
path = ROOT / "tests" / "songs" / "madeup.x0s"
sg = xs.parse(path.read_text("utf-8"), path.name)
check(sg.tempo == 128.5 and set(sg.patterns) == {1, 2} and len(sg.rows) == 3 and sg.pcs == {0: 1, 1: 2, 9: 0},
      "madeup.x0s parses: tempo, two patterns, three rows, three PC entries")
check(sg.rows[1].rep == 2 and sg.rows[2].mute == ("303B", "SUB", "PAD"), "a row's repeats and mutes")
check(sg.patterns[1]["303A"].chart == "C2 C2^ . D#2~ | F2 - . C3^ | C2 . C2 . | G1~ C2 - -~", "a 303 line, canonical")
check(sg.patterns[1]["STAB"].chart == "C3 - - - | . . . . | D#3 - . . | . . . .", "a STAB line, canonical")

extra = ["dumpsong"]
for n, parts in sorted((n, sorted(p)) for n, p in sg.patterns.items()):
    extra.append(f"pattern {n}")
    extra += [f"dumpline {p}" for p in parts]
extra += ["dumpsound 303A", "dumpsound STAB"]
out = xs.run(sg, extra)
lines = out.splitlines()

# patterns' lines: each dumpline prints rate, transpose, steps
dl = re.findall(r'^rate (\S+) (\S+)\ntranspose \S+ (-?\d+)\nsteps \S+ "(.*)"$', out, re.M)
want = [(p, ent) for n in sorted(sg.patterns) for p, ent in sorted(sg.patterns[n].items())]
check(len(dl) == len(want), f"{len(want)} lines read back")
for (p, ent), (dp, rate, tr, chart) in zip(want, dl):
    check(dp == p and chart == ent.chart, f"{p}: chart back exactly")
    check(not ent.rate or rate == ent.rate, f"{p}: rate {ent.rate or '(not named)'}")
    check(ent.transpose is None or int(tr) == ent.transpose, f"{p}: transpose {ent.transpose}")

# sounds, by their screen names
snd = {}
for m in re.finditer(r"^sound (\S+) (\S+) (\S+)$", out, re.M):
    snd[(m[1], m[2].lower())] = m[3]
for part, nm, val, at in sg.sounds:
    check(snd.get((part, nm.lower()), "").lower() == val.lower(), f"{part} {nm} {val} read back (line {at})")

# tempo, rows, PC map
check("tempo 128.5" in lines, "tempo read back")
rows = [c for c, _ in sg.script if c.startswith("songrow")]
check([ln for ln in lines if ln.startswith("songrow")] == rows, "the song's rows read back exactly")
pcs = {int(m[1]): int(m[2]) for m in re.finditer(r"^pcmap (\d+) (\d+)$", out, re.M)}
check(all(pcs.get(k, 0) == v for k, v in sg.pcs.items()), "the PC map read back (0 = none)")

# the same through the simulator's expects (a second way to read the state)
exp = ["expect tempo 129", "expect songlen 3", "expect songbar1.0 1", "expect songbar2.0 2", "expect songbar2.2 1",
       "expect songbar2.6 32", "expect songbar3.6 26", "expect pcmap0 1", "expect pcmap1 2", "expect pcmap9 0"]
try:
    xs.run(sg, exp)
    check(True, "expects on tempo, rows, mutes and repeats, PC map")
except xs.SongError as e:
    check(False, f"expects: {e}")

# running songs leaves nothing behind in the temp directory
import glob
before = set(glob.glob(tempfile.gettempdir() + "/x0x_song_*"))
xs.run(sg)
check(set(glob.glob(tempfile.gettempdir() + "/x0x_song_*")) == before, "a run leaves no directory behind")

# a song with no 'song' block and no pc keeps the base's rows
only = xs.parse("pattern 3\n  line 303A C2 . C2 .\n", "only.x0s")
check(not any(c.startswith(("songlen", "songrow", "pcmap", "tempo")) for c, _ in only.script),
      "a song that names no rows, PCs or tempo emits nothing for them")

# --------------------------------------------------------------------------- refusals ---
refused("pattern 1\npattern 33\n", 2, "pattern N: '33' is not 1..32")
refused("pattern 0\n", 1, "pattern N")
refused("pattern 1\n  line 303A C2 H2 .\n", 2, "bad step 'H2'")
refused("pattern 1\n  line 303A C2 C9 .\n", 2, "note out of range C0..C8: 'C9'")
refused("pattern 1\n  line 303A - -\n", 2, "a tie")
refused("pattern 1\n  line 303A " + " ".join(["."] * 65) + "\n", 2, "more than 64")
refused("line 303A C2\n", 1, "belongs in a pattern")
refused("pattern 1\nline 303A C2\nline 303A D2\n", 3, "already")
refused("pattern 1\nline BASS C2\n", 2, "no part 'BASS'")
refused("pattern 1\nrate 303A 1/4\n", 2, "rate PART")
refused("pattern 1\ntranspose 303A 30\n", 2, "transpose")
refused("tempo 300\n", 1, "tempo BPM")
for bad_tempo in ("nan", "inf", "0x80", "1e2", "128.25", "19.9", "-120", "128.", ".5", "1280", ""):
    refused(f"tempo {bad_tempo}\n", 1, "tempo BPM")
refused("frobnicate 1\n", 1, "unknown keyword")
refused("song\nrow 1 1 1 1 1\n", 2, "six patterns")
refused("song\nrow 1 1 1 1 1 33\n", 2, "row pattern")
refused("row 1 1 1 1 1 1\n", 1, "belongs in the song")
refused("song\nrow 1 1 1 1 1 1 x9\n", 2, "repeats")
refused("song\nrow 1 1 1 1 1 1 mute GUITAR\n", 2, "no part 'GUITAR'")
refused("song\n" + "row 1 1 1 1 1 1\n" * 193, 194, "more than 192")
refused("pc 128 1\n", 1, "pc")
refused("pc 1 33\n", 1, "pc pattern")
refused("# c\n\nsound 303A Foo 1\n", 3, "no param 'Foo'", sim=True)
refused("sound 303A Cutoff 200\n", 1, "is not 0..127", sim=True)
refused("sound 303A Wave Tri\n", 1, "or a label", sim=True)
refused("sound STAB Shape Dorian\n", 1, "or a label", sim=True)

# the PAD's sound: its knobs by name, Rise by its label (in bars), and dumpsound's lines build it again
pad = xs.parse("sound PAD Rise 8\nsound PAD Drift 40\nsound PAD Noise 90\nsound PAD Shape Sus4\n", "pad.x0s")
out = xs.run(pad, ["dumpsound PAD"])
got = dict(re.findall(r"^sound PAD (\S+) (\S+)$", out, re.M))
check(len(got) == 20 and got.get("Engine") == "Chord" and got.get("Rise") == "8" and got.get("Drift") == "40" and got.get("Noise") == "90"
      and got.get("Shape") == "Sus4", f"PAD Rise 8, Drift 40 read back: Engine, 15 knobs and the mixer's 4 ({len(got)})")
back = xs.parse("".join(f"sound PAD {k} {v}\n" for k, v in got.items()), "back.x0s")
check(dict(re.findall(r"^sound PAD (\S+) (\S+)$", xs.run(back, ["dumpsound PAD"]), re.M)) == got,
      "dumpsound PAD round trips")
refused("sound PAD Rise 9\n", 1, "or a label", sim=True)
refused("sound PAD Rise 3\n", 1, "or a label", sim=True)      # (not the fourth label, 4 bars)
refused("sound STAB Rise 8\n", 1, "no param 'Rise'", sim=True)

# the SUB's sound: its knobs by name, and dumpsound's lines build it again
sub = xs.parse("sound SUB Reese 90\nsound SUB Glide 40\nsound SUB Drive 30\n", "sub.x0s")
out = xs.run(sub, ["dumpsound SUB"])
got = dict(re.findall(r"^sound SUB (\S+) (\S+)$", out, re.M))
check(len(got) == 16 and got.get("Reese") == "90" and got.get("Glide") == "40" and got.get("Drive") == "30",
      f"SUB Reese 90, Glide 40 read back: 12 knobs and the mixer's 4 ({len(got)})")
back = xs.parse("".join(f"sound SUB {k} {v}\n" for k, v in got.items()), "back.x0s")
check(dict(re.findall(r"^sound SUB (\S+) (\S+)$", xs.run(back, ["dumpsound SUB"]), re.M)) == got,
      "dumpsound SUB round trips")
refused("sound SUB Shape m7\n", 1, "no param 'Shape'", sim=True)

# ENGINE (the STAB's and the PAD's): applied before the part's other params wherever the file names it, printed first
fm = xs.parse("sound STAB Mod 3.14\nsound PAD Level 80\nsound STAB Engine Clang\nsound STAB Index 99\n", "fm.x0s")
check([c for c, _ in fm.script][0] == "sound STAB Engine Clang", "an Engine line is applied before its part's params")
out = xs.run(fm, ["dumpsound STAB"])
got = dict(re.findall(r"^sound STAB (\S+) (\S+)$", out, re.M))
check(next(iter(got)) == "Engine" and got["Engine"] == "Clang" and got["Mod"] == "3.14" and got["Index"] == "99"
      and got["Fine"] == "68" and "Cutoff" not in got and len(got) == 20,
      f"STAB on FM CLANG: Engine first, FM's 15 knobs and the mixer's 4 ({len(got)})")
back = xs.parse("".join(f"sound STAB {k} {v}\n" for k, v in got.items()), "back.x0s")
check(dict(re.findall(r"^sound STAB (\S+) (\S+)$", xs.run(back, ["dumpsound STAB"]), re.M)) == got,
      "dumpsound of an FM STAB round trips")
check(xs.song_text(fm).splitlines()[0] == "sound STAB Engine Clang", "the canonical song names Engine first")
refused("sound STAB Engine Bell\nsound STAB Mod 3\nsound STAB Engine Chord\n", 3, "STAB has an Engine line already")
refused("sound SUB Engine Bell\n", 1, "only the STAB and the PAD", sim=True)
refused("sound PAD Engine Organ\n", 1, "is not Chord", sim=True)
refused("sound STAB Engine Bell\nsound STAB Cutoff 9\n", 2, "no param 'Cutoff'", sim=True)

# the simulator refuses the same on its own (its message names its line)
for cmd, why in [("pattern 33", "pattern N"), ('steps 303A "C2 H2"', "bad step"), ('steps SUB "C9"', "range"),
                 ("sound 303A Foo 1", "no param"), ("songrow 3 1 1 1 1 1 1", "can only follow"),
                 ('steps 303A "C2', "quote"), ("rate STAB 1/4", "rate PART"), ("tempo 19", "tempo BPM"),
                 ("pcmap 128 1", "pcmap PC PAT"), ("transpose PAD 25", "transpose PART"),
                 ("tempo nan", "tempo BPM"), ("tempo 0x80", "tempo BPM"), ("tempo 1e2", "tempo BPM"),
                 ("tempo 128.25", "tempo BPM"), ("tempo inf", "tempo BPM"), ("tempo 275.1", "tempo BPM"),
                 ('steps 303A "C2"x', "text right after"), ('steps 303A "C9" extra', "steps PART"),
                 ("steps 303A", "steps PART")]:
    rc, out = sim_script(cmd + "\n")
    check(rc == 2 and re.search(r"^line 2: .*" + re.escape(why), out, re.M), f"simulator refuses '{cmd}' ({why})")

# ------------------------------------------------------------------ FX and master (#34) ---
refused("fx DECAY\n", 1, "fx NAME VALUE")
refused("tempo 120\nmaster\n", 2, "master NAME VALUE")
refused('fx "REVERB DECAY" 3\n', 1, "no quotes")
refused("# c\nfx FOO 1\n", 2, "fx: no param 'FOO'", sim=True)
refused("fx TONE 3\n", 1, "fx TONE: REVERB TONE or DELAY TONE?", sim=True)
refused("fx LOW CUT 3\n", 1, "REV LOW CUT or DLY LOW CUT?", sim=True)
refused("fx DRIVE 3\n", 1, "DRIVE is a master param", sim=True)
refused("master DECAY 3\n", 1, "REVERB DECAY is an fx param", sim=True)
refused("fx REVERB DECAY 128\n", 1, "'128' is not 0..127", sim=True)
refused("fx TIME 1/7\n", 1, "or a label: 1/32", sim=True)
refused("master LIMIT MAYBE\n", 1, "or a label: OFF ON", sim=True)
refused("fx TAPE ANALOG\n", 1, "is not 0..127 or DIGI", sim=True)
refused("master RATIO 10\n", 1, "is not 0..9", sim=True)

def dumpfx(sg):
    return [ln for ln in xs.run(sg, ["dumpfx"]).splitlines() if ln.startswith(("fx ", "mst "))]


# the end of only one name does, in any case; TAPE takes DIGI; the master's knobs by their screen names
short = xs.parse("fx decay 11\nfx TIME 1/4\nfx Feedback 12\nfx tape 90\nfx WIDTH 13\nmaster comp 0\n"
                 "master ratio 4:1\n", "short.x0s")
got = dumpfx(short)
check({"fx REVERB DECAY 11", "fx DELAY TIME 1/4", "fx DELAY FEEDBACK 12", "fx DELAY TAPE 90", "fx PING WIDTH 13",
       "mst COMP 0", "mst RATIO 4:1"} <= set(got), "short names: DECAY TIME FEEDBACK TAPE WIDTH, any case")
check("fx DELAY TAPE 0" in dumpfx(xs.parse("fx DELAY TAPE DIGI\n", "digi.x0s")), "TAPE DIGI is 0")
refused("fx RETURN 3\n", 1, "REV RETURN or DLY RETURN?", sim=True)

# every param from fxinfo at its max (a switch: its last label), read back; then dumpfx's lines give it again
info = xs._fxinfo(xs.Song(name="factory"))
names = [(g["section"], g["name"]) for g in info]
check(len(info) == 25 and names[0] == ("fx", "REVERB DECAY") and names[-1] == ("master", "VOLUME")
      and len({n for _, n in names}) == 25, f"fxinfo: 11 fx and 14 master params, in the table's order ({len(info)})")
top = "".join(f"{g['section']} {g['name']} {g['labels'][-1] if g['labels'] else g['max']}\n" for g in info)
got = dumpfx(xs.parse(top, "top.x0s"))
want = [f"{'fx' if g['section'] == 'fx' else 'mst'} {g['name']} {g['labels'][-1] if g['labels'] else g['max']}"
        for g in info]
check(got == want, "every fx and master name taken at its max and read back")
for g in xs._fxinfo(xs.parse(top, "top.x0s")):
    if g["value"] != g["max"]:
        check(False, f"{g['name']} at its max: {g['value']}")
back = "".join(("master" + ln[3:] if ln.startswith("mst ") else ln) + "\n" for ln in got)
check(dumpfx(xs.parse(back, "back.x0s")) == got, "dumpfx's lines build the same FX and master again")

# COMP sets THRESH RATIO MAKEUP as its knob does; a THRESH after it wins
comp = dict(ln.split(" ", 1)[1].rsplit(" ", 1) for ln in dumpfx(xs.parse("master COMP 100\n", "c.x0s")))
plain = dict(ln.split(" ", 1)[1].rsplit(" ", 1) for ln in dumpfx(xs.Song(name="factory")))
check(all(comp[n] != plain[n] for n in ("THRESH", "MAKEUP")), "COMP sets its hidden details (THRESH, MAKEUP)")
later = dict(ln.split(" ", 1)[1].rsplit(" ", 1) for ln in dumpfx(xs.parse("master COMP 100\nmaster THRESH 20\n", "c.x0s")))
check(later["THRESH"] == "20" and later["COMP"] == "100" and later["MAKEUP"] == comp["MAKEUP"],
      "a THRESH after COMP wins")

# the simulator refuses the same on its own; fxinfo prints a refused name and goes on
for cmd, why in [("fx TONE 3", "REVERB TONE or DELAY TONE?"), ("mst DECAY 1", "an fx param"), ("fx", "fx NAME VALUE"),
                 ("mst LIMIT 2", "is not 0..1"), ("fxinfo nope X", "fxinfo [fx|master NAME...]")]:
    rc, out = sim_script(cmd + "\n")
    check(rc == 2 and re.search(r"^line 2: .*" + re.escape(why), out, re.M), f"simulator refuses '{cmd}' ({why})")
rc, out = sim_script("fxinfo fx TONE\nfxinfo master thresh\n")
check(rc == 0 and out.startswith("?\tfx TONE: REVERB TONE or DELAY TONE?\nmaster\tTHRESH\t127\t-\t"),
      "fxinfo NAME: the refusal, then the param")

# any whitespace separates words (a form feed too), and tempo takes exactly what it says
rc, out = sim_script("tempo\f120.5\ndumpsong\ntempo 20\nexpect tempo 20\ntempo 275.0\nexpect tempo 275\n")
check(rc == 0 and "tempo 120.5" in out, "tempo, a form feed between words, and the two ends of the range")

sys.exit(1 if fails else 0)
