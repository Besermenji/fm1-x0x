#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/x0x_mcp.py over its stdio: the handshake, a tool list, an unknown tool, bad arguments, a scenario run
(its screenshot comes back as a PNG), a render compared with itself and with a copy changed by one sample, the
song tools on a copy of a made-up song, renders of made-up songs, TB-3PO lines, and listen with a stand-in for the
player (nothing is heard), and the fm1_* tools on a simulated FM-1 (tests/host/fake_fm1.py stands in for the
Python with mido: nothing touches USB)."""
import base64
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import fm1_play                                  # noqa: E402
import x0x_backup                                # noqa: E402
import x0x_mcp                                   # noqa: E402  (the pieces that can be checked without a process)
import x0x_song                                  # noqa: E402
fails = []


def check(ok, what):
    print(("  ok  " if ok else "  FAIL ") + what)
    if not ok:
        fails.append(what)


# listen's player in these tests: it notes its process and the file, then waits to be stopped
stand = Path(tempfile.mkdtemp(prefix="x0x_mcp_player"))
player, played = stand / "player.sh", stand / "played.txt"
player.write_text(f'#!/bin/sh\necho "$$ $1" >> "{played}"\nexec sleep 60\n')
player.chmod(0o755)

p = subprocess.Popen([sys.executable, str(ROOT / "tools" / "x0x_mcp.py")], cwd=ROOT, stdin=subprocess.PIPE,
                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                     env=dict(os.environ, X0X_PLAYER=str(player)))
nid = 0


def send(method, params=None, notify=False):
    global nid
    m = {"jsonrpc": "2.0", "method": method}
    if params is not None:
        m["params"] = params
    if not notify:
        nid += 1
        m["id"] = nid
    p.stdin.write(json.dumps(m) + "\n")
    p.stdin.flush()
    return None if notify else json.loads(p.stdout.readline())


def call(name, args):
    return send("tools/call", {"name": name, "arguments": args})


def alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False


def players():
    """The (pid, file) of each player started."""
    deadline = time.time() + 5
    while not played.exists() and time.time() < deadline:
        time.sleep(0.02)
    return [(int(a), b) for a, b in (ln.split(" ", 1) for ln in played.read_text().splitlines())]


def loudest(path, a, b):
    """The loudest sample from A to B seconds."""
    with wave.open(str(path), "rb") as w:
        w.setpos(int(a * w.getframerate()))
        raw = w.readframes(int((b - a) * w.getframerate()))
    return max(abs(int.from_bytes(raw[i:i + 2], "little", signed=True)) for i in range(0, len(raw), 2))


try:
    r = send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {}, "clientInfo": {"name": "t"}})
    check(r["result"]["protocolVersion"] == "2025-03-26" and r["result"]["serverInfo"]["name"] == "x0x",
          "initialize echoes the client's protocol version")
    send("notifications/initialized", notify=True)
    r = send("ping")
    check(r["id"] == nid and r["result"] == {}, "ping answers the one after a notification (it got no reply)")

    r = send("tools/list")
    tools = {t["name"]: t for t in r["result"]["tools"]}
    want = {"build_host", "build_firmware", "run_tests", "list_scenarios", "run_script", "compare_render",
            "song_build", "song_import", "song_show", "line_write", "sound_set", "fx_set", "fx_params", "render",
            "listen", "listen_stop", "line_generate", "fm1_identify", "fm1_backup", "fm1_restore", "fm1_audition",
            "fm1_pattern", "fm1_cc", "fm1_panic", "list_packages", "fm1_flash"}
    check(set(tools) == want and all("inputSchema" in t for t in tools.values()), "tools/list has the twenty-six tools")

    r = send("nonsense")
    check(r.get("error", {}).get("code") == -32601, "an unknown method is -32601")
    r = call("no_such_tool", {})
    check(r.get("error", {}).get("code") == -32602, "an unknown tool is -32602")
    r = call("run_script", {})
    check(r.get("error", {}).get("code") == -32602, "run_script with no source is -32602")
    r = call("run_script", {"scenario": "stabpart", "script": "wait 1"})
    check(r.get("error", {}).get("code") == -32602, "run_script with two sources is -32602")
    r = call("run_script", {"scenario": "../etc"})
    check(r.get("error", {}).get("code") == -32602, "a scenario name cannot be a path")

    # the runner's lines, not the tail of a failing test's log echoed under its FAIL
    runner = ("  ok   fastmath\n  FAIL mcp (see build/host/mcp.log)\n       ok  initialize works\n"
              "       FAIL compare_render names it\n  skip update-loader (needs AC79_SDK)\n  ok   scenario-tour\n")
    check(x0x_mcp.parse_runner(runner) == (2, 1, 1, ["mcp"]), "run_tests counts only the runner's own lines")

    # an only that matches nothing: the runner builds the simulator and says so; that is an error, not "1 ok".
    # (A stub for the runner: this test is itself run by the runner, which it must not start again.)
    real_run = x0x_mcp.run
    x0x_mcp.run = lambda cmd, timeout, env=None: (1, "  ok   host-build\nno test matches X0X_TESTS=zz*\nTESTS FAILED\n")
    try:
        x0x_mcp.t_run_tests({"only": "zz*"})
        check(False, "run_tests with an only that matches nothing is an error")
    except x0x_mcp.ToolError as ex:
        check("no test matches" in str(ex) and "tests: 0 ok" in str(ex), "run_tests with an only that matches nothing is an error")
    x0x_mcp.run = lambda cmd, timeout, env=None: (0, "  ok   host-build\n  ok   scenario-tour\n  skip update-loader (x)\n")
    msg = x0x_mcp.t_run_tests({"only": "scenario-t*"})[0]["text"]
    check(msg.startswith("tests: 1 ok, 0 failed, 1 skipped"), "a filtered run does not count the host build it made")
    msg = x0x_mcp.t_run_tests({"only": "host-b*"})[0]["text"]
    check(msg.startswith("tests: 2 ok"), "...unless the filter names it")
    x0x_mcp.run = real_run

    # the simulator is rebuilt when a source (or a generator) is newer than it: on a copy of a tree, not this one
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        for d in ("host", "firmware/src", "web/words", "tools", "build/host"):
            (t / d).mkdir(parents=True)
        (t / "host" / "x0x_host.c").write_text("x")
        (t / "tools" / "gen_dsp_tables.py").write_text("x")
        binary = t / "build" / "host" / "x0x_host"
        real_root, real_host = x0x_mcp.ROOT, x0x_mcp.HOST
        x0x_mcp.ROOT, x0x_mcp.HOST = t, binary
        try:
            check(x0x_mcp.host_stale(), "no simulator: stale")
            binary.write_text("b")
            now = time.time()
            os.utime(t / "host" / "x0x_host.c", (now - 10, now - 10))
            os.utime(t / "tools" / "gen_dsp_tables.py", (now - 10, now - 10))
            os.utime(binary, (now, now))
            check(not x0x_mcp.host_stale(), "a simulator newer than its sources is not stale")
            os.utime(t / "host" / "x0x_host.c", (now + 5, now + 5))
            check(x0x_mcp.host_stale(), "a source newer than the simulator: stale")
            os.utime(t / "host" / "x0x_host.c", (now - 10, now - 10))
            os.utime(t / "tools" / "gen_dsp_tables.py", (now + 5, now + 5))
            check(x0x_mcp.host_stale(), "a generator newer than the simulator: stale")
        finally:
            x0x_mcp.ROOT, x0x_mcp.HOST = real_root, real_host

    # an absolute wav name is below the output directory, as the simulator joins it: nothing of /tmp is read
    r = call("compare_render", {"script": "wav /tmp/x0x_mcp_abs.wav\nwait 50\nwavstop\n", "reference_wav": str(ROOT / "build" / "host" / "none.wav")})
    check(r.get("error", {}).get("code") == -32602, "compare_render needs a reference that exists")
    fd, name = tempfile.mkstemp(prefix="x0x_mcp_abs", suffix=".wav")      # (its own file: runs may be at once)
    ghost = Path(name)
    with os.fdopen(fd, "wb") as f:
        f.write(b"not a wav")
    try:
        r = call("compare_render", {"script": f"wav {ghost}\nwait 50\nwavstop\n", "reference_wav": str(ghost)})
        check("error" in r or r["result"]["isError"], "an absolute wav name does not compare the file it names")
        r = call("run_script", {"script": f"wav {ghost}\nwait 50\nwavstop\n"})
        check("peak" not in r["result"]["content"][0]["text"], "run_script does not report the WAV an absolute name names")
    finally:
        ghost.unlink()

    # malformed requests do not end the server
    for bad in ({"jsonrpc": "2.0", "id": 90, "method": "initialize", "params": [1]},
                {"jsonrpc": "2.0", "id": 91, "method": "tools/call", "params": {"name": []}},
                {"jsonrpc": "2.0", "id": 92, "method": ["x"]},
                [1, 2]):
        p.stdin.write(json.dumps(bad) + "\n")
        p.stdin.flush()
        reply = json.loads(p.stdout.readline())
        check("error" in reply, f"a malformed request gets an error: {json.dumps(bad)[:50]}")
    check(send("ping")["result"] == {}, "the server still answers after them")

    r = call("list_scenarios", {})
    check("stabpart:" in r["result"]["content"][0]["text"], "list_scenarios lists stabpart")

    r = call("run_script", {"scenario": "stabpart"})
    res = r["result"]
    kinds = [c["type"] for c in res["content"]]
    png = next((c for c in res["content"] if c["type"] == "image"), None)
    check(not res["isError"] and "text" in kinds and png is not None, "run_script stabpart: text and an image")
    check(png is not None and base64.b64decode(png["data"])[:8] == b"\x89PNG\r\n\x1a\n", "the image is a PNG")

    r = call("run_script", {"script": "wait 100\nexpect playing 1\n"})
    check(r["result"]["isError"], "a failing expect makes the run an error")

    r = call("run_script", {"script": "wait 300\nwav a.wav\ntap PLAY\nwait 800\nwavstop\n"})
    check(not r["result"]["isError"] and "a.wav" in r["result"]["content"][0]["text"]
          and "peak" in r["result"]["content"][0]["text"], "run_script reports a WAV's peak and RMS")
    wavdir = sorted((ROOT / "build" / "mcp").glob("run_script-*"))[-1]

    scr = "wait 300\nwav a.wav\ntap PLAY\nwait 800\nwavstop\n"
    ref = wavdir / "a.wav"
    r = call("compare_render", {"script": scr, "reference_wav": str(ref)})
    txt = r["result"]["content"][0]["text"]
    check(not r["result"]["isError"] and "identical, bit for bit" in txt, "compare_render: identical to its own render")

    bad = wavdir / "b.wav"
    shutil.copy(ref, bad)
    raw = bytearray(bad.read_bytes())
    at = 44 + 4 * 5000 + 2          # frame 5000, the right channel, its low byte (past the first notes' silence)
    raw[at] ^= 1
    bad.write_bytes(bytes(raw))
    r = call("compare_render", {"script": scr, "reference_wav": str(bad)})
    txt = r["result"]["content"][0]["text"]
    check("DIFFERENT" in txt and "frame 5000" in txt and "channel 1" in txt, "compare_render names the changed sample")

    r = call("compare_render", {"script": "wait 10\n", "reference_wav": str(ref)})
    check(r.get("error", {}).get("code") == -32602, "compare_render of a script with no wav line is -32602")

    # the song tools, on a copy of a made-up song
    with tempfile.TemporaryDirectory() as td:
        song, x0b, back = Path(td) / "s.x0s", Path(td) / "s.x0b", Path(td) / "back.x0s"
        shutil.copy(ROOT / "tests" / "songs" / "roundtrip.x0s", song)
        said = lambda r: r["result"]["content"][0]["text"]
        r = call("song_build", {"song": str(song), "out": str(x0b)})
        check(not r["result"]["isError"] and "patterns 1 7" in said(r), "song_build says what it built")
        objs = x0x_backup.parse(x0b.read_bytes())[1] if x0b.exists() else []
        check(len(objs) == 6 and x0x_backup.unusable(objs) is None, "its .x0b is a backup x0x_backup accepts")
        r = call("song_build", {"song": str(song), "out": str(x0b)})
        check(r["result"]["isError"] and "exists already" in said(r), "not over it without overwrite")
        r = call("song_import", {"x0b": str(x0b), "out": str(back)})
        check(not r["result"]["isError"] and "line STAB" in back.read_text("utf-8"), "song_import writes the song")
        r = call("song_show", {"path": str(x0b), "pattern": 1})
        check(not r["result"]["isError"] and "STAB  ." in said(r), "song_show shows a pattern")
        was = song.read_bytes()
        r = call("line_write", {"song": str(song), "pattern": 1, "part": "303A", "chart": "C2 H2"})
        check(r["result"]["isError"] and "bad step 'H2'" in said(r) and song.read_bytes() == was,
              "a bad line_write is an error and the file is as it was")
        r = call("sound_set", {"song": str(song), "part": "303A", "name": "Cutoff", "value": 200})
        check(r["result"]["isError"] and song.read_bytes() == was, "so is a sound_set past the param's maximum")
        r = call("line_write", {"song": str(song), "pattern": 2, "part": "303B", "chart": "A1 . A2"})
        check(not r["result"]["isError"] and "line 303B  A1 . A2" in song.read_text("utf-8"), "line_write writes")
        r = call("sound_set", {"song": str(song), "part": "303A", "name": "Cutoff", "value": 12})
        check(not r["result"]["isError"] and "sound 303A Cutoff 12" in song.read_text("utf-8"), "sound_set writes")
        r = call("fx_set", {"song": str(song), "section": "fx", "name": "decay", "value": 20})
        check(not r["result"]["isError"] and "fx REVERB DECAY 20" in song.read_text("utf-8"), "fx_set writes")
        r = call("fx_set", {"song": str(song), "section": "master", "name": "RATIO", "value": "4:1"})
        check(not r["result"]["isError"] and "master RATIO 4:1" in song.read_text("utf-8"), "fx_set takes a label")
        was = song.read_bytes()
        r = call("fx_set", {"song": str(song), "section": "fx", "name": "TONE", "value": 3})
        check(r["result"]["isError"] and "REVERB TONE or DELAY TONE?" in said(r) and song.read_bytes() == was,
              "a refused fx_set is an error and the file is as it was")
        r = call("fx_params", {"path": str(song)})
        check(not r["result"]["isError"] and len(said(r).splitlines()) == 26 and "4:1" in said(r)
              and "PING WIDTH" in said(r), "fx_params lists the 25 with the song's values")
        r = call("fx_params", {})
        check(not r["result"]["isError"] and "REVERB DECAY" in said(r), "fx_params of the factory project")
        for name, args in (("line_write", {"song": str(song), "pattern": "1", "part": "303A", "chart": "C2"}),
                           ("sound_set", {"song": str(song), "part": "303A", "name": "Cutoff"}),
                           ("song_show", {"path": str(Path(td) / "none.x0s")}),
                           ("song_build", {"song": str(song), "out": str(x0b), "overwrite": "yes"}),
                           ("fx_set", {"song": str(song), "section": "fx", "name": "DECAY"}),
                           ("fx_set", {"song": str(song), "section": "fx", "name": "DECAY", "value": True}),
                           ("fx_params", {"path": str(song), "extra": 1})):
            check(call(name, args).get("error", {}).get("code") == -32602, f"bad arguments to {name} are -32602")

    # render, on made-up songs
    said = lambda r: r["result"]["content"][0]["text"]
    wav_of = lambda r: ROOT / said(r).split()[1].rstrip(":")
    level = lambda r, what: float(said(r).split(what + " ")[1].split()[0])
    madeup = "tests/songs/madeup.x0s"
    r = call("render", {"song": madeup, "patterns": [1], "bars": 2})
    secs = float(said(r).split(": ")[1].split()[0])
    check(not r["result"]["isError"] and level(r, "peak") > -30 and "SILENT" not in said(r), "render: a song is heard")
    check(abs(secs - (2 * 240 / 128.5 + 2)) < 0.4, f"...for its 2 bars and the tail ({secs} s)")
    script = (wav_of(r).parent / "song.x0x").read_text()
    check(script.startswith("load 0\n"), "...with load 0 first")
    r = call("render", {"song": madeup, "rows": "all", "click": True})
    check(not r["result"]["isError"] and "4 bars" in said(r) and level(r, "peak") > -30,
          "render rows: the song's own, repeats counted")
    r = call("render", {"song": madeup, "rows": 2, "tempo": 120})
    check(not r["result"]["isError"] and "2 bars at 120 BPM" in said(r), "one row, at another tempo")
    r = call("render", {"song": madeup, "patterns": [2, 1], "bars": 10, "parts": ["303b"]})
    check(not r["result"]["isError"] and "20 bars" in said(r) and "only 303B" in said(r),
          "patterns in turn, past a row's 8 repeats, one part heard")
    r = call("render", {"song": madeup, "patterns": [2], "bars": 1, "parts": ["303b", "303B"]})
    check(said(r).splitlines()[1].endswith("only 303B"), "a part named twice is said once")
    plain = call("render", {"song": madeup, "patterns": [1], "bars": 1})
    over = call("render", {"song": madeup, "patterns": [1], "bars": 1, "fx": {"REVERB DECAY": 0},
                           "master": {"COMP": 100, "RATIO": "INF"}})
    check(not over["result"]["isError"] and "for this render: fx REVERB DECAY 0, master COMP 100, master RATIO INF"
          in said(over) and wav_of(over).read_bytes() != wav_of(plain).read_bytes(),
          "render with fx and master settings: said, and heard")
    r = call("render", {"song": madeup, "patterns": [1], "bars": 1, "fx": {"TONE": 1}})
    check(r["result"]["isError"] and "REVERB TONE or DELAY TONE?" in said(r), "render refuses a name of two")
    for bad in ({"fx": ["DECAY", 0]}, {"master": {"COMP": True}}, {"fx": {"DECAY": 1.5}}):
        check(call("render", dict(bad, song=madeup, patterns=[1])).get("error", {}).get("code") == -32602,
              f"bad fx / master arguments: -32602 ({json.dumps(bad)})")

    with tempfile.TemporaryDirectory() as td:
        song = Path(td) / "one.x0s"
        # one short note a bar, dry: after the last bar nothing starts again
        song.write_text("tempo 120\nsound 303A DLY 0\nsound 303A REV 0\npattern 1\n  line 303A  C2" + " ." * 15
                        + "\n  line SUB  C1" + " ." * 15 + "\nsong\n  row 1 1 1 1 1 1\n")
        r = call("render", {"song": str(song), "patterns": [1], "bars": 1})
        wav = wav_of(r)
        check(loudest(wav, 0, 0.5) > 1000 and loudest(wav, 1.5, 3.5) < 100,
              "a render stops before the loop's next first step")
        check("warning" not in said(r), "every part has a voice: no warning")
        r = call("render", {"song": str(song), "patterns": [1], "bars": 1, "parts": ["SUB"]})
        check("SILENT" not in said(r) and "only SUB" in said(r), "only SUB: heard")
        r = call("render", {"song": str(song), "rows": "all", "parts": ["303B"]})
        check("SILENT" in said(r) and "warning" not in said(r), "rows with the line's part left out: silent")
        x0b = Path(td) / "one.x0b"
        call("song_build", {"song": str(song), "out": str(x0b)})
        r = call("render", {"x0b": str(x0b), "rows": "1"})
        check(not r["result"]["isError"] and level(r, "peak") > -30, "a backup renders too")
        for args, why in (({"patterns": [1], "rows": "all"}, "one of them"), ({}, "one of them"),
                          ({"patterns": [33]}, "1..32"), ({"patterns": [1], "parts": ["909"]}, "no part"),
                          ({"patterns": [1, 2], "bars": 65}, "at most 128"), ({"rows": "2"}, "within 1..1")):
            r = call("render", dict(args, song=str(song)))
            check(r["result"]["isError"] and why in said(r), f"render refuses {json.dumps(args)}")
        r = call("render", {"x0b": str(x0b), "base": str(x0b), "rows": "all"})
        check(r["result"]["isError"] and "base goes with a song" in said(r), "no base under a backup")
        for args in ({"patterns": [1]}, {"song": str(song), "x0b": str(x0b), "rows": "all"},
                     {"song": str(song), "patterns": "1"}, {"song": str(song), "patterns": [1], "tempo": "fast"}):
            check(call("render", args).get("error", {}).get("code") == -32602, f"bad render arguments: -32602")

        # TB-3PO lines
        ask = {"root": "C2", "scale": "dor", "length": 12, "seed": 7}
        line = lambda r: said(r).splitlines()[0].split(": ", 1)[1]
        r = call("line_generate", ask)
        one = line(r)
        check(not r["result"]["isError"] and said(r).startswith("seed 7: "), "line_generate says its seed")
        check(line(call("line_generate", ask)) == one, "the same seed gives the same chart")
        check(line(call("line_generate", dict(ask, seed=8))) != one, "another seed, another chart")
        steps = x0x_song.chart_parse(one)
        notes = [s[1] for s in steps if s[0] == "note"]
        check(len(steps) == 12, "length is the chart's steps")
        check(notes and all((n - 36) % 12 in (0, 2, 3, 5, 7, 9, 10) and 36 <= n < 60 for n in notes),
              "its notes are C dorian, two octaves up from C2")
        r = call("line_generate", {})
        seed = int(said(r).split()[1].rstrip(":"))
        check(line(call("line_generate", {"seed": seed})) == line(r), "a picked seed makes its line again")
        r = call("line_write", {"song": str(song), "pattern": 2, "part": "303A", "chart": one})
        check(not r["result"]["isError"], "its chart goes into line_write")
        for args, why in (({"scale": "blues"}, "no scale"), ({"root": "H1"}, "root"), ({"length": 65}, "1..64"),
                          ({"root": "C2\nload 0"}, "not a name"), ({"density": 101}, "0..100")):
            r = call("line_generate", args)
            check(r["result"]["isError"] and why in said(r), f"line_generate refuses {json.dumps(args)}")

        # listen, with the stand-in
        r = call("listen_stop", {})
        check(said(r) == "nothing was playing", "listen_stop with nothing playing")
        r = call("listen", {"wav": str(wav)})
        check(not r["result"]["isError"] and said(r).startswith("playing render.wav"), "listen starts and returns")
        pid, got = players()[-1]
        check(got == str(wav) and alive(pid), "the player has the file and is still playing")
        r = call("listen", {"wav": str(wav)})
        pid2 = players()[-1][0]
        check("the one before stopped" in said(r) and pid2 != pid and not alive(pid), "a second listen stops the first")
        check(said(call("listen_stop", {})) == "stopped" and not alive(pid2), "listen_stop stops it")
        check(call("listen", {"wav": str(Path(td) / "none.wav")}).get("error", {}).get("code") == -32602,
              "listen needs a file that is there")
        check(call("listen", {"wav": str(song)}).get("error", {}).get("code") == -32602, "and a .wav")
        junk = Path(td) / "junk.wav"
        junk.write_bytes(b"not a wav")
        r = call("listen", {"wav": str(junk)})
        check(r["result"]["isError"] and "not a WAV" in said(r), "a broken WAV is refused")
        raw = bytearray(wav.read_bytes())
        raw[24:28] = bytes(4)                            # a header that says 0 Hz
        junk.write_bytes(bytes(raw))
        r = call("listen", {"wav": str(junk)})
        check(r["result"]["isError"] and "not a WAV" in said(r), "so is one at 0 Hz, without a crash")
        call("listen", {"wav": str(wav)})
        last = players()[-1][0]
        p.stdin.close()                                  # the session ends
        p.wait(timeout=10)
        check(not alive(last), "the server stops the player when it exits")
        p = subprocess.Popen([sys.executable, str(ROOT / "tools" / "x0x_mcp.py")], cwd=ROOT, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)


    # the FM-1 tools, on a simulated FM-1: X0X_MIDI_PYTHON is a stand-in that runs the same CLIs on tests/fake_x0x.py
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        dev = td / "dev"
        dev.mkdir()
        midipy = td / "midipy"
        midipy.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{ROOT}/tests/host/fake_fm1.py" "$@"\n')
        midipy.chmod(0o755)
        said = lambda r: r["result"]["content"][0]["text"]
        setdev = lambda **kw: (dev / "device.json").write_text(json.dumps(dict(
            {"present": True, "identity": "FM-1_8010700", "playing": False, "answer": True}, **kw)))
        calls = lambda: (dev / "calls.log").read_text().splitlines() if (dev / "calls.log").exists() else []
        image = lambda: (dev / "image.x0b").read_bytes()
        sg = ROOT / "tests" / "songs" / "roundtrip.x0s"
        BK = td / "backups"                              # (the server's X0X_BACKUPS: not build/backups, where yours are)
        base = td / "base.x0b"
        r = call("song_build", {"song": str(sg), "out": str(base)})
        check(not r["result"]["isError"], "the simulated FM-1's project is built")
        flags0, objs0 = x0x_backup.parse(base.read_bytes())
        # GLO's CC OUT set to ALL on it (the settings object's cc_out, x0x.h settings_t), its PC map: 3 -> 1, 4 -> 7
        objs0 = [(o, bytes(d[:24]) + bytes([2]) + bytes(d[25:]) if o == 0 else d) for o, d in objs0]
        base.write_bytes(x0x_backup.build(objs0, flags0))
        glo = lambda b: x0x_backup.parse(b)[1][0][1]
        check(glo(base.read_bytes())[24] == 2, "its GLO is not the factory's (CC OUT ALL)")
        (dev / "image.x0b").write_bytes(base.read_bytes())
        setdev()

        p.stdin.close()
        p.wait(timeout=10)
        p = subprocess.Popen([sys.executable, str(ROOT / "tools" / "x0x_mcp.py")], cwd=ROOT, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                             env=dict(os.environ, X0X_MIDI_PYTHON=str(midipy), X0X_FAKE_FM1=str(dev),
                                      X0X_BACKUPS=str(BK)))
        send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {}, "clientInfo": {"name": "t"}})
        send("notifications/initialized", notify=True)

        setdev(present=False)
        r = call("fm1_identify", {})
        check(r["result"]["isError"] and "FM-1 not found" in said(r) and "DOREMiDi hub" in said(r)
              and "plugged into this Mac" in said(r) and "IAC Driver Bus 1" in said(r),
              "fm1_identify with no FM-1 says so: the hub, the Mac, and the ports it saw")
        for name, args in (("fm1_backup", {"out": str(td / "no.x0b")}), ("fm1_restore", {"x0b": str(base)})):
            r = call(name, args)
            check(r["result"]["isError"] and "FM-1 not found" in said(r) and not (td / "no.x0b").exists(),
                  f"{name} with no FM-1 says so")
        setdev()
        r = call("fm1_identify", {})
        check(not r["result"]["isError"] and "FM-1_8010700 [running]" in said(r) and "X0X 1.7, data format 2" in said(r)
              and "restores on it" in said(r) and "cannot tell whether the FM-1 is playing" in said(r)
              and image() == base.read_bytes(), "fm1_identify: the identity, the data format and a match; nothing written")
        setdev(identity="FM-1_8010401")
        r = call("fm1_identify", {})
        check(not r["result"]["isError"] and "data format 1" in said(r)
              and "restores on it" not in said(r), "fm1_identify of a 1.4.1: says its format is not this tree's")
        setdev()

        got = td / "got.x0b"
        r = call("fm1_backup", {"out": str(got)})
        check(not r["result"]["isError"] and got.read_bytes() == image() and "song_import" in said(r),
              "fm1_backup writes the FM-1's project byte for byte and points to song_import")
        n = len(calls())
        r = call("fm1_backup", {"out": str(got)})
        check(r["result"]["isError"] and "exists already" in said(r) and len(calls()) == n,
              "fm1_backup does not replace a file without overwrite, and does not touch the FM-1")
        r = call("fm1_backup", {"out": str(got), "overwrite": True})
        check(not r["result"]["isError"], "... with overwrite it does")
        r = call("fm1_backup", {"out": str(td / "x.txt")})
        check(r["result"]["isError"] and ".x0b" in said(r), "fm1_backup writes .x0b only")
        r = call("song_import", {"x0b": str(got), "out": str(td / "got.x0s")})
        check(not r["result"]["isError"] and "pc 3 1" in (td / "got.x0s").read_text() and "sound 303A Cutoff 77" in
              (td / "got.x0s").read_text(), "song_import gives the charts, sounds and PCs of the FM-1's backup back")
        setdev(playing=True, unsaved=True)
        r = call("fm1_backup", {"out": str(td / "p.x0b")})
        check(r["result"]["isError"] and "stop the TR-8S" in said(r) and "last save failed" in said(r)
              and (td / "p.x0b").exists() and x0x_backup.parse((td / "p.x0b").read_bytes())[0] & 1,
              "fm1_backup with changes not saved: stop the TR-8S, or its last save failed; the file is kept")
        setdev()

        # the restore: a song that names one pattern, on the FM-1's own project
        part = td / "part.x0s"
        part.write_text("pattern 9\n  line 303A  C2 . . .\n")
        (dev / "calls.log").unlink(missing_ok=True)
        for ident, want in (("FM-1_8010401", "data format 1"), ("FM-1_800", "not a release of ours"), ("FM-1_9001008", "X0X's own release")):
            setdev(identity=ident)
            (dev / "calls.log").unlink(missing_ok=True)
            r = call("fm1_restore", {"song": str(part)})
            check(r["result"]["isError"] and want in said(r) and "Nothing was sent" in said(r) and image() == base.read_bytes()
                  and calls() == ["fm1_install --info"], f"fm1_restore on a {ident}: refused before any backup or restore")
        setdev(playing=True, unsaved=True)
        (dev / "calls.log").unlink(missing_ok=True)
        before = set(BK.glob("*.x0b"))
        r = call("fm1_restore", {"song": str(part)})
        check(r["result"]["isError"] and "stop the TR-8S" in said(r) and image() == base.read_bytes()
              and not any(c.startswith("x0x_backup restore") for c in calls())
              and set(BK.glob("*.x0b")) == before,
              "fm1_restore with changes not saved: stop the TR-8S or SAVE, nothing sent, no half backup left")
        check("kept" not in said(r).replace("Nothing was kept", ""), "... and it does not say a file is kept")
        # playing, the project saved: the way-back backup is taken, the FM-1 refuses (STOP FIRST), nothing changed
        setdev(playing=True)
        (dev / "calls.log").unlink(missing_ok=True)
        before = set(BK.glob("*.x0b"))
        r = call("fm1_restore", {"song": str(part)})
        new = sorted(set(BK.glob("*.x0b")) - before)
        check(r["result"]["isError"] and "stop the TR-8S" in said(r) and image() == base.read_bytes()
              and calls() == ["fm1_install --info", "x0x_backup backup", "x0x_backup restore"]
              and [f.name[:9] for f in new] == ["way-back-"] and str(new[0]) in said(r)
              and new[0].read_bytes() == base.read_bytes(),
              "fm1_restore of a playing FM-1 (saved): refused by the FM-1, the way-back backup named and kept, no built file")
        for b in new:
            b.unlink()
        setdev(answer=False)
        (dev / "calls.log").unlink(missing_ok=True)
        before = set(BK.glob("*.x0b"))
        r = call("fm1_restore", {"song": str(part)})
        way = sorted(set(BK.glob("*.x0b")) - before)
        way, builtno = [f for f in way if f.name.startswith("way-back-")], [f for f in way if f.name.startswith("part-on-")]
        check(r["result"]["isError"] and "HOME" in said(r) and "Nothing changed" in said(r) and image() == base.read_bytes()
              and len(way) == 1 and way[0].read_bytes() == base.read_bytes() and str(way[0]) in said(r)
              and not builtno, "fm1_restore answered HOME on the FM-1: nothing changed, the way-back backup is kept")
        for b in way + builtno:
            b.unlink()
        setdev()
        (dev / "calls.log").unlink(missing_ok=True)
        before = set(BK.glob("*.x0b"))
        r = call("fm1_restore", {"song": str(part)})
        new = sorted(set(BK.glob("*.x0b")) - before)
        wayf = [f for f in new if f.name.startswith("way-back-")]
        built = [f for f in new if f.name.startswith("part-on-")]
        check(not r["result"]["isError"] and len(wayf) == 1 and len(built) == 1 and str(wayf[0]) in said(r)
              and str(built[0]) in said(r), "fm1_restore of a song: restored, the reply names both files")
        check(calls() == ["fm1_install --info", "x0x_backup backup", "x0x_backup restore"],
              "... identify, the way-back backup, then the restore, in that order")
        check(wayf and wayf[0].read_bytes() == base.read_bytes(), "... the way-back backup is the FM-1's project as it was")
        check(built and image() == built[0].read_bytes() != base.read_bytes(), "... the FM-1 holds the song built on it")
        check(glo(image()) == glo(base.read_bytes()), "... its GLO (CC OUT ALL) is unchanged")
        r = call("song_import", {"x0b": str(dev / "image.x0b"), "out": str(td / "after.x0s")})
        after = (td / "after.x0s").read_text()
        check("pc 3 1" in after and "pc 4 7" in after and "pattern 9" in after and "sound 303A Cutoff 77" in after
              and "tempo 132.5" in after, "... its PC map, sounds and tempo stay, and the song's pattern 9 is in")
        for b in new:
            b.unlink()

        # the x0b form restores that file whole, after the way-back backup
        (dev / "calls.log").unlink(missing_ok=True)
        before = set(BK.glob("way-back-*.x0b"))
        r = call("fm1_restore", {"song": None, "x0b": str(base)})
        new = set(BK.glob("way-back-*.x0b")) - before
        check(not r["result"]["isError"] and image() == base.read_bytes() and len(new) == 1
              and calls() == ["fm1_install --info", "x0x_backup backup", "x0x_backup restore"],
              "fm1_restore x0b (song null): the file whole, after a way-back backup")
        for b in new:
            b.unlink()
        for args in ({}, {"song": str(part), "x0b": str(base)}):
            check(call("fm1_restore", args).get("error", {}).get("code") == -32602, f"fm1_restore needs exactly one of song, x0b: {sorted(args)}")
        bad = td / "bad.x0b"
        bad.write_bytes(base.read_bytes()[:-1])
        (dev / "calls.log").unlink(missing_ok=True)
        r = call("fm1_restore", {"x0b": str(bad)})
        check(r["result"]["isError"] and calls() == [] and image() == base.read_bytes(),
              "fm1_restore of a cut file: refused before any MIDI")

        # ---- playing: fm1_audition, fm1_pattern, fm1_cc, fm1_panic. The fake port keeps every message in sent.log
        slog = dev / "sent.log"

        def sent():
            """[(seconds on the clock or None for 'closed', 'status data...')] of what the fake port took"""
            if not slog.exists():
                return []
            return [(None, "closed") if ln == "closed" else (float(ln.split(" ", 1)[0]), ln.split(" ", 1)[1])
                    for ln in slog.read_text().splitlines()]

        def wait_closed(k, secs=15):
            end = time.time() + secs
            while time.time() < end and sum(1 for t, _ in sent() if t is None) < k:
                time.sleep(0.02)
            return sum(1 for t, _ in sent() if t is None) >= k

        def msgs():
            return [m for t, m in sent() if t is not None]

        def fresh():
            slog.unlink(missing_ok=True)

        setdev()
        chart = "C2^~ E2 - . G2 -~ C3^ . D2^~ D2"                      # accents, slides, ties and a rest
        want_ev, want_end = fm1_play.chart_events(x0x_song.chart_parse(chart), 275, 2)
        fresh()
        t0 = time.time()
        r = call("fm1_audition", {"part": "303A", "chart": chart, "tempo": 275, "loops": 4})
        back = time.time() - t0
        check(not r["result"]["isError"] and "playing 303A on channel 2 (GLO's default" in said(r) and ", port X0X FM-1" in said(r)
              and "10 steps" in said(r) and "4 loops" in said(r) and "Nothing is written" in said(r)
              and "stop it first" in said(r), "fm1_audition: what plays, on which channel and port, nothing written to the FM-1")
        check(back < want_end * 4 * 0.5, f"fm1_audition returns while the line plays on ({back:.2f} s of {want_end * 4:.2f} s)")
        check(wait_closed(1), "the line ends by itself and the port is closed")
        got = sent()
        ev4, _ = fm1_play.chart_events(x0x_song.chart_parse(chart), 275, 2, loops=4)
        names = [" ".join(f"{b:02X}" for b in m) for _, m in ev4]
        check([m for t, m in got if t is not None] == names, "the notes sent are the chart's: order, notes and velocities (127 on an accent)")
        ts = [t for t, _ in got if t is not None]
        err = sorted(abs((a - ts[0]) - (e[0] - ev4[0][0])) for a, e in zip(ts, ev4))
        check(err[len(err) // 2] < 0.005 and err[-1] < 0.1,
              f"... each at its time: {err[len(err) // 2] * 1000:.1f} ms off in the median, {err[-1] * 1000:.1f} at worst (a busy machine)")
        check(any(m == "91 24 7F" for m in names) and any(m.startswith("81 ") for m in names)
              and all(int(m.split()[0], 16) < 0xF0 for m in names), "accents and note-offs are among them, and no byte of a system message")
        check(calls()[-1] == "fm1_play play", "it ran as a subprocess of fm1_play.py on X0X_MIDI_PYTHON")

        # a call while another still plays: the first is stopped (notes let go), then the second
        fresh()
        long = "C2 - - - - - - - - - - - - - - -"
        r = call("fm1_audition", {"part": "303A", "chart": long, "tempo": 60})
        time.sleep(0.4)
        r2 = call("fm1_audition", {"part": "303B", "chart": "G2 . . .", "tempo": 275, "transpose": 12})
        check(not r["result"]["isError"] and not r2["result"]["isError"] and "The line before it was stopped" in said(r2)
              and "on channel 3" in said(r2) and "transposed +12" in said(r2), "a new fm1_audition stops the one still playing")
        check(wait_closed(2), "both ports are closed")
        m = msgs()
        k = m.index("B1 7B 00")
        check(m[0] == "91 24 5A" and m[1:k] == ["81 24 00"] and m[k + 1] == "92 37 5A",
              "the first line's note is let go (and all notes off sent) before the second line's first note")
        check(m[-1] == "82 37 00" and 4.0 > sent()[-2][0] - sent()[0][0], "the first line did not play on to its end")

        # fm1_panic: stops it, and note-offs on the part channels
        fresh()
        r = call("fm1_audition", {"part": "STAB", "chart": long, "tempo": 60})
        time.sleep(0.3)
        r2 = call("fm1_panic", {})
        check(not r2["result"]["isError"] and "stopped what this server was playing (an audition)" in said(r2)
              and "channels 2, 3, 4, 5, 6" in said(r2) and "not touched" in said(r2), "fm1_panic stops the audition and says what it sent")
        m = msgs()
        for ch in range(2, 7):
            c = ch - 1
            check(f"B{c} 78 00" in m and f"B{c} 7B 00" in m and all(f"8{c:X} {n:02X} 00" in m for n in range(128)),
                  f"fm1_panic: all sound off, all notes off and a note-off for every note on channel {ch}")
        n = len(m)
        time.sleep(0.6)
        check(len(msgs()) == n and sum(1 for t, _ in sent() if t is None) >= 2, "the audition sends nothing after the panic")
        fresh()
        r = call("fm1_panic", {"channels": [10]})
        check(not r["result"]["isError"] and "nothing" not in said(r) and msgs()[0] == "B9 78 00" and len(msgs()) == 130,
              "fm1_panic with channels: only those")
        check(call("fm1_panic", {"channels": [0]}).get("error", {}).get("code") == -32602, "a channel is 1-16")
        check(call("fm1_panic", {"channels": []}).get("error", {}).get("code") == -32602 and len(msgs()) == 130,
              "fm1_panic with no channels is refused, not turned into the default ones")

        # fm1_cc
        fresh()
        r = call("fm1_cc", {"part": "303A", "name": "cutoff", "value": 64})
        check(not r["result"]["isError"] and msgs() == ["B1 10 40"] and "half way between closed and open" in said(r)
              and "303A CUTOFF = 64/127 (50 %)" in said(r) and "channel 2" in said(r) and "keeps the value" in said(r),
              "fm1_cc: CC 16 on channel 2, and the answer in musical words")
        fresh()
        for part, name, ch, num in (("303B", "Resonance", 3, 17), ("303A", "env mod", 2, 18), ("303B", "decay", 3, 19),
                                    ("303A", "accent", 2, 20), ("303B", "drive", 3, 22)):
            call("fm1_cc", {"part": part, "name": name, "value": 100})
        check(msgs() == ["B2 11 64", "B1 12 64", "B2 13 64", "B1 14 64", "B2 16 64"],
              "fm1_cc: resonance 17, env mod 18, decay 19, accent 20 and drive 22, each on its part's channel")
        fresh()
        r = call("fm1_cc", {"part": "STAB", "name": "mod", "value": 127, "channel": 9})
        check(msgs() == ["B8 10 7F"] and "MOD on FM" in said(r) and "CUTOFF on the STAB's Chord engine" in said(r),
              "fm1_cc: a STAB's CC, a channel given, and that the engine decides what CC 16 is")
        fresh()
        r = call("fm1_cc", {"part": "STAB", "name": "shape", "value": 64})
        check(msgs() == ["B3 14 40"] and "chord fifth" in said(r), "fm1_cc: SHAPE is a chord")
        n = len(msgs())
        r = call("fm1_cc", {"part": "303A", "name": "wobble", "value": 1})
        check(r["result"]["isError"] and "CUTOFF" in said(r) and "DRIVE" in said(r) and len(msgs()) == n,
              "fm1_cc: an unknown name says which there are, and sends nothing")
        for bad in ({"part": "303A", "name": "cutoff"}, {"part": "303A", "name": "cutoff", "value": 1, "move": {"from": 0, "to": 1, "seconds": 1}},
                    {"part": "303A", "name": "cutoff", "value": 128}, {"part": "SUB", "name": "cutoff", "value": 1},
                    {"part": "303A", "name": "cutoff", "move": {"from": 0, "to": 1}}, {"part": "303A", "name": "cutoff", "value": 1, "bytes": [248]}):
            check(call("fm1_cc", bad).get("error", {}).get("code") == -32602, f"fm1_cc refuses {sorted(bad)}")
        check(len(msgs()) == n, "... and sends nothing")
        fresh()
        r = call("fm1_cc", {"part": "303A", "name": "cutoff", "move": {"from": 10, "to": 13, "seconds": 0.6}})
        check(not r["result"]["isError"] and "sweeping 303A CUTOFF from almost fully closed (10) to almost fully closed (13) over 0.6 s" in said(r),
              "fm1_cc move: returns at once, in words")
        check(wait_closed(1), "the sweep ends by itself")
        check(msgs() == ["B1 10 0A", "B1 10 0B", "B1 10 0C", "B1 10 0D"], "the sweep: a CC for each value, in order")
        fresh()
        call("fm1_cc", {"part": "303A", "name": "cutoff", "move": {"from": 0, "to": 127, "seconds": 20}})
        time.sleep(0.5)
        r = call("fm1_panic", {})
        check("a sweep" in said(r), "fm1_panic stops a sweep too")
        n = len(msgs())
        time.sleep(0.5)
        check(len(msgs()) == n and n < 20 + 650, "... and it sweeps no more")

        # fm1_pattern: the PC map of a backup (3 -> 1, 4 -> 7), PC IN CH from its settings
        def with_pc_ch(v):
            f = td / f"pc{v}.x0b"
            o = [(i, bytes(d[:26]) + bytes([v]) + bytes(d[27:]) if i == 0 else d) for i, d in objs0]
            f.write_bytes(x0x_backup.build(o, flags0))
            return f
        pc10, pc3 = with_pc_ch(10), with_pc_ch(3)
        fresh()
        r = call("fm1_pattern", {"n": 1, "x0b": str(pc10)})
        check(not r["result"]["isError"] and msgs() == ["C9 03"] and "program change 3 on channel 10" in said(r)
              and "pattern 1" in said(r) and "note:" not in said(r), "fm1_pattern: the PC the PC map ties to pattern 1, on channel 10")
        fresh()
        r = call("fm1_pattern", {"n": 7, "x0b": str(pc10)})
        check(msgs() == ["C9 04"] and "program change 4" in said(r), "fm1_pattern 7: PC 4")
        fresh()
        r = call("fm1_pattern", {"n": 1, "x0b": str(base)})
        check(msgs() == ["C9 03"] and "PC IN CH is OFF" in said(r), "fm1_pattern: a backup whose PC IN CH is OFF is said")
        fresh()
        r = call("fm1_pattern", {"n": 1, "x0b": str(pc3)})
        check(msgs() == ["C9 03"] and "PC IN CH is 3, not 10" in said(r) and "channel 3" in said(r), "fm1_pattern: PC IN CH on another channel is said")
        fresh()
        r = call("fm1_pattern", {"n": 1, "x0b": str(pc3), "channel": 3})
        check(msgs() == ["C2 03"] and "note:" not in said(r), "fm1_pattern with channel 3: C2")
        fresh()
        r = call("fm1_pattern", {"n": 5, "x0b": str(pc10)})
        check(r["result"]["isError"] and "pattern 5 has no PC" in said(r) and "PC 3 to 1" in said(r) and "PC 4 to 7" in said(r)
              and msgs() == [], "fm1_pattern: a pattern with no PC says so, shows the map, sends nothing")
        r = call("fm1_pattern", {"n": 1})
        check(r["result"]["isError"] and "x0b" in said(r) and "fm1_backup" in said(r) and msgs() == [],
              "fm1_pattern with no PC map: says what it needs")
        r = call("fm1_pattern", {"n": 1, "song": str(sg)})
        check(not r["result"]["isError"] and msgs() == ["C9 03"] and "says nothing of GLO > PC IN CH" in said(r),
              "fm1_pattern from a song file: PC IN CH is not readable from it, and that is said")
        fresh()
        r = call("fm1_pattern", {"n": 1, "song": str(sg), "base": str(pc10)})
        check(msgs() == ["C9 03"] and "note:" not in said(r), "fm1_pattern from a song on a base: PC IN CH read from the base")
        for bad in ({"n": 0, "x0b": str(pc10)}, {"n": 33, "x0b": str(pc10)}, {"n": 1, "x0b": str(pc10), "song": str(sg)},
                    {"n": 1, "base": str(pc10)}, {"n": 1, "x0b": str(pc10), "channel": 17}):
            check(call("fm1_pattern", bad).get("error", {}).get("code") == -32602, f"fm1_pattern refuses {sorted(bad)}")

        # nothing but channel messages: not one byte F0-FF in all of it, and no way to ask for one
        every = [m for t, m in sent() if t is not None]
        for k in ("fm1_audition", "fm1_pattern", "fm1_cc", "fm1_panic"):
            props = tools[k]["inputSchema"]["properties"]
            check(not {"bytes", "message", "raw", "sysex", "clock", "start", "stop"} & set(props),
                  f"{k} has no argument that could carry a message of its own")
        check(call("fm1_panic", {"bytes": [0xF8]}).get("error", {}).get("code") == -32602, "an unknown argument is refused: no byte F8 gets in")
        allm = []
        for d in (ROOT / "build" / "mcp").glob("fm1_*/events.json"):
            allm += [e[1] for e in json.loads(d.read_text())["events"]]
        check(allm and all(m[0] < 0xF0 for m in allm), f"the events files of every call hold channel messages only ({len(allm)} messages)")

        # no FM-1 on the Mac: each says so, and sends nothing
        setdev(present=False)
        fresh()
        for name, args in (("fm1_audition", {"part": "303A", "chart": "C2 C2", "tempo": 120}),
                           ("fm1_pattern", {"n": 1, "x0b": str(pc10)}), ("fm1_cc", {"part": "303A", "name": "cutoff", "value": 5}),
                           ("fm1_cc", {"part": "303A", "name": "cutoff", "move": {"from": 1, "to": 5, "seconds": 1}}),
                           ("fm1_panic", {})):
            r = call(name, args)
            check(r["result"]["isError"] and "FM-1 not found" in said(r) and "DOREMiDi hub" in said(r)
                  and "plugged into this Mac" in said(r) and "IAC Driver Bus 1" in said(r), f"{name} with no FM-1 says so: the hub, the Mac, the ports")
        check(msgs() == [], "... and nothing was sent")
        setdev()
        # a chart that is refused sends nothing
        r = call("fm1_audition", {"part": "303A", "chart": "C2 H4", "tempo": 120})
        check(r["result"]["isError"] and "bad step" in said(r) and msgs() == [], "fm1_audition: a bad chart is refused, nothing sent")
        for bad in ({"part": "303A", "chart": "C2", "tempo": 10}, {"part": "303A", "chart": "C2"}, {"part": "303A", "chart": "C2", "tempo": 120, "loops": 0},
                    {"part": "303A", "chart": "C2", "tempo": 120, "rate": "1/4"}, {"part": "PAD", "chart": "C2", "tempo": 120},
                    {"part": "303A", "chart": "C2", "tempo": 120, "channel": 0}, {"part": "303A", "chart": "C2", "tempo": 120, "transpose": 25}):
            check(call("fm1_audition", bad).get("error", {}).get("code") == -32602, f"fm1_audition refuses {bad}")
        r = call("fm1_audition", {"part": "303A", "chart": "C2 " * 64, "tempo": 20, "loops": 64})
        check(r.get("error", {}).get("code") == -32602 and "too long" in r["error"]["message"], "fm1_audition: a line of over 300 s is refused")
        check(msgs() == [], "none of those sent anything")

        # a value on a knob that a sweep is moving stops the sweep; the reply says so (the value must hold)
        fresh()
        call("fm1_cc", {"part": "303A", "name": "cutoff", "move": {"from": 0, "to": 127, "seconds": 20}})
        time.sleep(0.4)
        r = call("fm1_cc", {"part": "303A", "name": "cutoff", "value": 30})
        check("sweep that was moving this knob was stopped" in said(r), "fm1_cc value: the sweep on that knob is stopped, and it is said")
        time.sleep(0.2)
        n = len(msgs())
        time.sleep(0.5)
        check(len(msgs()) == n and msgs()[-1] == "B1 10 1E", "... and the value is the last word: no more sweep after it")
        fresh()
        call("fm1_cc", {"part": "303A", "name": "cutoff", "move": {"from": 0, "to": 127, "seconds": 20}})
        time.sleep(0.3)
        r = call("fm1_cc", {"part": "303A", "name": "resonance", "value": 30})
        check("was stopped" not in said(r), "a value on another knob leaves the sweep alone")
        call("fm1_panic", {})
        check(call("fm1_audition", {"part": "303A", "chart": "C2 C2", "tempo": 120, "channel": 5}).get("result", {}).get("content", [{}])[0]
              .get("text", "").find("GLO's default") < 0, "a call that gave the channel does not say it is the default")
        call("fm1_panic", {})
        r = call("fm1_audition", {"part": "303B", "chart": "C2 C2", "tempo": 120})
        check("channel 3 (GLO's default for this part" in said(r), "the reply says the channel is GLO's default, and channel overrides")
        call("fm1_panic", {})

        # a failed start says that the audition before it was stopped; a player that ended by itself is reaped
        r = call("fm1_audition", {"part": "303A", "chart": "C2 C2 C2 C2", "tempo": 120})
        time.sleep(0.2)
        setdev(present=False)
        r = call("fm1_audition", {"part": "303A", "chart": "C2 C2", "tempo": 120})
        check(r["result"]["isError"] and "FM-1 not found" in said(r) and "audition that was playing before it was stopped" in said(r),
              "a failed fm1_audition says that the one playing before it was stopped")
        setdev()
        r = call("fm1_audition", {"part": "303A", "chart": "C2", "tempo": 275})
        time.sleep(0.8)
        r = call("fm1_panic", {})
        check("stopped what this server was playing" not in said(r), "a line that ended by itself is not 'stopped' later (it was reaped)")

        # an audition does not outlive the server: a 12 s line (20 BPM), closed well before its end
        fresh()
        r = call("fm1_audition", {"part": "303A", "chart": long, "tempo": 20})
        time.sleep(0.3)
        t_stop = time.time()
        p.stdin.close()
        p.wait(timeout=10)
        check(wait_closed(1, 3) and time.time() - t_stop < 5 and msgs()[-2:] == ["81 24 00", "B1 7B 00"],
              "the server stopping stops the audition (its notes let go), well before the line's end")
        FW = td / "fw"                                   # (X0X_FIRMWARE_DIR: the release directory of these tests)
        FW.mkdir()
        p = subprocess.Popen([sys.executable, str(ROOT / "tools" / "x0x_mcp.py")], cwd=ROOT, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                             env=dict(os.environ, X0X_MIDI_PYTHON=str(midipy), X0X_FAKE_FM1=str(dev),
                                      X0X_BACKUPS=str(BK), X0X_FIRMWARE_DIR=str(FW)))
        send("initialize", {"protocolVersion": "2025-03-26", "capabilities": {}, "clientInfo": {"name": "t"}})
        send("notifications/initialized", notify=True)

        # ---- list_packages and fm1_flash: packages in FW, each against FW/SHA256SUMS; the flash is the fake's
        def mkpkg(product, marker=True, seed=0):
            raw = bytearray(((i * 7) + seed) & 0xFF for i in range(0x2000 + x0x_backup.I.BLOCKS))
            for i in range(x0x_backup.I.BLOCKS):
                raw[i * x0x_backup.I.BLK + x0x_backup.I.KEEP] = (ord(product[i]) + i + 1) & 0xFF if i < len(product) else 0x7D
            raw[0x1800:0x1810] = x0x_backup.I.LOADER_MARK if marker else bytes(16)
            return bytes(raw)

        sha = lambda b: hashlib.sha256(b).hexdigest()
        pk = {"vbrig-1.7.fwsc": mkpkg("FM-1_8010700", seed=1), "vbrig-1.6.fwsc": mkpkg("FM-1_8010600", seed=2),
              "vbrig-1.4.1.fwsc": mkpkg("FM-1_8010401", seed=3), "vbrig-1.8.fwsc": mkpkg("FM-1_8010800", seed=4),
              "vbrig-noloader.fwsc": mkpkg("FM-1_8010900", marker=False, seed=5),
              "vbrig-stock.fwsc": mkpkg("FM-1_9001008", seed=6), "vbrig-dev.fwsc": mkpkg("FM-1_800", seed=7),
              "vbrig-bad.fwsc": mkpkg("FM-1_8011000", seed=8), "vbrig-1.3.fwsc": mkpkg("FM-1_8010300", seed=9)}
        for n_, b_ in pk.items():
            (FW / n_).write_bytes(b_)
        (FW / "SHA256SUMS").write_text("".join(f"{'a' * 64 if n_ == 'vbrig-bad.fwsc' else sha(b_)}  {n_}\n"
                                               for n_, b_ in pk.items() if n_ != "vbrig-1.8.fwsc"))
        (FW / "vbrig-1.7-app.bin").write_bytes(b"not a package")        # (not PKG_GLOB: not listed)
        before = lambda: sorted(BK.glob("before-flash-*.x0b")) if BK.exists() else []
        newest = lambda: max(before(), key=lambda f: f.stat().st_mtime_ns)
        flashes = lambda: [c for c in calls() if c.startswith("fm1_install /")]
        state = lambda: (image(), (dev / "device.json").read_text())

        (dev / "image.x0b").write_bytes(base.read_bytes())
        setdev(identity="FM-1_8010600")
        (dev / "calls.log").unlink(missing_ok=True)
        r = call("list_packages", {})
        t = said(r)
        check(not r["result"]["isError"] and len(calls()) == 0, "list_packages makes no call to the FM-1")
        check("vbrig-1.7.fwsc: X0X 1.7, FM-1 id FM-1_8010700, data format 2" in t and "sha256 matches" in t
              and sha(pk["vbrig-1.7.fwsc"]) in t and "vbrig-1.4.1.fwsc: X0X 1.4.1, FM-1 id FM-1_8010401, data format 1" in t,
              "list_packages: each package's version, FM-1 id, data format and sha256")
        check("vbrig-bad.fwsc" in t and "does NOT match" in t and "vbrig-1.8.fwsc" in t and "not listed in SHA256SUMS" in t
              and t.count("fm1_flash refuses it") == 2, "list_packages: a sha that does not match and one not listed are said, and refused")
        check("vbrig-noloader.fwsc: not flashable" in t and "no Felucca update loader" in t
              and "vbrig-stock.fwsc: not flashable: FM-1_9001008 is X0X's own release" in t
              and "vbrig-dev.fwsc: not flashable: FM-1_800 is not a release of ours" in t and "vbrig-1.7-app.bin" not in t,
              "list_packages: what is not a package of ours says why")
        check("vbrig-1.3.fwsc: not flashable" in t and "before 1.4" in t, "list_packages: a package before 1.4 is not flashable (no backup of it)")
        check(t.index("vbrig-1.4.1") < t.index("vbrig-1.6") < t.index("vbrig-1.7.fwsc"), "list_packages: oldest version first")
        r = send("tools/call", {"name": "list_packages", "arguments": {"x": 1}})
        check("error" in r, "list_packages takes no arguments")

        check(x0x_mcp.BUILD == x0x_mcp.BUILD.resolve(), "build/ is compared as its real path (it may be a link)")
        # refused before the FM-1 is asked: its image and identity stay, and it is not called at all
        (FW / "vbrig-link.fwsc").symlink_to(td / "elsewhere.fwsc")
        (td / "elsewhere.fwsc").write_bytes(pk["vbrig-1.7.fwsc"])
        tgt = x0x_mcp.BUILD / "mcp" / "flash-test-target.fwsc"
        tgt.parent.mkdir(parents=True, exist_ok=True)
        tgt.write_bytes(pk["vbrig-1.7.fwsc"])
        (FW / "vbrig-inbuild.fwsc").symlink_to(tgt)
        with open(FW / "SHA256SUMS", "a") as f:
            f.write(f"{sha(pk['vbrig-1.7.fwsc'])}  vbrig-link.fwsc\n{sha(pk['vbrig-1.7.fwsc'])}  vbrig-inbuild.fwsc\n")
        snap = state()
        refused = [
            ("a wrong sha", {"package": "vbrig-bad.fwsc", "confirm": "FM-1_8011000"}, "does NOT match"),
            ("a sha not listed", {"package": "vbrig-1.8.fwsc", "confirm": "FM-1_8010800"}, "not listed in SHA256SUMS"),
            ("a wrong confirm", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010600"}, "is not the FM-1 id of vbrig-1.7.fwsc"),
            ("a version as confirm", {"package": "vbrig-1.7.fwsc", "confirm": "1.7"}, "is not the FM-1 id"),
            ("build/x0x.fwsc", {"package": "build/x0x.fwsc", "confirm": "FM-1_800"}, "not a path"),
            ("../build/", {"package": "../build/release-1.7/x0x-1.7.fwsc", "confirm": "FM-1_8010700"}, "not a path"),
            ("an absolute build path", {"package": str(ROOT / "build" / "release-1.7" / "x0x-1.7.fwsc"), "confirm": "FM-1_8010700"},
             "not a path"),
            ("a path in the directory", {"package": f"{FW}/vbrig-1.7.fwsc", "confirm": "FM-1_8010700"}, "not a path"),
            ("another name than vbrig-*", {"package": "x0x-1.7.fwsc", "confirm": "FM-1_8010700"}, "not a path"),
            ("a link to a file elsewhere", {"package": "vbrig-link.fwsc", "confirm": "FM-1_8010700"}, "is a link"),
            ("a link into build/", {"package": "vbrig-inbuild.fwsc", "confirm": "FM-1_8010700"}, "is a link"),
            ("a file that is not there", {"package": "vbrig-none.fwsc", "confirm": "FM-1_8010700"}, "no package vbrig-none.fwsc"),
            ("a package without the Felucca loader", {"package": "vbrig-noloader.fwsc", "confirm": "FM-1_8010900"},
             "no Felucca update loader"),
            ("X0X's own release", {"package": "vbrig-stock.fwsc", "confirm": "FM-1_9001008"}, "X0X's own release"),
            ("a dev build", {"package": "vbrig-dev.fwsc", "confirm": "FM-1_800"}, "not a release of ours"),
            ("a package before 1.4", {"package": "vbrig-1.3.fwsc", "confirm": "FM-1_8010300"}, "before 1.4"),
        ]
        for what_, a_, words in refused:
            r = call("fm1_flash", a_)
            check(r["result"]["isError"] and words in said(r) and "Nothing was sent" in said(r) and len(calls()) == 0
                  and state() == snap and not before(), f"fm1_flash refuses {what_}: the FM-1 is not called, its image and identity stay")
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc"})
        check("error" in r and "confirm is required" in r["error"]["message"] and len(calls()) == 0, "fm1_flash without confirm is refused")
        # (the right id is not in the refusal: it is the typed acknowledgement)
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "nope"})
        check("FM-1_8010700" not in said(r), "a wrong confirm does not give the right one")
        old_fw = os.environ.get("X0X_FIRMWARE_DIR")
        try:
            for val, words in ((None, "is not set"), ("relative/dir", "not an absolute path"), (str(td / "no-dir"), "No such file"),
                               (str(ROOT / "build"), "under build/"), (str(x0x_mcp.BUILD / "mcp"), "under build/")):
                os.environ.pop("X0X_FIRMWARE_DIR", None) if val is None else os.environ.__setitem__("X0X_FIRMWARE_DIR", val)
                for tool_, a_ in (("t_list_packages", {}), ("t_fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})):
                    try:
                        getattr(x0x_mcp, tool_)(a_)
                        check(False, f"{tool_} with X0X_FIRMWARE_DIR {val}")
                    except x0x_mcp.ToolError as ex:
                        check(words in str(ex) and len(calls()) == 0, f"{tool_[2:]}: X0X_FIRMWARE_DIR {val or 'unset'}: {words}")
        finally:
            os.environ.pop("X0X_FIRMWARE_DIR", None) if old_fw is None else os.environ.__setitem__("X0X_FIRMWARE_DIR", old_fw)

        # the FM-1's side: said, and nothing flashed, nothing kept
        for ident_, kw, words in (
                ("FM-1_8010600", {"present": False}, "FM-1 not found"),
                ("FM-1_9001008", {}, "X0X's own release"),
                ("FM-1_700", {}, "not X0X"),
                ("FM-1_8010300", {}, "before 1.4"),
                ("FM-1_8010700", {}, "already runs FM-1_8010700"),
                ("FM-1_8010600", {"playing": True, "unsaved": True}, "stop the TR-8S"),
                ("FM-1_8010600", {"unsaved": True}, "last save failed"),
                ("FM-1_8010600", {"loader": True}, "update loader")):
            setdev(identity=ident_, **kw)
            snap = state()
            r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
            check(r["result"]["isError"] and words in said(r) and not flashes() and state() == snap and not before(),
                  f"fm1_flash with the FM-1 {ident_} {kw or ''}: {words}; nothing flashed, no backup kept")
            if words == "FM-1 not found":
                check("DOREMiDi hub" in said(r) and "plugged into this Mac" in said(r) and "IAC Driver Bus 1" in said(r),
                      "... the hub, the Mac and the ports it saw")
            if words == "update loader":
                check("fm1_install.py" in said(r) and str(FW.resolve() / "vbrig-1.7.fwsc") in said(r) and "cannot take a backup" in said(r)
                      and "to finish the flash that was cut off, give it that package; to end on this one" in said(r),
                      "... and the command that finishes the update, on the package asked for, and says which package it writes")

        fm1_state_real = x0x_mcp.fm1_state
        taken = []
        real_cli = x0x_mcp.fm1_cli
        x0x_mcp.fm1_cli = lambda script, a_, *rest: taken.append((script, a_)) or (0, "")
        try:
            x0x_mcp.fm1_take(td / "never.x0b", "t", port="Felucca")
        except x0x_mcp.ToolError:
            pass
        finally:
            x0x_mcp.fm1_cli = real_cli
        check(taken and taken[0][1][-2:] == ["--port", "Felucca"], "the backup before a flash is taken from the port that was identified")

        # a good flash, the data format the same: 1.6 -> 1.7
        setdev(identity="FM-1_8010600")
        (dev / "calls.log").unlink(missing_ok=True)
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        t = said(r)
        bk = before()
        check(not r["result"]["isError"] and "old id FM-1_8010600 -> new id FM-1_8010700 [running]" in t
              and sha(pk["vbrig-1.7.fwsc"]) in t and "data format 2 stays" in t and "DATA FORMAT CHANGES" not in t, "fm1_flash: old id, new id, the sha256; the format stays")
        check("way back: fm1_flash package=vbrig-1.6.fwsc confirm=FM-1_8010600" in t, "... and the way-back package, with its call")
        check(len(bk) == 1 and bk[0].name.startswith("before-flash-FM-1_8010600-") and str(bk[0]) in t
              and bk[0].read_bytes() == base.read_bytes() and image() == base.read_bytes(),
              "... the project backed up before, byte for byte; the FM-1's project is as it was")
        check(len(flashes()) == 1 and "/build/mcp/fm1_flash-" in flashes()[0] and calls().index(flashes()[0]) > 0
              and calls()[0].startswith("fm1_install --info") and any(c.startswith("x0x_backup ") for c in calls()[:calls().index(flashes()[0])]),
              "... identified, backed up, then flashed from the copy that was hashed")
        check(json.loads((dev / "device.json").read_text())["identity"] == "FM-1_8010700"
              and "FM-1_8010700 [running]" in said(call("fm1_identify", {})), "... and the FM-1 says the new identity afterwards")
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        check(r["result"]["isError"] and "already runs" in said(r), "the same package again: it already runs it")
        # no package for the old id: said
        setdev(identity="FM-1_8010701")
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        check(not r["result"]["isError"] and "way back: no package for FM-1_8010701" in said(r), "the way back that is not in the directory is said")

        # the data format changes: 1.4.1 (format 1) -> 1.7 (format 2)
        img1 = x0x_backup.build([(o, struct.pack("<I", 1) + d[4:]) if o != 0 and d else (o, d) for o, d in objs0], flags0)
        (dev / "image.x0b").write_bytes(img1)
        setdev(identity="FM-1_8010401")
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        t, bk = said(r), newest()
        check(not r["result"]["isError"] and "old id FM-1_8010401 -> new id FM-1_8010700" in t and "DATA FORMAT CHANGES, 1 -> 2" in t
              and "will not restore across formats" in t and "song file rebuilds" in t and "fm1_restore song=" in t
              and bk.read_bytes() == img1 and "way back: fm1_flash package=vbrig-1.4.1.fwsc confirm=FM-1_8010401" in t,
              "fm1_flash across data formats says the project does not restore across them, the song file rebuilds it; the way back")
        r = call("fm1_restore", {"x0b": str(bk)})
        check(r["result"]["isError"] and "data format 1" in said(r) and "Nothing was sent" in said(r),
              "... and fm1_restore does refuse that backup on the new firmware")
        # (the FM-1 holds the old project until SAVE: a backup of it is refused, so is the flash back)
        nb = len(before())
        r = call("fm1_flash", {"package": "vbrig-1.4.1.fwsc", "confirm": "FM-1_8010401"})
        check(r["result"]["isError"] and "SAVE" in said(r) and len(before()) == nb and "no before-flash backup was kept" in said(r) and len(flashes()) == 3 and json.loads((dev / "device.json").read_text())["identity"] == "FM-1_8010700",
              "going back before SAVE: the backup the FM-1 gives is of a project it does not load, so the flash is not made")
        (dev / "image.x0b").write_bytes(base.read_bytes())          # (saved: the FM-1's project is in format 2)
        r = call("fm1_flash", {"package": "vbrig-1.4.1.fwsc", "confirm": "FM-1_8010401"})
        check(not r["result"]["isError"] and "DATA FORMAT CHANGES, 2 -> 1" in said(r)
              and "old id FM-1_8010700 -> new id FM-1_8010401" in said(r) and "way back: fm1_flash package=vbrig-1.7.fwsc" in said(r),
              "the way back, after SAVE: flashed, the format change said the other way")

        # the installer's exit 5 (the loader does not appear) is not "playing"; a stop before the loader is not a loader
        (dev / "image.x0b").write_bytes(base.read_bytes())
        setdev(identity="FM-1_8010600", flash="noloader")
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        t = said(r)
        check(r["result"]["isError"] and "NOT finished" in t and "Felucca update loader" in t and "fm1_install.py" in t
              and "stop the TR-8S" not in t and "playing" not in t and "the project's backup from before is kept" in t.lower(),
              "the loader that does not appear (installer exit 5): NOT finished, the update loader and the command, not 'playing'")
        ff = lambda rc, said_, **kw: x0x_mcp.flash_failed(rc, said_, Path("/fw/p.fwsc"), Path("/bk/b.x0b"), **kw)
        x0x_mcp.fm1_state = lambda: "the FM-1 now: (test)"
        t = ff(4, "starting the update on FM-1_8010600\nerror: the device asked for 0x9000+512, outside the package")
        check("nothing was written" in t and "Felucca update loader" not in t and "Run fm1_flash again" in t,
              "a bad request while the running firmware checks: nothing written, not the update loader")
        t = ff(4, "starting the update on FM-1_8010600\nswitching to update mode\nwriting  6%\nerror: lost")
        check("stays in the Felucca update loader" in t and "/fw/p.fwsc" in t, "a stop in the write: the update loader and the command")
        t = ff(5, "switching to update mode\nwriting 100%\nrestarting\nerror: the FM-1 did not come back: power-cycle it")
        check("did not come back: power-cycle it" in t and "Felucca update loader" not in t, "no restart after the write: power-cycle")
        t = ff(-1, "starting\nchecking the package (1 reads)\x1b[K\rchecking the package (2 reads)\x1b[K\nswitching to update mode\r\nwriting  57%\x1b[K", stopped=900)
        check("ran past 900 s and was stopped" in t and "Felucca update loader" in t and "\x1b" not in t and "\r" not in t
              and t.count("writing") == 1 and "(1 reads)" not in t, "a timeout: the installer's own output, cleaned, and the way to finish")
        x0x_mcp.fm1_state = fm1_state_real

        # a flash cut in the middle of the write: the FM-1 stays in the update loader, and what to run is said
        (dev / "image.x0b").write_bytes(base.read_bytes())
        setdev(identity="FM-1_8010600", flash="cut")
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        t = said(r)
        check(r["result"]["isError"] and "NOT finished" in t and "Felucca update loader" in t
              and "update loader (update not finished)" in t and "the FM-1 now: ota-FM-1_8010600 [update loader" in t and "\r" not in t and "\x1b" not in t
              and t.count("writing") == 1
              and f"{midipy} {ROOT}/tools/fm1_install.py {FW.resolve()}/vbrig-1.7.fwsc" in t and "fm1_rescue.sh" in t
              and str(newest()) in t and json.loads((dev / "device.json").read_text())["loader"] is True,
              "a flash cut in the write: NOT finished, the update loader, the command that finishes it, the rescue, the backup kept")
        nf = len(flashes())
        r = call("fm1_flash", {"package": "vbrig-1.7.fwsc", "confirm": "FM-1_8010700"})
        check(r["result"]["isError"] and "update loader" in said(r) and "cannot take a backup" in said(r)
              and len(flashes()) == nf, "fm1_flash on an FM-1 left in the loader: refused, the command is given")
        q = subprocess.run([str(midipy), str(ROOT / "tools" / "fm1_install.py"), str(FW / "vbrig-1.7.fwsc"), "--yes"],
                           env=dict(os.environ, X0X_FAKE_FM1=str(dev)), capture_output=True, text=True, timeout=60)
        check(q.returncode == 0 and "done: the FM-1 runs FM-1_8010700" in q.stdout
              and json.loads((dev / "device.json").read_text())["identity"] == "FM-1_8010700", "... and that command finishes the update")
        for f_ in (FW / "vbrig-inbuild.fwsc", tgt):
            f_.unlink(missing_ok=True)

        old = os.environ.get("X0X_MIDI_PYTHON")
        os.environ["X0X_MIDI_PYTHON"] = str(td / "no-such-python")
        try:
            x0x_mcp.t_fm1_identify({})
            check(False, "a Python that does not exist is the tool's failure, naming X0X_MIDI_PYTHON")
        except x0x_mcp.ToolError as ex:
            check("X0X_MIDI_PYTHON" in str(ex) and "cannot run" in str(ex), "a Python that does not exist is the tool's failure, naming X0X_MIDI_PYTHON")
        finally:
            os.environ.pop("X0X_MIDI_PYTHON") if old is None else os.environ.__setitem__("X0X_MIDI_PYTHON", old)

        p.stdin.close()
        p.wait(timeout=10)
        p = subprocess.Popen([sys.executable, str(ROOT / "tools" / "x0x_mcp.py")], cwd=ROOT, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

    # .mcp.json starts the server from any directory of the repo
    cfg = json.loads((ROOT / ".mcp.json").read_text())["mcpServers"]["x0x"]
    for sub in ("firmware", "host"):
        q = subprocess.run([cfg["command"]] + cfg["args"], cwd=ROOT / sub, capture_output=True, text=True,
                           input='{"jsonrpc":"2.0","id":1,"method":"ping"}\n', timeout=30)
        check('"result": {}' in q.stdout, f".mcp.json starts the server from {sub}/")
finally:
    p.stdin.close()
    p.wait(timeout=10)
    shutil.rmtree(stand, ignore_errors=True)
    err = p.stderr.read()
    if err.strip():
        print("server stderr:\n" + err)

print("mcp: all ok" if not fails else f"mcp: {len(fails)} failed")
sys.exit(1 if fails else 0)
