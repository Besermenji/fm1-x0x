#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""X0X MCP server: builds, tests, simulator runs, song files and listening as tools for Claude Code.

JSON-RPC 2.0 over stdio, one JSON object per line. Standard library only. stdout carries protocol and nothing
else; logs go to stderr. No tool here reaches an FM-1: they build, test, run the host simulator, read and write
files and play a WAV on this machine (a song's backup is put on the FM-1 by hand, with tools/x0x_backup.py).

  python3 tools/x0x_mcp.py            (registered by .mcp.json)
"""
import array
import atexit
import base64
import fnmatch
import json
import math
import os
import re
import signal
import subprocess
import sys
import time
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import x0x_backup  # noqa: E402
import x0x_song  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
OUT_ROOT = ROOT / "build" / "mcp"
HOST = ROOT / "build" / "host" / "x0x_host"
DEFAULT_PROTOCOL = "2025-06-18"
TIMEOUT = {"host": 300, "firmware": 1800, "tests": 1200, "script": 600, "fm1": 60, "fm1_backup": 120,
           "fm1_restore": 240}


def log(*a):
    print("x0x_mcp:", *a, file=sys.stderr, flush=True)


class ToolError(Exception):
    """The tool ran and failed: reported as isError content, not as a protocol error."""


class ArgError(Exception):
    """Bad arguments: a JSON-RPC -32602."""


# ------------------------------------------------------------------ helpers ---
def tail(text, n):
    lines = text.splitlines()
    if len(lines) <= n:
        return "\n".join(lines)
    return "\n".join([f"... ({len(lines) - n} earlier lines left out)"] + lines[-n:])


def run(cmd, timeout, env=None):
    """Run cmd in ROOT; returns (returncode, stdout+stderr text). A timeout is a ToolError."""
    e = dict(os.environ)
    if env:
        e.update(env)
    # its own process group: on a timeout the whole tree goes (a build's compilers, docker), not just the shell
    p = subprocess.Popen(cmd, cwd=ROOT, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, start_new_session=True)
    try:
        out, _ = p.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(p.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        out, _ = p.communicate()
        raise ToolError(f"timed out after {timeout} s: {' '.join(cmd)}\n" + tail(out.decode("utf-8", "replace"), 20))
    return p.returncode, out.decode("utf-8", "replace")


def new_outdir(tool):
    d = OUT_ROOT / f"{tool}-{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}-{int(time.time() * 1000) % 1000:03d}"
    d.mkdir(parents=True, exist_ok=True)
    return d


def text(s):
    return {"type": "text", "text": s}


def reject_unknown(args, allowed):
    extra = sorted(set(args) - set(allowed))
    if extra:
        raise ArgError(f"unknown argument(s): {', '.join(extra)}")


def check_str(args, name, required=False):
    v = args.get(name)
    if v is None:
        if required:
            raise ArgError(f"{name} is required")
        return None
    if not isinstance(v, str) or not v.strip():
        raise ArgError(f"{name} must be a non-empty string")
    return v


# -------------------------------------------------------------------- tools ---
def t_build_host(args):
    reject_unknown(args, [])
    rc, out = run(["sh", "host/build_host.sh"], TIMEOUT["host"])
    if rc:
        raise ToolError("host build failed:\n" + tail(out, 40))
    return [text("host build ok: build/host/x0x_host\n" + tail(out, 5))]


def t_build_firmware(args):
    reject_unknown(args, ["release"])
    rel = check_str(args, "release")
    cmd = ["./build.sh"]
    if rel:
        if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._-]*", rel):
            raise ArgError("release must look like 1.6 or 0.1-beta")
        cmd += ["--release", rel]
    rc, out = run(cmd, TIMEOUT["firmware"], {"PYTHON": os.environ.get("PYTHON") or "python3"})
    if rc:
        raise ToolError("firmware build failed:\n" + tail(out, 40))
    summary = [ln for ln in out.splitlines() if re.search(r"\bimage \d+ B\b", ln)]
    msg = "firmware build ok\n" + ("\n".join(summary) if summary else tail(out, 10))
    if rel:
        pkg = ROOT / "build" / f"x0x-{rel}.fwsc"
        msg += f"\npackage: {pkg.relative_to(ROOT)}" + ("" if pkg.exists() else " (not found)")
    return [text(msg)]


def parse_runner(out, hide_ok=()):
    """(ok, fail, skip, failed names) from tests/run_tests.sh's own lines: exactly two spaces, then ok|FAIL|skip.
    The log tail it echoes under a FAIL is indented further, so a test's own 'ok' / 'FAIL' lines don't count.
    An ok of a name in hide_ok is left out (host-build, which a filtered run does for what it chose)."""
    ok = fail = skip = 0
    failed = []
    for ln in out.splitlines():
        m = re.match(r"  (ok|FAIL|skip)\s+(\S+)", ln)
        if not m:
            continue
        if m.group(1) == "ok":
            ok += m.group(2) not in hide_ok
        elif m.group(1) == "FAIL":
            fail += 1
            failed.append(m.group(2))
        else:
            skip += 1
    return ok, fail, skip, failed


def t_run_tests(args):
    reject_unknown(args, ["only"])
    only = check_str(args, "only")
    env = {}
    if only:
        if not re.fullmatch(r"[0-9A-Za-z_*?.\[\]-]+", only):
            raise ArgError("only is a shell glob of test names, e.g. scenario-stab*")
        env["X0X_TESTS"] = only
    rc, out = run(["sh", "tests/run_tests.sh"], TIMEOUT["tests"], env)
    # a filtered run builds the simulator for what it chose; that is not one of them unless the filter names it
    hide = ("host-build",) if only and not fnmatch.fnmatchcase("host-build", only) else ()
    ok, fail, skip, failed = parse_runner(out, hide)
    msg = f"tests: {ok} ok, {fail} failed, {skip} skipped" + (f" (only {only})" if only else "")
    for name in failed:
        lg = ROOT / "build" / "host" / f"{name}.log"
        msg += f"\n\n--- {name} ({lg.relative_to(ROOT)}) ---\n"
        msg += tail(lg.read_text("utf-8", "replace"), 30) if lg.exists() else "(no log)"
    if only and ok + fail + skip == 0:
        raise ToolError(msg + f"\n\nno test matches {only!r}")
    if rc and not failed:
        msg += "\n\nthe runner failed without a FAIL line:\n" + tail(out, 30)
    if rc:
        raise ToolError(msg)
    return [text(msg)]


def t_list_scenarios(args):
    reject_unknown(args, [])
    rows = []
    for p in sorted((ROOT / "tests" / "scenarios").glob("*.x0x")):
        first = ""
        for ln in p.read_text("utf-8", "replace").splitlines():
            if ln.startswith("#"):
                first = ln.lstrip("# ").strip()
                break
        rows.append(f"{p.stem}: {first}")
    return [text("\n".join(rows))]


def repo_path(v):
    """A path argument: relative ones are in the repository."""
    p = Path(v).expanduser()
    return p if p.is_absolute() else ROOT / p


def script_source(args):
    """(script text, label) from exactly one of script, path, scenario."""
    given = [k for k in ("script", "path", "scenario") if args.get(k) is not None]
    if len(given) != 1:
        raise ArgError("give exactly one of script, path, scenario")
    k = given[0]
    v = check_str(args, k)
    if k == "script":
        return v if v.endswith("\n") else v + "\n", "script"
    if k == "scenario":
        if not re.fullmatch(r"[0-9A-Za-z_-]+", v):
            raise ArgError("scenario is a name from list_scenarios")
        p = ROOT / "tests" / "scenarios" / f"{v}.x0x"
        if not p.is_file():
            raise ArgError(f"no scenario {v} (see list_scenarios)")
        return p.read_text("utf-8"), v
    p = repo_path(v)
    if not p.is_file():
        raise ArgError(f"no such script file: {v}")
    return p.read_text("utf-8"), p.stem


def host_stale():
    """True when the simulator is missing or older than a source it is built from."""
    if not HOST.exists():
        return True
    t = HOST.stat().st_mtime
    srcs = [ROOT / "host", ROOT / "firmware", ROOT / "web" / "words"]
    files = list((ROOT / "tools").glob("gen_*.py"))
    for d in srcs:
        for base, dirs, names in os.walk(d):
            dirs[:] = [x for x in dirs if x != "__pycache__"]
            files += [Path(base) / n for n in names]
    return any(f.stat().st_mtime > t for f in files if f.exists())


def ensure_host():
    """The simulator the script runs on is built from the sources as they are now."""
    if host_stale():
        rc, out = run(["sh", "host/build_host.sh"], TIMEOUT["host"])
        if rc:
            raise ToolError("host build failed:\n" + tail(out, 40))


def host_path(outdir, name):
    """Where the simulator puts FILE: "%s/%s" of the output directory and the name, so an absolute name
    goes below the directory too (and is not written there at all: its directories are missing)."""
    return Path(str(outdir) + "/" + name)


def script_files(src, outdir):
    """The wav and shot files a script names (in order), as the simulator would write them in outdir."""
    wavs, shots = [], []
    for ln in src.splitlines():
        w = ln.split()
        if len(w) >= 2 and not ln.lstrip().startswith("#"):
            if w[0] == "wav":
                wavs.append(host_path(outdir, w[1]))
            elif w[0] == "shot":
                shots.append(host_path(outdir, w[1]))
    return wavs, shots


def wav_stats(path):
    """(frames, channels, rate, peak dBFS, RMS dBFS) of a 16-bit WAV."""
    with wave.open(str(path), "rb") as w:
        if w.getsampwidth() != 2:
            raise ToolError(f"{path.name}: not 16-bit")
        ch, frames, rate = w.getnchannels(), w.getnframes(), w.getframerate()
        a = array.array("h")
        a.frombytes(w.readframes(frames))
        if sys.byteorder == "big":
            a.byteswap()
    if not a:
        return frames, ch, rate, float("-inf"), float("-inf")
    pk = max(max(a), -min(a)) / 32768.0
    rms = math.sqrt(sum(x * x for x in a) / len(a)) / 32768.0
    db = lambda v: 20 * math.log10(v) if v > 0 else float("-inf")
    return frames, ch, rate, db(pk), db(rms)


def simulate(src, label, tool):
    ensure_host()
    outdir = new_outdir(tool)
    sp = outdir / "script.x0x"
    sp.write_text(src, "utf-8")
    rc, out = run([str(HOST), str(sp), str(outdir)], TIMEOUT["script"])
    return outdir, rc, out


def t_run_script(args):
    reject_unknown(args, ["script", "path", "scenario"])
    src, label = script_source(args)
    outdir, rc, out = simulate(src, label, "run_script")
    items = []
    said = [ln for ln in out.splitlines() if ln.startswith("said")]
    head = f"{label}: simulator exit {rc}  (files in {outdir.relative_to(ROOT)}/)"
    parts = [head, "", "stdout:", tail(out, 200)]
    if said:
        parts += ["", "said:"] + said
    mo = outdir / "midi_out.txt"
    if mo.exists() and mo.stat().st_size:
        parts += ["", "midi_out.txt:", tail(mo.read_text("utf-8", "replace"), 40)]
    wavs, shots = script_files(src, outdir)
    seen = []
    for w in wavs:
        if w in seen or not w.exists():
            continue
        seen.append(w)
        fr, ch, rate, pk, rms = wav_stats(w)
        parts.append(f"\nwav {w.relative_to(ROOT)}: {fr} frames, {ch} ch, {fr / rate:.2f} s, "
                     f"peak {pk:.1f} dBFS, RMS {rms:.1f} dBFS")
    items.append(text("\n".join(parts)))
    last = next((s for s in reversed(shots) if s.exists()), None)
    if last:
        items.append({"type": "image", "data": base64.b64encode(last.read_bytes()).decode("ascii"),
                      "mimeType": "image/png"})
    if rc:
        # keep the text, mark the call failed
        raise ToolError("\n".join(i["text"] for i in items if i["type"] == "text"))
    return items


def read_wav(path):
    with wave.open(str(path), "rb") as w:
        return w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes(), w.readframes(w.getnframes())


def t_compare_render(args):
    reject_unknown(args, ["script", "path", "reference_wav"])
    ref = check_str(args, "reference_wav", True)
    refp = repo_path(ref)
    if not refp.is_file():
        raise ArgError(f"no such reference: {ref}")
    src, label = script_source({k: v for k, v in args.items() if k != "reference_wav"})
    if not script_files(src, Path("."))[0]:
        raise ArgError("the script has no 'wav FILE' line to compare")
    src = "load 0\n" + src      # the overload guard reads this Mac's own render time: pin it first
    outdir, rc, out = simulate(src, label, "compare_render")
    if rc:
        raise ToolError(f"simulator exit {rc}:\n" + tail(out, 40))
    mine = script_files(src, outdir)[0][0]
    if not mine.exists():
        raise ToolError(f"the script wrote no {mine.name}")
    a, b = read_wav(mine), read_wav(refp)
    pre = f"{label} -> {mine.relative_to(ROOT)} vs {refp.name}: "
    if a[:3] != b[:3]:
        return [text(pre + f"DIFFERENT FORMAT: this {a[0]} ch {a[1] * 8} bit {a[2]} Hz, reference {b[0]} ch "
                           f"{b[1] * 8} bit {b[2]} Hz")]
    if a[4] == b[4]:
        return [text(pre + f"identical, bit for bit ({a[3]} frames)")]
    ch, w = a[0], a[1]
    fsz = ch * w
    n = min(len(a[4]), len(b[4]))
    i = next((k for k in range(n) if a[4][k] != b[4][k]), n)
    frame, c = i // fsz, (i % fsz) // w
    if i == n:
        return [text(pre + f"same for the first {n // fsz} frames, then LENGTH differs: this {a[3]} frames, "
                           f"reference {b[3]}")]
    s = lambda d: int.from_bytes(d[frame * fsz + c * w: frame * fsz + (c + 1) * w], "little", signed=True)
    return [text(pre + f"DIFFERENT: first differing sample at frame {frame} ({frame / a[2] * 1000:.2f} ms), "
                       f"channel {c}: this {s(a[4])}, reference {s(b[4])}; lengths {a[3]} / {b[3]} frames")]


# --------------------------------------------------------------- song files ---
def check_type(args, name, kind, required=False):
    v = args.get(name)
    if v is None:
        if required:
            raise ArgError(f"{name} is required")
        return None
    if not isinstance(v, kind) or (kind is int and isinstance(v, bool)):
        raise ArgError(f"{name} must be {'an integer' if kind is int else 'true or false'}")
    return v


def file_arg(args, name, required=True, there=True):
    v = check_str(args, name, required)
    if v is None:
        return None
    p = repo_path(v)
    if there and not p.is_file():
        raise ArgError(f"no such file: {v}")
    return p


def song_call(fn):
    """FN() on a simulator built from the sources as they are; what the song tools refuse is the tool's failure."""
    ensure_host()
    try:
        return [text(fn())]
    except (x0x_song.SongError, OSError, UnicodeDecodeError) as e:
        raise ToolError(str(e)) from None


def t_song_build(args):
    reject_unknown(args, ["song", "out", "base", "overwrite"])
    song, out = file_arg(args, "song"), file_arg(args, "out", there=False)
    base, over = file_arg(args, "base", False), check_type(args, "overwrite", bool)
    return song_call(lambda: x0x_song.build(x0x_song.parse(song.read_text("utf-8"), song.name), out, base, bool(over)))


def t_song_import(args):
    reject_unknown(args, ["x0b", "out", "base", "overwrite"])
    x0b, out = file_arg(args, "x0b"), file_arg(args, "out", there=False)
    base, over = file_arg(args, "base", False), check_type(args, "overwrite", bool)
    return song_call(lambda: x0x_song.import_file(x0b, out, base, bool(over)))


def t_song_show(args):
    reject_unknown(args, ["path", "pattern", "base"])
    path, base = file_arg(args, "path"), file_arg(args, "base", False)
    pattern = check_type(args, "pattern", int)
    return song_call(lambda: x0x_song.show(path, pattern, base))


def t_line_write(args):
    reject_unknown(args, ["song", "pattern", "part", "chart", "rate", "transpose"])
    song = file_arg(args, "song", there=False)
    pattern, tr = check_type(args, "pattern", int, True), check_type(args, "transpose", int)
    part, chart = check_str(args, "part", True), check_str(args, "chart", True)
    rate = check_str(args, "rate")
    return song_call(lambda: x0x_song.line_write(song, pattern, part, chart, rate, tr))


def t_sound_set(args):
    reject_unknown(args, ["song", "part", "name", "value"])
    song = file_arg(args, "song", there=False)
    part, name = check_str(args, "part", True), check_str(args, "name", True)
    value = args.get("value")
    if not isinstance(value, int) or isinstance(value, bool):       # (a knob's number, or a switch's label)
        value = check_str(args, "value", True)
    return song_call(lambda: x0x_song.sound_set(song, part, name, value))


def t_fx_set(args):
    reject_unknown(args, ["song", "section", "name", "value"])
    song = file_arg(args, "song", there=False)
    section, name = check_str(args, "section", True), check_str(args, "name", True)
    value = args.get("value")
    if not isinstance(value, int) or isinstance(value, bool):       # (a knob's number, or a switch's label)
        value = check_str(args, "value", True)
    return song_call(lambda: x0x_song.fx_set(song, section, name, value))


def t_fx_params(args):
    reject_unknown(args, ["path", "base"])
    path, base = file_arg(args, "path", False), file_arg(args, "base", False)
    return song_call(lambda: x0x_song.fx_params(path, base))


# --------------------------------------------------------------------- the FM-1 ---
BACKUPS = Path(os.environ.get("X0X_BACKUPS") or ROOT / "build" / "backups")      # (X0X_BACKUPS: the tests' own directory)
NO_FM1 = ("FM-1 not found. In the rig its USB sits on the DOREMiDi hub; for these sessions it has to be plugged into "
          "this Mac (a data cable, nothing else holding the port).")
STOP_IT = "the FM-1 is playing: stop the TR-8S (its start/stop reaches the FM-1), then call this again"


def midi_python():
    return os.environ.get("X0X_MIDI_PYTHON") or "python3"


def fm1_cli(script, args, timeout, what):
    """tools/SCRIPT run on the Python with mido -> (returncode, its output). The FM-1 not found, a missing mido and a
    playing FM-1 are the tool's failure in words, with nothing changed."""
    py = midi_python()
    try:
        rc, out = run([py, str(ROOT / "tools" / script)] + args, timeout)
    except OSError as e:
        raise ToolError(f"{what}: cannot run {py} (X0X_MIDI_PYTHON, default python3): {e.strerror or e}. Set it to a "
                        f"Python with mido and python-rtmidi, in the env block of the user settings or the shell, and "
                        f"reconnect this server (/mcp)") from None
    if "needs mido" in out:
        raise ToolError(f"{what}: {py} has no mido: set X0X_MIDI_PYTHON to a Python with mido and python-rtmidi "
                        f"(pip install mido python-rtmidi), in the env block of the user settings or the shell, and "
                        f"reconnect this server (/mcp)")
    if rc == 3:
        raise ToolError(f"{what}: {NO_FM1}\n" + tail(out, 6))
    if rc == x0x_backup.EXIT["playing"]:
        raise ToolError(f"{what}: {STOP_IT}. Nothing changed.")
    return rc, out


def fm1_identity(what):
    """(identity text, mode, port) of the FM-1 on the Mac, by fm1_install.py --info (writes nothing)."""
    rc, out = fm1_cli("fm1_install.py", ["--info"], TIMEOUT["fm1"], what)
    m = re.search(r"^(\S+)\s+\[([^\]]*)\]\s+port: (.*)$", out, re.M)
    if rc or not m:
        raise ToolError(f"{what}: could not identify the FM-1 (exit {rc}):\n" + tail(out, 10))
    return m[1], m[2], m[3].strip()


def fm1_format_note(ident, mode, want):
    """(ok, words): can a project in data format WANT be restored on the FM-1 that says it is IDENT."""
    if mode != "running":
        return False, f"it is in {mode}: finish the update first (tools/fm1_install.py)"
    if ident.startswith(x0x_backup.STOCK):
        return False, f"it runs {ident}, X0X's own release: its backups are another tool's"
    v = x0x_backup.version_of(ident)
    if v is None:
        return False, (f"it runs {ident}, not a release of ours (FM-1_8XXYYZZ): its data format is not known, "
                       f"install a release first")
    have = x0x_backup.format_of(v)
    if have is None:
        return False, f"it runs X0X {x0x_backup.vtext(v)}, before 1.4: another backup format"
    if have != want:
        return False, (f"it runs X0X {x0x_backup.vtext(v)}, data format {have}; this is in data format {want} "
                       f"(a restore of the other would give an empty project)")
    return True, f"X0X {x0x_backup.vtext(v)}, data format {have}: a project in data format {want} restores on it"


def t_fm1_identify(args):
    reject_unknown(args, [])
    ident, mode, port = fm1_identity("fm1_identify")
    try:
        _, note = fm1_format_note(ident, mode, x0x_song.data_format())
    except (x0x_song.SongError, OSError) as e:
        note = str(e)
    return [text(f"{ident} [{mode}] on port {port}\nsongs built here: {note}\n(asked through {midi_python()}. This "
                 f"cannot tell whether the FM-1 is playing: a backup or a restore says so)")]


def fm1_take(out, what, keep=True):
    """Back the FM-1 up to OUT (a Path) -> the CLI's words. A backup taken while the FM-1 had changes it had not saved
    (it plays, or its last save failed) lacks them: that is the tool's failure, and the file is kept only with KEEP."""
    rc, said = fm1_cli("x0x_backup.py", ["backup", str(out)], TIMEOUT["fm1_backup"], what)
    if rc not in (0, 1):                  # (1: written, but the FM-1 holds a project its own firmware does not load)
        raise ToolError(f"{what}: the backup failed (exit {rc}), nothing written:\n" + tail(said, 12))
    try:
        flags = x0x_backup.parse(out.read_bytes())[0]
    except (OSError, x0x_backup.BackupError) as e:
        raise ToolError(f"{what}: the file written is not a backup ({e}):\n" + tail(said, 8)) from None
    if flags & 1:
        if not keep:
            out.unlink(missing_ok=True)
        raise ToolError(f"{what}: the FM-1 has changes it has not saved, which a backup lacks: it is playing (stop the "
                        f"TR-8S), or its last save failed (press SAVE on the FM-1 and check that it saved; MEMORY FULL "
                        f"means the project is too big). " + (f"{out} is kept, without them." if keep else
                                                              "Nothing was kept or sent.") + " Then call this again.")
    if rc:
        raise ToolError(f"{what}: {out} is written, but:\n" + tail(said, 12))
    return said


def t_fm1_backup(args):
    reject_unknown(args, ["out", "overwrite"])
    out, over = file_arg(args, "out", there=False), check_type(args, "overwrite", bool)
    try:
        x0x_song._check_out(out, ".x0b", bool(over))
    except x0x_song.SongError as e:
        raise ToolError(str(e)) from None
    said = fm1_take(out, "fm1_backup")
    return [text(tail(said, 8) + f"\nsong_import turns {out.name} into a song file (base: the factory project, or an "
                                 f"earlier backup of this FM-1)")]


def t_fm1_restore(args):
    reject_unknown(args, ["song", "x0b"])
    is_song = args.get("song") is not None
    if is_song == (args.get("x0b") is not None):
        raise ArgError("give exactly one of song, x0b")
    src = file_arg(args, "song" if is_song else "x0b")
    what = "fm1_restore"
    # 1. what is to go on, checked before any MIDI
    try:
        if is_song:
            sg = x0x_song.parse(src.read_text("utf-8"), src.name)
            ensure_host()
            want = x0x_song.data_format()
        else:
            objs = x0x_backup.parse(src.read_bytes())[1]
            why = x0x_backup.unusable(objs)
            fmts = x0x_backup.data_formats(objs)
            if why or len(fmts) != 1:
                raise ToolError(f"{src}: {why or 'no sounds or patterns in it'}")
            want = fmts[0]
    except (x0x_song.SongError, x0x_backup.BackupError, OSError, UnicodeDecodeError) as e:
        raise ToolError(str(e)) from None
    # 2. who is on the Mac, and whether this goes on it
    ident, mode, port = fm1_identity(what)
    good, note = fm1_format_note(ident, mode, want)
    if not good:
        raise ToolError(f"{what}: {ident} on {port}: {note}. Nothing was sent.")
    # 3. the way back, before anything is built on it
    BACKUPS.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    k = 1
    while (BACKUPS / f"way-back-{stamp}.x0b").exists() or (BACKUPS / f"{src.stem}-on-{stamp}.x0b").exists():
        k += 1                                         # (two within a second: neither file is ever replaced)
        stamp = time.strftime("%Y%m%d-%H%M%S") + f"-{k}"
    way = BACKUPS / f"way-back-{stamp}.x0b"
    fm1_take(way, what, keep=False)                    # (one that lacks unsaved changes is no way back: not kept)
    parts = [f"{ident} on {port}: {note}", f"way back: {way}"]
    # 4. the song on the FM-1's own project, so its GLO, PC map and motion stay
    if is_song:
        built = BACKUPS / f"{src.stem}-on-{stamp}.x0b"
        try:
            parts.append(x0x_song.build(sg, built, way))
        except (x0x_song.SongError, OSError) as e:
            raise ToolError(f"{what}: {e}\nNothing was sent; the way-back backup is {way}") from None
    else:
        built = src
    # 5. restore: the FM-1 asks on its screen
    try:
        rc, said = fm1_cli("x0x_backup.py", ["restore", str(built), "--yes"], TIMEOUT["fm1_restore"], what)
    except ToolError as e:                             # (playing, not found, no mido: nothing was sent)
        if is_song:
            built.unlink(missing_ok=True)
        raise ToolError(f"{e}\nThe way-back backup, {way}, is kept.") from None
    if rc == 0:
        return [text("\n".join(parts + [f"restored: {built}", "the FM-1 loaded it again", f"to go back: fm1_restore "
                                                                                          f"x0b={way}"]))]
    if "answered no" in said:
        if is_song:
            built.unlink(missing_ok=True)
        raise ToolError(f"{what}: not restored: the FM-1 answered no (HOME, no answer within 60 s, or it started "
                        f"playing). Nothing changed. The way-back backup, {way}, is kept.")
    raise ToolError(f"{what}: not restored (exit {rc}):\n" + tail(said, 12) + f"\nthe way-back backup is {way}"
                    + (f"; {built} was built" if is_song else ""))


# ------------------------------------------------------------------- hearing ---
playing = None              # the player's process, while listen's WAV may still be playing


def check_list(args, name, kind):
    v = args.get(name)
    if v is None:
        return None
    if not isinstance(v, list) or any(not isinstance(x, kind) or isinstance(x, bool) for x in v):
        raise ArgError(f"{name} must be an array of {'integers' if kind is int else 'strings'}")
    return v


def check_settings(args, name):
    """{name: number or label}, or None."""
    v = args.get(name)
    if v is None:
        return None
    if not isinstance(v, dict) or any(not isinstance(x, (int, str)) or isinstance(x, bool) for x in v.values()):
        raise ArgError(f"{name} must be an object of names to numbers or labels")
    return v


def t_render(args):
    reject_unknown(args, ["song", "x0b", "base", "patterns", "rows", "bars", "tempo", "parts", "click", "fx", "master"])
    if (args.get("song") is None) == (args.get("x0b") is None):
        raise ArgError("give exactly one of song, x0b")
    src = file_arg(args, "song" if args.get("song") is not None else "x0b")
    base = file_arg(args, "base", False)
    patterns, parts = check_list(args, "patterns", int), check_list(args, "parts", str)
    rows, bars = args.get("rows"), check_type(args, "bars", int)
    if rows is not None and not isinstance(rows, int):
        rows = check_str(args, "rows")
    tempo = args.get("tempo")
    if tempo is not None and (not isinstance(tempo, (int, float)) or isinstance(tempo, bool)):
        raise ArgError("tempo must be a number")
    click = check_type(args, "click", bool)
    fx, master = check_settings(args, "fx"), check_settings(args, "master")

    def go():
        wav, notes = x0x_song.render(src, new_outdir("render"), base, patterns, rows, bars, tempo, parts, bool(click),
                                     fx, master)
        fr, _, rate, pk, rms = wav_stats(wav)
        out = [f"wav {wav.relative_to(ROOT)}: {fr / rate:.2f} s, peak {pk:.1f} dBFS, RMS {rms:.1f} dBFS"] + notes
        if pk < -60:
            out.append("SILENT: nothing in this render can be heard")
        return "\n".join(out)

    return song_call(go)


def stop_playing():
    """Stop listen's player; True if it was still playing."""
    global playing
    p, playing = playing, None
    if p is None or p.poll() is not None:
        return False
    try:
        os.killpg(p.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    p.wait()
    return True


def t_listen(args):
    global playing
    reject_unknown(args, ["wav"])
    wav = file_arg(args, "wav")
    if wav.suffix.lower() != ".wav":
        raise ArgError("wav is a .wav file")
    try:
        with wave.open(str(wav), "rb") as w:
            secs = w.getnframes() / w.getframerate()
    except (wave.Error, EOFError, OSError, ZeroDivisionError) as e:
        raise ToolError(f"{wav.name}: not a WAV this can read: {e}") from None
    player = os.environ.get("X0X_PLAYER") or "afplay"
    stopped = stop_playing()
    try:
        # stdout is the protocol's: the player gets none of the server's streams
        p = subprocess.Popen([player, str(wav)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL, start_new_session=True)
    except OSError as e:
        raise ToolError(f"cannot run {player} (macOS has afplay; elsewhere set X0X_PLAYER): {e}") from None
    try:
        rc = p.wait(0.2)                        # a player that cannot play says so at once
    except subprocess.TimeoutExpired:
        rc = 0
    if rc:
        raise ToolError(f"{player} exited {rc} on {wav.name}")
    playing = p
    return [text(f"playing {wav.name} ({secs:.1f} s)" + (", the one before stopped" if stopped else "")
                 + "; listen_stop stops it")]


def t_listen_stop(args):
    reject_unknown(args, [])
    return [text("stopped" if stop_playing() else "nothing was playing")]


def t_line_generate(args):
    names = ["root", "scale", "length", "octaves", "seed", "density", "accent", "slide"]
    reject_unknown(args, names)
    kw = {k: check_str(args, k) if k in ("root", "scale") else check_type(args, k, int) for k in names}

    def go():
        chart, seed = x0x_song.line_generate(**{k: v for k, v in kw.items() if v is not None})
        return f"seed {seed}: {chart}\nline_write(song, pattern, part, chart) puts it in a song"

    return song_call(go)


def obj(props, required=()):
    return {"type": "object", "properties": props, "required": list(required), "additionalProperties": False}


S = {"type": "string"}
I = {"type": "integer"}
B = {"type": "boolean"}
SETTINGS = {"type": "object", "additionalProperties": {"type": ["string", "integer"]}}
TOOLS = {
    "build_host": (t_build_host, "Build the host simulator (build/host/x0x_host).", obj({})),
    "build_firmware": (t_build_firmware,
                       "Build the firmware (./build.sh, needs Docker and the JieLi toolchain; PYTHON from the "
                       "environment). Returns the image / RAM / pool line, or the error tail. release (e.g. 1.6) "
                       "makes a release package.", obj({"release": S})),
    "run_tests": (t_run_tests,
                  "Run tests/run_tests.sh. only is a shell glob of test names (e.g. scenario-stab*). Returns "
                  "ok / failed / skipped counts and the tail of each failing log.", obj({"only": S})),
    "list_scenarios": (t_list_scenarios, "List tests/scenarios/*.x0x with their first comment line.", obj({})),
    "run_script": (t_run_script,
                   "Run a simulator script (give exactly one of script text, path, or scenario name). Returns "
                   "stdout, said lines, midi_out.txt, the last screenshot as an image and the WAVs' peak and "
                   "RMS. Files go to build/mcp/.", obj({"script": S, "path": S, "scenario": S})),
    "compare_render": (t_compare_render,
                       "Render a script (with 'load 0' put first) and compare its first WAV with reference_wav: "
                       "identical bit for bit, or the first differing sample.",
                       obj({"script": S, "path": S, "reference_wav": S}, ["reference_wav"])),
    "song_build": (t_song_build,
                   "Build a backup (.x0b the FM-1 restores) from a song file (.x0s, docs/SONGS.md), applied on base (a "
                   "backup; default: the factory project, whose settings, motion and the FX the song does not name a restore "
                   "then puts on the FM-1: give base=its backup to keep them). An existing out is refused without overwrite.",
                   obj({"song": S, "out": S, "base": S, "overwrite": B}, ["song", "out"])),
    "song_import": (t_song_import,
                    "Write a backup (.x0b) as a song file (.x0s): what differs from base (default: the factory "
                    "project). An existing out is refused without overwrite.",
                    obj({"x0b": S, "out": S, "base": S, "overwrite": B}, ["x0b", "out"])),
    "song_show": (t_song_show,
                  "Show a song file or a backup. With pattern (1-32): its five parts as a step grid, as they will "
                  "play. Without: what differs from base, as song text and grids.",
                  obj({"path": S, "pattern": I, "base": S}, ["path"])),
    "line_write": (t_line_write,
                   "Set a part's line in a pattern of a song file (made if it is not there), keeping its comments. "
                   "chart is a step chart (docs/SONGS.md), part 303A 303B STAB SUB or PAD. A refusal changes nothing.",
                   obj({"song": S, "pattern": I, "part": S, "chart": S, "rate": S, "transpose": I},
                       ["song", "pattern", "part", "chart"])),
    "sound_set": (t_sound_set,
                  "Set a sound param (its screen name, e.g. Cutoff; a number or a switch's label) in a song file. A "
                  "refusal changes nothing.",
                  obj({"song": S, "part": S, "name": S, "value": {"type": ["string", "integer"]}},
                      ["song", "part", "name", "value"])),
    "fx_set": (t_fx_set,
               "Set an FX or master param in a song file: section fx (REVERB DECAY, DELAY TIME, REV LOW CUT...) or "
               "master (DRIVE, COMP, THRESH... VOLUME); name as the screen shows it, or the end of only one name "
               "(DECAY); a number or a switch's label (TIME 1/8, RATIO 4:1, TAPE DIGI). COMP sets THRESH, RATIO and "
               "MAKEUP, so the line goes where it applies (the reply says when it moved one). A refusal changes "
               "nothing.",
               obj({"song": S, "section": {"type": "string", "enum": ["fx", "master"]}, "name": S,
                    "value": {"type": ["string", "integer"]}}, ["song", "section", "name", "value"])),
    "fx_params": (t_fx_params,
                  "List every FX and master param with its value, range or labels and the screen's readout: of a song "
                  "file (path, applied on base), a backup (path), or base / the factory project (no path).",
                  obj({"path": S, "base": S})),
    "fm1_identify": (t_fm1_identify,
                     "Ask the FM-1 on this Mac's USB who it is: its identity, mode and port, and whether songs built "
                     "here restore on it. Writes nothing; cannot tell whether it is playing. Runs on X0X_MIDI_PYTHON. "
                     "Claude Code asks first (permissions.ask).", obj({})),
    "fm1_backup": (t_fm1_backup,
                   "Back the FM-1 up to a file (.x0b, as tools/x0x_backup.py): its whole project. song_import turns it "
                   "into a song file. An existing out is refused without overwrite. If the FM-1 plays with changes not "
                   "saved, they are not in it and this says to stop the TR-8S. Claude Code asks first.",
                   obj({"out": S, "overwrite": B}, ["out"])),
    "fm1_restore": (t_fm1_restore,
                    "Put a song (or a backup, x0b) on the FM-1. It identifies the FM-1 and checks the data format, "
                    "backs it up to build/backups/way-back-TIME.x0b, builds the song on that backup (so GLO, the PC "
                    "map and motion stay), then restores: the FM-1 asks on its screen (SEL yes, HOME no). The FM-1 "
                    "must be stopped (stop the TR-8S). The reply names both files. Claude Code asks first.",
                    obj({"song": S, "x0b": S})),
    "render": (t_render,
               "Render a song file (song, applied on base) or a backup (x0b) to a WAV. Give patterns (each played bars "
               "bars, default 4) or rows of the song ('all', '3', '2-5'). parts keeps only those heard; click adds a "
               "metronome. fx and master ({\"REVERB DECAY\": 0, \"COMP\": 100}) set those params for this render "
               "only, after the song's own (the file is not changed). Returns the WAV's path, peak and RMS. At most "
               "128 bars.",
               obj({"song": S, "x0b": S, "base": S, "patterns": {"type": "array", "items": I},
                    "rows": {"type": ["string", "integer"]}, "bars": I, "tempo": {"type": "number"},
                    "parts": {"type": "array", "items": S}, "click": B, "fx": SETTINGS, "master": SETTINGS})),
    "listen": (t_listen, "Play a WAV on this machine's speakers (afplay) and return at once; it stops the one playing.",
               obj({"wav": S}, ["wav"])),
    "listen_stop": (t_listen_stop, "Stop what listen is playing.", obj({})),
    "line_generate": (t_line_generate,
                      "Roll a TB-3PO line with the firmware's generator and return its step chart, for line_write. root "
                      "like A1 (default), scale MIN PHRY HARM MPEN DOR MAJ, length 1-64 steps, octaves 1-3, density / "
                      "accent / slide 0-100. The same seed and settings give the same line; without a seed one is picked.",
                      obj({"root": S, "scale": S, "length": I, "octaves": I, "seed": I, "density": I, "accent": I,
                           "slide": I})),
}


# ------------------------------------------------------------------ JSON-RPC ---
def rpc_error(rid, code, msg):
    return {"jsonrpc": "2.0", "id": rid, "error": {"code": code, "message": msg}}


def handle(msg):
    """The reply to one message, or None (a notification)."""
    if not isinstance(msg, dict) or "method" not in msg:
        return rpc_error(msg.get("id") if isinstance(msg, dict) else None, -32600, "invalid request")
    rid, method, params = msg.get("id"), msg["method"], msg.get("params")
    if "id" not in msg:
        return None
    if not isinstance(method, str):
        return rpc_error(rid, -32600, "method must be a string")
    if params is None:
        params = {}
    if not isinstance(params, dict):
        return rpc_error(rid, -32602, "params must be an object")
    if method == "initialize":
        pv = params.get("protocolVersion")
        return {"jsonrpc": "2.0", "id": rid, "result": {
            "protocolVersion": pv if isinstance(pv, str) and pv else DEFAULT_PROTOCOL,
            "capabilities": {"tools": {}}, "serverInfo": {"name": "x0x", "version": "1"}}}
    if method == "ping":
        return {"jsonrpc": "2.0", "id": rid, "result": {}}
    if method == "tools/list":
        return {"jsonrpc": "2.0", "id": rid, "result": {"tools": [
            {"name": n, "description": d, "inputSchema": s} for n, (_, d, s) in TOOLS.items()]}}
    if method == "tools/call":
        name = params.get("name")
        if not isinstance(name, str) or name not in TOOLS:
            return rpc_error(rid, -32602, f"unknown tool: {name}")
        args = params.get("arguments") or {}
        if not isinstance(args, dict):
            return rpc_error(rid, -32602, "arguments must be an object")
        try:
            content, err = TOOLS[name][0](args), False
        except ArgError as ex:
            return rpc_error(rid, -32602, f"{name}: {ex}")
        except ToolError as ex:
            content, err = [text(str(ex))], True
        except Exception as ex:  # a bug here must not kill the server
            log("tool crashed:", repr(ex))
            content, err = [text(f"{name} crashed: {ex!r}")], True
        return {"jsonrpc": "2.0", "id": rid, "result": {"content": content, "isError": err}}
    return rpc_error(rid, -32601, f"method not found: {method}")


def main():
    atexit.register(stop_playing)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))      # (so a stopped server stops its player)
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except ValueError:
            reply = rpc_error(None, -32700, "parse error")
        else:
            try:
                reply = handle(msg)
            except Exception as ex:        # one bad message must not end the server
                log("handle crashed:", repr(ex))
                reply = rpc_error(msg.get("id") if isinstance(msg, dict) else None, -32603, f"internal error: {ex!r}")
        if reply is not None:
            sys.stdout.write(json.dumps(reply) + "\n")
            sys.stdout.flush()


if __name__ == "__main__":
    main()
