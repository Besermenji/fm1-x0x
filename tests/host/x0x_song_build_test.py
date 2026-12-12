#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/x0x_song.py's backups and edits, with made-up songs only:
 - tests/songs/roundtrip.x0s built into a .x0b and imported back is the same song;
 - madeup.x0s built, imported and built again gives the same six objects;
 - what a song does not name stays as its base has it (PC map, knob motion, song, sounds, lines);
 - refused edits leave the file as it was; a base of another format or a damaged one, an existing OUT and a project
   too big for the memory are refused;
 - line_write, sound_set and fx_set keep the file's comments and layout; show and the command line;
 - FX and master statements: build -> import, fx_set and fx_params, and renders with one-off FX settings.
Needs build/host/x0x_host (run after host-build)."""
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import x0x_backup as xb  # noqa: E402
import x0x_song as xs  # noqa: E402

SONGS = ROOT / "tests" / "songs"
fails = []


def check(ok, what):
    print(("  ok  " if ok else "  FAIL ") + what)
    if not ok:
        fails.append(what)


def refused(fn, want, what):
    """FN raises a SongError with WANT in it."""
    try:
        fn()
        check(False, f"{what}: refused")
    except xs.SongError as e:
        check(want in str(e), f"{what}: refused: {str(e).splitlines()[0]}")


def song_of(path):
    return xs.parse(Path(path).read_text("utf-8"), Path(path).name)


def canon(text):
    return xs.song_text(xs.parse(text))


def objects(path):
    return xb.parse(Path(path).read_bytes())[1]


def simulate(d, script):
    """A script of the test's own, its files in D. (exit code, stdout)"""
    (d / "t.x0x").write_text("wait 300\n" + script, "utf-8")
    p = subprocess.run([str(xs.HOST), str(d / "t.x0x"), str(d)], capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout


def tests(d):
    # ---------------------------------------------------------------- the round trip ---
    rt = song_of(SONGS / "roundtrip.x0s")
    check({"303A", "STAB"} <= set(rt.patterns[1]), "roundtrip.x0s has a 303 line and a STAB line")
    xs.build(rt, d / "rt.x0b")
    flags, objs = xb.parse((d / "rt.x0b").read_bytes())
    check(flags == 0 and xb.unusable(objs) is None and xb.data_formats(objs) == [xs.data_format()],
          "it builds a backup of this build's data format, with nothing left unsaved")
    text = xs.import_(d / "rt.x0b")
    check(canon(text) == xs.song_text(rt), "importing the .x0b gives the same song back")
    check("swing" in text and "factory" in text and "build it on rt.x0b" in text,
          "an import says its base, what to build it on and what a song does not carry")
    check("base" in xs.build(rt, d / "nobase.x0b") and "base)" not in xs.build(rt, d / "onbase.x0b", d / "rt.x0b"),
          "a build with no base says what a restore of it replaces")
    flags, objs = xb.parse((d / "rt.x0b").read_bytes())
    (d / "playing.x0b").write_bytes(xb.build(objs, 1))
    check("had not saved" in xs.import_(d / "playing.x0b")
          and "had not saved" in xs.build(rt, d / "onplaying.x0b", d / "playing.x0b"),
          "a backup taken with changes unsaved is said so")
    for name in ("notes.txt", "empty.py"):
        (d / name).write_text("# mine\n", "utf-8")
        refused(lambda: xs.line_write(d / name, 1, "303A", "C2"), ".x0s", f"line_write into {name}")
        refused(lambda: xs.sound_set(d / name, "303A", "Cutoff", 5), ".x0s", f"sound_set into {name}")
        check((d / name).read_text("utf-8") == "# mine\n", f"{name} is unchanged")
    xs.build(rt, d / "rt2.x0b")
    check((d / "rt.x0b").read_bytes() == (d / "rt2.x0b").read_bytes(), "the same song builds the same bytes")

    # a built line lengthened on the panel: the hidden steps hold a real note, not note 0 (C-1: it plays, and with NOTES
    # OUT it is never released; an import refuses it)
    for chart in ("C2" + " ." * 15, ". " * 16):
        xs.build(xs.parse(f"pattern 1\n line 303A {chart}\n"), d / "short.x0b", overwrite=True)
        rc, out = simulate(d, "restore short.x0b\nexpect restore_rc 0\ntap SEQ\nwait 100\nspin K1 16\nwait 100\n"
                              "tap OCT+\nwait 100\ntapkey w0\nwait 100\ntap SAVE\nwait 100\ndumpline 303A\n"
                              "backup long.x0b\n")
        check(rc == 0 and "C-1" not in out, f"a step past the end of '{chart[:7]}...' is not note 0")
        try:
            xs.import_(d / "long.x0b")
            check(True, "and the lengthened line imports")
        except xs.SongError as e:
            check(False, f"and the lengthened line imports: {e}")

    # madeup.x0s names some factory values: the import is shorter, the project the same
    made = song_of(SONGS / "madeup.x0s")
    xs.build(made, d / "m1.x0b")
    again = xs.parse(xs.import_(d / "m1.x0b"), "again.x0s")
    xs.build(again, d / "m2.x0b")
    check(len(again.sounds) < len(made.sounds) and 9 not in again.pcs, "an import leaves out what is the base's")
    check(objects(d / "m1.x0b") == objects(d / "m2.x0b"), "madeup.x0s: build, import, build: the same six objects")

    # an FM part: its Engine and every knob, so that a start's value never stands in for one the song left out
    fm = xs.parse("sound STAB Engine Bell\nsound STAB Decay 55\nsound STAB Sustn 0\nsound PAD Engine Screech\n", "fm")
    xs.build(fm, d / "fm1.x0b")
    text = xs.import_(d / "fm1.x0b")
    check("sound STAB Engine Bell" in text and "sound STAB Decay 55" in text and "sound STAB Sustn 0" in text
          and "sound STAB LEVEL" not in text, "an FM part imports with its Engine and all its knobs")
    xs.build(xs.parse(text, "fm2"), d / "fm2.x0b")
    check(objects(d / "fm1.x0b") == objects(d / "fm2.x0b"), "FM: build, import, build: the same six objects")
    path = d / "fmset.x0s"
    path.write_text("sound STAB Mod 2\n", "utf-8")
    refused(lambda: xs.sound_set(path, "STAB", "Cutoff", 5) if xs.sound_set(path, "STAB", "Engine", "Bell") else None,
            "no param 'Cutoff'", "sound_set of a chord knob on an FM part")
    check(path.read_text("utf-8").splitlines() == ["sound STAB Engine Bell", "sound STAB Mod 2"],
          "sound_set puts Engine before the part's params")

    # ------------------------------------------------------------------ FX and master (#34) ---
    # build -> import gives the same FX and master: COMP brings THRESH RATIO MAKEUP, a THRESH after it stays its own
    fxs = xs.parse("sound 303A Cutoff 30\nfx DECAY 12\nfx DELAY TIME 1/4\nfx TAPE DIGI\nfx PING WIDTH 90\n"
                   "master COMP 100\nmaster THRESH 20\nmaster LIMIT OFF\nmaster DIST SAT\n", "fxs.x0s")
    check("8 fx/master params" in xs.names(fxs), f"names counts the fx and master lines: {xs.names(fxs)}")
    xs.build(fxs, d / "fx1.x0b")
    text = xs.import_(d / "fx1.x0b")
    got = [ln for ln in text.splitlines() if ln.startswith(("fx ", "master "))]
    check(got == ["fx REVERB DECAY 12", "fx DELAY TIME 1/4", "fx DELAY TAPE 0", "fx PING WIDTH 90", "master COMP 100",
                  "master THRESH 20", "master RATIO " + xs.dump(d / "fx1.x0b").fx[("master", "RATIO")],
                  "master MAKEUP " + xs.dump(d / "fx1.x0b").fx[("master", "MAKEUP")], "master LIMIT OFF",
                  "master DIST SAT"], f"the import names the FX and master that differ, COMP with its details: {got}")
    check("FX" not in text.split("does not carry:")[1].splitlines()[0], "an import no longer says it drops FX")
    check(text.index("sound 303A Cutoff 30") < text.index("fx REVERB DECAY 12"), "fx and master lines follow the sounds")
    xs.build(xs.parse(text, "fx2"), d / "fx2.x0b")
    check(objects(d / "fx1.x0b") == objects(d / "fx2.x0b") and xs.dump(d / "fx1.x0b").fx == xs.dump(d / "fx2.x0b").fx,
          "FX and master: build, import, build: the same six objects")
    on_base = xs.import_(d / "fx1.x0b", d / "fx1.x0b")
    check(not any(ln.startswith(("fx ", "master ")) for ln in on_base.splitlines()), "on itself, an import names no FX")

    # fx_set: a short name written whole, then replaced in place (its comment kept); refusals leave the bytes as they were
    path = d / "fxset.x0s"
    path.write_text("# my song\ntempo 120\nsound 303A Cutoff 40\n\npattern 1\n  line 303A C2 . C2 .\n", "utf-8")
    check("added" in xs.fx_set(path, "fx", "decay", 30), "fx_set adds")
    xs.fx_set(path, "master", "RATIO", "4:1")
    check(path.read_text("utf-8").splitlines()[3:5] == ["fx REVERB DECAY 30", "master RATIO 4:1"],
          "fx_set writes the whole name, after the sounds")
    path.write_text(path.read_text("utf-8").replace("fx REVERB DECAY 30", "  FX Decay 30   # dark"), "utf-8")
    check("replaced" in xs.fx_set(path, "FX", "REVERB DECAY", 99), "fx_set replaces")
    check(path.read_text("utf-8").splitlines()[3] == "  FX REVERB DECAY 99   # dark",
          "the line it replaced keeps its indent and comment, the short name made whole")
    was = path.read_bytes()
    for args, want in [(("fx", "TONE", 3), "REVERB TONE or DELAY TONE?"), (("fx", "DECAY", 128), "is not 0..127"),
                       (("master", "DECAY", 3), "an fx param"), (("fx", "TIME", "1/7"), "or a label"),
                       (("mix", "DECAY", 3), "fx or master"), (("fx", "DECAY", "1 2"), "the value"),
                       (("fx", 'DE"CAY', 1), "the name")]:
        refused(lambda: xs.fx_set(path, *args), want, f"fx_set {args}")
    check(path.read_bytes() == was, "a refused fx_set leaves the file byte for byte as it was")
    refused(lambda: xs.fx_set(d / "notes.txt", "fx", "DECAY", 5), ".x0s", "fx_set into notes.txt")

    # COMP sets THRESH RATIO MAKEUP: fx_set keeps the line it writes where it applies
    def fx_of(text, k):
        return xs.dump(None, xs.parse(text, "comp.x0s")).fx[("master", k)]
    comp = d / "comp.x0s"
    for end in ("\n", ""):
        comp.write_text("master THRESH 20   # mine\nmaster COMP 100" + end, "utf-8")
        msg = xs.fx_set(comp, "master", "THRESH", 5)
        text = comp.read_text("utf-8")
        check("moved below master COMP" in msg and text == "master COMP 100\nmaster THRESH 5   # mine" + end
              and fx_of(text, "THRESH") == "5", f"a THRESH above the COMP moves below it, comment and all: {text!r}")
    comp.write_text("master THRESH 20\nmaster MAKEUP 10\n", "utf-8")
    msg = xs.fx_set(comp, "master", "COMP", 60)
    text = comp.read_text("utf-8")
    check("above the song's THRESH and MAKEUP" in msg and text.splitlines()[0] == "master COMP 60"
          and fx_of(text, "THRESH") == "20" and fx_of(text, "MAKEUP") == "10",
          f"a new COMP goes above the song's THRESH and MAKEUP, so they still apply: {msg}")
    check(xs.song_text(xs.parse("master THRESH 5\nmaster COMP 50\nmaster THRESH 10\n")).splitlines()
          == ["master COMP 50", "master THRESH 10"], "song_text puts a param said twice where its last line is")

    # fx_params: every param, of a song, a backup and the factory's
    listing = xs.fx_params(path)
    check(len(listing.splitlines()) == 26 and "REVERB DECAY" in listing and "VOLUME" in listing
          and " 99 " in listing.splitlines()[1] and "4:1" in listing, "fx_params lists the 25 with the song's values")
    check("DIST" in xs.fx_params(d / "fx1.x0b") and "SAT" in xs.fx_params(d / "fx1.x0b"), "fx_params of a backup")
    check(" 73 " in xs.fx_params().splitlines()[1], "fx_params of the factory project")

    # renders: the reverb's DECAY is heard; one-off settings are heard and leave the song file alone
    rv = d / "rv.x0s"
    rv.write_bytes(Path(SONGS / "roundtrip.x0s").read_bytes())
    wavs = {}
    for v in (0, 127):
        xs.fx_set(rv, "fx", "REVERB DECAY", v)
        wavs[v] = xs.render(rv, d / f"rv{v}", patterns=[1], bars=1)[0].read_bytes()
    check(wavs[0] != wavs[127], "a render with REVERB DECAY 0 differs from one at 127")
    was = rv.read_bytes()
    wav, notes = xs.render(rv, d / "over", patterns=[1], bars=1, fx={"DECAY": 0}, master={"VOLUME": 20})
    check(wav.read_bytes() != wavs[127] and rv.read_bytes() == was, "an override render differs; the file is unchanged")
    check(any("fx DECAY 0" in n and "master VOLUME 20" in n for n in notes), f"the render says what it set: {notes}")
    refused(lambda: xs.render(rv, d / "early", patterns=[1], bars=1, fx={"TONE": 3}), "REVERB TONE or DELAY TONE?",
            "an override with a name of two")
    check(not (d / "early").exists(), "a refused override is refused before the render starts")
    refused(lambda: xs.render(rv, d / "over", patterns=[1], bars=1, master={"VOLUME": "1\nwav x"}), "the value",
            "an override that would be two commands")
    check(rv.read_bytes() == was, "and refused, the file is unchanged too")

    # the shown pattern is not part of a project: a song ending on another pattern builds the same file
    xs.build(xs.parse(Path(SONGS / "roundtrip.x0s").read_text("utf-8") + "\npattern 30\n"), d / "rt30.x0b")
    check((d / "rt30.x0b").read_bytes() == (d / "rt.x0b").read_bytes(), "the pattern a song ends on is not saved")

    # a song that changes nothing still builds a whole project, not an empty one
    xs.build(xs.parse("# nothing\n"), d / "none.x0b")
    check(all(data for _, data in objects(d / "none.x0b")), "an empty song builds the factory project, all six objects")
    check(canon(xs.import_(d / "none.x0b")) == "\n", "and imports as an empty song")

    # ------------------------------------------------------ what a song does not name ---
    rc, out = simulate(d, "pattern 5\nsteps 303B \"E2 . G2^ -\"\nrate 303B 1/32\nlane 0 0 0 3 99\n"
                          "lanefill 0 1 1 20 90\nsound 303B Cutoff 11\nsound SUB PAN 5\ntempo 99\n"
                          "songrow 1 5 5 5 5 5 5\nsongrow 2 6 5 5 5 5 5 x3 mute PAD\npcmap 7 3\n"
                          "tap SAVE\nexpect dirty 0\nbackup base.x0b\n")
    check(rc == 0, "a base made in the simulator: a line, a rate, motion, sounds, a song, a PC")
    base = d / "base.x0b"
    kept = ["pattern 5", "expect lanes 2", "expect laneval0.0.0.3 99", "expect laneval0.0.0.4 255",
            "expect laneval0.1.1.0 20", "expect laneval0.1.1.63 90", "expect pcmap7 3", "expect tempo 99"]
    before = xs.dump(base)
    for what, text, rows in [
            ("a song with rows", "sound 303A Cutoff 5\npattern 9\n line 303A C2 . C3 .\nsong\n row 9 1 1 1 1 1\n"
                                 "pc 8 9\n", 1),
            ("a song with no song block", "pattern 9\n line 303A C2 . C3 .\n", 2)]:
        sg = xs.parse(text, "over.x0s")
        out_file = d / f"over{rows}.x0b"
        xs.build(sg, out_file, base)
        rc, out = simulate(d, f"restore {out_file.name}\nexpect restore_rc 0\nexpect songlen {rows}\n"
                              + "\n".join(kept) + "\n")
        check(rc == 0, f"{what}: motion, PC map and tempo as the base's, {rows} rows" + ("" if rc == 0 else "\n" + out))
        after = xs.dump(out_file)
        check(after.lines[5] == before.lines[5] and after.sounds["303B"] == before.sounds["303B"]
              and after.sounds["SUB"] == before.sounds["SUB"], f"{what}: the line, rate and sounds it does not name")
        check(canon(xs.import_(out_file, base)) == xs.song_text(sg), f"{what}: imported on the base, it is that song")
    check(xs.dump(d / "over2.x0b").rows == before.rows, "no song block: the base's rows, exactly")
    xs.build(xs.parse("song\npc 7 -\n"), d / "empty_song.x0b", base)
    check(canon(xs.import_(d / "empty_song.x0b", base)) == canon("song\npc 7 -\n"),
          "an emptied song and a cleared PC come back as such")

    # ----------------------------------------------------------------------- refusals ---
    song = d / "edit.x0s"
    song.write_bytes((SONGS / "roundtrip.x0s").read_bytes())
    was = song.read_bytes()
    for args, want in [((1, "303A", "C2 H2 ."), "bad step 'H2'"), ((1, "303A", "C2 C9"), "out of range"),
                       ((33, "303A", "C2"), "is not 1..32"), ((1, "303A", " ".join(["."] * 65)), "more than 64"),
                       ((1, "303A", "- -"), "a tie"), ((1, "BASS", "C2"), "no part"),
                       ((1, "303A", "C2", "1/4"), "rate PART"), ((1, "303A", "C2", None, 25), "transpose")]:
        refused(lambda: xs.line_write(song, *args), want, f"line_write {want}")
        check(song.read_bytes() == was, f"  the file is as it was ({want})")
    for args, want in [(("303A", "Foo", 1), "no param 'Foo'"), (("303A", "Cutoff", 200), "is not 0..127"),
                       (("SUB", "Shape", 1), "no param 'Shape'"), (("303A", "Cutoff", "1\ntempo 90"), "one word"),
                       (("303A", "Cut off", 1), "one word")]:
        refused(lambda: xs.sound_set(song, *args), want, f"sound_set {want}")
        check(song.read_bytes() == was, f"  the file is as it was ({want})")
    refused(lambda: xs.line_write(d / "never.x0s", 1, "303A", "H2"), "bad step", "line_write to a new file")
    refused(lambda: xs.sound_set(d / "never.x0s", "303A", "Foo", 1), "no param", "sound_set to a new file")
    check(not (d / "never.x0s").exists() and not list(d.glob(".*.tmp")), "a refused edit makes no file")

    # bases: refused before the simulator runs
    good = objects(d / "rt.x0b")
    old = [(o, data if o == 0 else struct.pack("<I", 1) + data[4:]) for o, data in good]
    (d / "format1.x0b").write_bytes(xb.build(old))
    broken = bytearray((d / "rt.x0b").read_bytes())
    broken[len(broken) // 2] ^= 1
    (d / "broken.x0b").write_bytes(bytes(broken))
    (d / "bare.x0b").write_bytes(xb.build([(o, b"") for o, _ in good]))
    real = xs.run

    def never(*a, **k):
        raise AssertionError("the simulator ran")

    xs.run = never
    try:
        for name, want in [("format1.x0b", "data format 1"), ("broken.x0b", "damaged"), ("bare.x0b", "no sounds"),
                           ("nothere.x0b", "No such file")]:
            refused(lambda: xs.build(rt, d / "no.x0b", d / name), want, f"build on {name}")
            refused(lambda: xs.import_(d / name), want, f"import of {name}")
            refused(lambda: xs.import_(d / "rt.x0b", d / name), want, f"import on {name}")
        mine = (d / "m1.x0b").read_bytes()
        refused(lambda: xs.build(rt, d / "m1.x0b"), "exists already", "build over a file")
        refused(lambda: xs.build(rt, d / "no.syx"), "end in .x0b", "build to another suffix")
        refused(lambda: xs.build(rt, d / "nowhere" / "no.x0b"), "no such directory", "build into no directory")
        refused(lambda: xs.import_file(d / "rt.x0b", d / "edit.x0s"), "exists already", "import over a song")
        refused(lambda: xs.import_file(d / "rt.x0b", d / "m1.x0b", overwrite=True), "end in .x0s",
                "import over a backup")
        check((d / "m1.x0b").read_bytes() == mine and song.read_bytes() == was and not (d / "no.x0b").exists(),
              "nothing was written")
    finally:
        xs.run = real
    xs.build(rt, d / "m1.x0b", overwrite=True)
    check((d / "m1.x0b").read_bytes() == (d / "rt.x0b").read_bytes(), "overwrite replaces it")

    # too much for the FM-1's memory: the simulator's backup would hold no patterns at all
    rnd = random.Random(22)
    big = "".join(f"pattern {n}\n" + "".join(
        f"line {p} " + " ".join(f"{rnd.choice(xs.NOTE_NAMES)}{rnd.randint(1, 6)}{rnd.choice(['', '^', '~', '^~'])}"
                                for _ in range(64)) + "\n" for p in xs.PARTS) for n in range(1, 33))
    refused(lambda: xs.build(xs.parse(big, "big.x0s"), d / "big.x0b"), "MEMORY FULL", "a project too big")
    check(not (d / "big.x0b").exists(), "  and no file")

    # a line from the panel that a song cannot say (a note below C0): the import says which, show still shows it
    rc, out = simulate(d, "hold 0 5 5 5 5\ntap SAVE\nbackup low.x0b\n")
    refused(lambda: xs.import_(d / "low.x0b"), "pattern 1 303A", "import of a note below C0")
    check("F-1" in xs.show(d / "low.x0b", 1), "show of it")

    # paths with spaces (the simulator's own restore and backup take one word)
    spaced = d / "a dir with spaces"
    spaced.mkdir()
    xs.build(rt, spaced / "my song.x0b")
    xs.build(rt, spaced / "on base.x0b", spaced / "my song.x0b")
    check((spaced / "on base.x0b").exists() and canon(xs.import_(spaced / "on base.x0b")) == xs.song_text(rt),
          "paths with spaces")

    # ----------------------------------------------------------------------- text edits ---
    start = ("# my song\n\ntempo 120   # slow\nsound 303A cutoff 10  # dark\n\npattern 1\n"
             "  line 303A   C2 . C2 .   # the riff\n\n# the break\npattern 5\n    line STAB C3\n\n"
             "song\n  row 1 1 1 1 1 1\n")
    song.write_text(start, "utf-8")
    xs.line_write(song, 1, "303a", "D2|D2 - . D3")
    want = start.replace("line 303A   C2 . C2 .   # the riff", "line 303A   D2 D2 - . | D3   # the riff")
    check(song.read_text("utf-8") == want, "line_write replaces a line in place: spacing and comment kept")
    xs.line_write(song, 1, "303A", "D2", rate="1/32", transpose=-3)
    want = want.replace("D2 D2 - . | D3   # the riff\n", "D2   # the riff\n  rate 303A 1/32\n  transpose 303A -3\n")
    check(song.read_text("utf-8") == want, "rate and transpose added after the block's last statement")
    xs.line_write(song, 1, "303A", "D2", transpose=4)
    want = want.replace("transpose 303A -3", "transpose 303A 4")
    check(song.read_text("utf-8") == want, "transpose replaced")
    xs.line_write(song, 5, "303B", "A1")
    want = want.replace("    line STAB C3\n", "    line STAB C3\n    line 303B  A1\n")
    check(song.read_text("utf-8") == want, "a line added to a block takes its indent")
    xs.line_write(song, 3, "STAB", "E3", rate="1/8T")
    want = want.replace("# the break\n", "pattern 3\n  line STAB  E3\n  rate STAB 1/8T\n\n# the break\n")
    check(song.read_text("utf-8") == want, "a new pattern goes before the higher one and its comment")
    xs.line_write(song, 9, "PAD", "F3")
    want = want.replace("\nsong\n", "\npattern 9\n  line PAD  F3\n\nsong\n")
    check(song.read_text("utf-8") == want, "the highest goes before the song")
    xs.sound_set(song, "303a", "CUTOFF", 99)
    want = want.replace("sound 303A cutoff 10  # dark", "sound 303A cutoff 99  # dark")
    check(song.read_text("utf-8") == want, "sound_set replaces, the name in any case")
    xs.sound_set(song, "STAB", "Shape", "5th")
    want = want.replace("# dark\n", "# dark\nsound STAB Shape 5th\n")
    check(song.read_text("utf-8") == want, "a new sound goes after the last one")
    sg = song_of(song)
    xs.run(sg)
    check(set(sg.patterns) == {1, 3, 5, 9} and sg.patterns[9]["PAD"].chart == "F3", "the edited song applies")

    for before_, edit, after in [
            ("# head\ntempo 90\n", lambda f: xs.sound_set(f, "SUB", "PAN", 1), "# head\ntempo 90\nsound SUB PAN 1\n"),
            ("# head\n\npattern 1\n", lambda f: xs.sound_set(f, "SUB", "PAN", 1),
             "# head\nsound SUB PAN 1\n\npattern 1\n"),
            ("# head\npattern 5\n", lambda f: xs.line_write(f, 2, "303A", "C2"),
             "# head\n\npattern 2\n  line 303A  C2\n\npattern 5\n"),
            ("pattern 1\n line 303A C2", lambda f: xs.line_write(f, 2, "303A", "C2"),
             "pattern 1\n line 303A C2\n\npattern 2\n  line 303A  C2\n"),
            ("pattern 1\r\n line 303A C2\r\n", lambda f: xs.line_write(f, 1, "303B", "C3"),
             "pattern 1\r\n line 303A C2\r\n line 303B  C3\r\n"),
            # a pc inside a block: a new block before it would take the line after it along
            ("pattern 1\npc 0 1\n line 303A C2\n", lambda f: xs.line_write(f, 2, "303A", "D2"),
             "pattern 1\npc 0 1\n line 303A C2\n\npattern 2\n  line 303A  D2\n"),
            ("pc 0 1\n", lambda f: xs.line_write(f, 2, "303A", "D2"), "pattern 2\n  line 303A  D2\n\npc 0 1\n"),
            (None, lambda f: xs.line_write(f, 4, "303A", "C2"), "pattern 4\n  line 303A  C2\n"),
            (None, lambda f: xs.sound_set(f, "303A", "Wave", "Sqr"), "sound 303A Wave Sqr\n")]:
        f = d / "case.x0s"
        f.unlink(missing_ok=True)
        if before_ is not None:
            f.write_bytes(before_.encode("utf-8"))
        edit(f)
        got = f.read_bytes().decode("utf-8")
        check(got == after, f"edit of {before_!r}" + ("" if got == after else f": got {got!r}"))
        xs.run(song_of(f))

    # --------------------------------------------------------------- show, the command line ---
    view = xs.show(SONGS / "roundtrip.x0s", 1)
    rows = view.splitlines()
    check([r.split()[0] for r in rows[1:]] == list(xs.PARTS), "show of a pattern: all five parts")
    bars = [[i for i, c in enumerate(r.split("(")[0]) if c == "|"] for r in rows[1:]]
    check(len(bars[0]) == 3 and all(b == bars[0] for b in bars), "  the bar marks line up")
    check("(rate 1/32, transpose +3)" in rows[3] and "(" not in rows[1], "  a rate or transpose that is not 1/16, 0")
    whole = xs.show(d / "rt.x0b")
    check(canon(whole.split("\npattern 1\n  303A")[0]) == xs.song_text(rt) and "\npattern 7\n  303A  A1" in whole,
          "show of a backup: the song, then the lines it names as grids")
    mine = xs.show(SONGS / "roundtrip.x0s")
    check(canon(mine.split("\npattern 1\n  303A")[0]) == xs.song_text(rt) and "\npattern 7\n  303A  A1" in mine
          and "roundtrip.x0s on the factory project" in mine and "build it on" not in mine and "newer backup" not in mine
          and "a song does not carry" in mine, "show of a song file: its own header, not the backup's advice (#46)")
    check("build it on rt.x0b" in whole, "show of a backup keeps that advice")

    def cli(*args):
        return subprocess.run([sys.executable, str(ROOT / "tools" / "x0x_song.py"), *map(str, args)],
                              capture_output=True, text=True, timeout=300)

    p = cli("build", SONGS / "roundtrip.x0s", d / "cli.x0b")
    check(p.returncode == 0 and (d / "cli.x0b").read_bytes() == (d / "rt.x0b").read_bytes(), "x0x_song.py build")
    p = cli("build", SONGS / "roundtrip.x0s", d / "cli.x0b")
    check(p.returncode == 1 and "exists already" in p.stderr, "  not over a file")
    p = cli("build", SONGS / "madeup.x0s", d / "cli.x0b", "--overwrite", "--base", d / "base.x0b")
    check(p.returncode == 0, "  --base, --overwrite")
    p = cli("import", d / "cli.x0b", d / "cli.x0s", "--base", d / "base.x0b")
    check(p.returncode == 0 and song_of(d / "cli.x0s").tempo == 128.5, "x0x_song.py import")
    p = cli("show", d / "cli.x0s", "--pattern", "2", "--base", d / "base.x0b")
    check(p.returncode == 0 and p.stdout.startswith("pattern 2\n  303A  A1"), "x0x_song.py show")
    p = cli("show", d / "cli.x0s", "--pattern", "40")
    check(p.returncode == 1 and "is not 1..32" in p.stderr, "  a pattern that is not one")


with tempfile.TemporaryDirectory(prefix="x0x_song_build_t_") as tmp:
    tests(Path(tmp))
sys.exit(1 if fails else 0)
