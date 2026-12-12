#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""X0X MCP server: builds, tests, simulator runs, song files and listening as tools for Claude Code.

JSON-RPC 2.0 over stdio, one JSON object per line. Standard library only. stdout carries protocol and nothing
else; logs go to stderr. The tools build, test, run the host simulator, read and write files and play a WAV on this
machine. Only the fm1_* tools reach an FM-1 on this Mac's USB, each through a subprocess on $X0X_MIDI_PYTHON (a Python with mido): they identify it, back it up, restore a song on it,
flash a release package on it (fm1_flash: only from $X0X_FIRMWARE_DIR, after a sha256 and a confirm) and play on it (notes, CCs,
program changes: never clock, Start/Stop or SysEx). Claude Code asks before each of them. list_packages only reads files.

  python3 tools/x0x_mcp.py            (registered by .mcp.json)
"""
import array
import atexit
import base64
import fnmatch
import hashlib
import json
import math
import os
import re
import select
import shlex
import signal
import subprocess
import sys
import time
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fm1_play  # noqa: E402
import x0x_backup  # noqa: E402
import x0x_song  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
OUT_ROOT = ROOT / "build" / "mcp"
HOST = ROOT / "build" / "host" / "x0x_host"
DEFAULT_PROTOCOL = "2025-06-18"
TIMEOUT = {"host": 300, "firmware": 1800, "tests": 1200, "script": 600, "fm1": 60, "fm1_backup": 120,
           "fm1_restore": 240, "fm1_ready": 15, "fm1_flash": 900}
MAX_LINE = 300                                       # seconds of one audition


def log(*a):
    print("x0x_mcp:", *a, file=sys.stderr, flush=True)


class ToolError(Exception):
    """The tool ran and failed: reported as isError content, not as a protocol error."""


class TimedOut(ToolError):
    """A subprocess ran past its timeout and was killed; .out is what it had printed."""
    out = ""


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
        err = TimedOut(f"timed out after {timeout} s: {' '.join(cmd)}\n" + tail(out.decode("utf-8", "replace"), 20))
        err.out = out.decode("utf-8", "replace")
        raise err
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


def fm1_cli(script, args, timeout, what, installer=False):
    """tools/SCRIPT run on the Python with mido -> (returncode, its output). The FM-1 not found, a missing mido and a
    playing FM-1 are the tool's failure in words, with nothing changed."""
    py = midi_python()
    try:
        rc, out = run([py, str(ROOT / "tools" / script)] + args, timeout)
    except OSError as e:
        raise ToolError(f"{what}: cannot run {py} (X0X_MIDI_PYTHON, default python3): {e.strerror or e}. Set it to a "
                        f"Python with mido and python-rtmidi, in the env block of the user settings or the shell, and "
                        f"reconnect this server (/mcp)") from None
    fm1_fail(rc, out, what, py, installer)
    return rc, out


def fm1_fail(rc, out, what, py, installer=False):
    """The failures every fm1_* call has in common, in words: no mido, no FM-1, a playing FM-1. (Returns otherwise.)"""
    if "needs mido" in out:
        raise ToolError(f"{what}: {py} has no mido: set X0X_MIDI_PYTHON to a Python with mido and python-rtmidi "
                        f"(pip install mido python-rtmidi), in the env block of the user settings or the shell, and "
                        f"reconnect this server (/mcp)")
    if rc == 3:
        raise ToolError(f"{what}: {NO_FM1}\n" + tail(out, 6))
    if rc == x0x_backup.EXIT["playing"] and not installer:        # (the installer's 5: no loader, or no restart)
        raise ToolError(f"{what}: {STOP_IT}. Nothing changed.")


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


def fm1_take(out, what, keep=True, port=None):
    """Back the FM-1 up to OUT (a Path) -> the CLI's words. A backup taken while the FM-1 had changes it had not saved
    (it plays, or its last save failed) lacks them: that is the tool's failure, and the file is kept only with KEEP."""
    rc, said = fm1_cli("x0x_backup.py", ["backup", str(out)] + (["--port", port] if port else []), TIMEOUT["fm1_backup"],
                       what)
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


# ------------------------------------------------------- flashing a release package ---
# list_packages and fm1_flash. The packages are the files PKG_GLOB under $X0X_FIRMWARE_DIR, each against the SHA256SUMS
# of that directory. fm1_flash flashes the bytes it hashed (a copy in build/mcp/), by tools/fm1_install.py on
# $X0X_MIDI_PYTHON, after identifying the FM-1 and backing it up. list_packages never touches the FM-1.
PKG_GLOB = "vbrig-*.fwsc"
SUMS = "SHA256SUMS"
BUILD = (ROOT / "build").resolve()                   # (build/ may itself be a link)
SUM_WORDS = {"ok": "sha256 matches", "MISMATCH": "sha256 does NOT match", "not listed": f"sha256 not listed in {SUMS}",
             "no SHA256SUMS": f"there is no {SUMS}", "unreadable": "cannot be read"}


def inside_build(p):
    return p == BUILD or BUILD in p.parents


def firmware_dir(what):
    """$X0X_FIRMWARE_DIR as a real directory path, outside build/"""
    v = os.environ.get("X0X_FIRMWARE_DIR")
    if not v:
        raise ToolError(f"{what}: X0X_FIRMWARE_DIR is not set. Set it to the absolute path of the directory that holds "
                        f"the {PKG_GLOB} packages and their {SUMS} (not under build/), in the env block of the user "
                        f"settings or the shell, and reconnect this server (/mcp). Nothing was sent.")
    if not os.path.isabs(v):
        raise ToolError(f"{what}: X0X_FIRMWARE_DIR={v} is not an absolute path. Nothing was sent.")
    try:
        real = Path(v).resolve(strict=True)
    except OSError as e:
        raise ToolError(f"{what}: X0X_FIRMWARE_DIR={v}: {e.strerror}. Nothing was sent.") from None
    if not real.is_dir():
        raise ToolError(f"{what}: X0X_FIRMWARE_DIR={v} is not a directory. Nothing was sent.")
    if inside_build(real):
        raise ToolError(f"{what}: X0X_FIRMWARE_DIR={v} is under build/, where builds are made: release packages "
                        f"come from a directory outside it. Nothing was sent.")
    return real


def read_sums(d):
    """SHA256SUMS of directory D (sha256sum's lines) -> {file name: {hashes}}, or None without one"""
    try:
        raw = (d / SUMS).read_text("utf-8")
    except (OSError, UnicodeDecodeError):
        return None
    sums = {}
    for line in raw.splitlines():
        m = re.fullmatch(r"([0-9a-fA-F]{64}) [ *](.+)", line.strip())
        if m:
            sums.setdefault(m[2], set()).add(m[1].lower())
    return sums


def pkg_info(path, sums):
    """What the package file PATH is, from the bytes read once: name, sha, sum (ok, MISMATCH, not listed, no SHA256SUMS,
    unreadable), id, ver, fmt and why (None when it is a package of ours, else the reason it is not), raw."""
    info = {"name": path.name, "sha": None, "sum": "unreadable", "id": None, "ver": None, "fmt": None, "why": None,
            "raw": b""}
    try:
        raw = path.read_bytes()
    except OSError as e:
        info["why"] = f"cannot be read: {e.strerror}"
        return info
    info["raw"], info["sha"] = raw, hashlib.sha256(raw).hexdigest()
    if sums is None:
        info["sum"] = "no SHA256SUMS"
    elif path.name not in sums:
        info["sum"] = "not listed"
    else:
        info["sum"] = "ok" if sums[path.name] == {info["sha"]} else "MISMATCH"
    try:
        info["id"] = x0x_backup.I.check_package(raw, path.name, False)[0]
    except x0x_backup.I.InstallError as e:
        info["why"] = str(e)
        return info
    v = x0x_backup.version_of(info["id"])
    if v is None:
        info["why"] = (f"{info['id']} is X0X's own release, not our build" if info["id"].startswith(x0x_backup.STOCK)
                       else f"{info['id']} is not a release of ours (FM-1_8XXYYZZ)")
    else:
        info["ver"], info["fmt"] = v, x0x_backup.format_of(v)
        if info["fmt"] is None:
            info["why"] = (f"{info['id']} is before 1.4, which has no backup: the way back could not be taken, so it is "
                           f"not flashed from here")
    return info


def pkg_path(d, name, what):
    """The package NAME in directory D (real): a bare file name, a regular file, not a link, not from build/."""
    if name != Path(name).name or ".." in name or "\\" in name or not fnmatch.fnmatchcase(name, PKG_GLOB):
        raise ToolError(f"{what}: package is a file name from list_packages ({PKG_GLOB}, in X0X_FIRMWARE_DIR), not a "
                        f"path: {name!r}. Nothing was sent.")
    p = d / name
    if p.is_symlink():
        raise ToolError(f"{what}: {name} is a link: only a package that is itself in X0X_FIRMWARE_DIR is flashed. "
                        f"Nothing was sent.")
    if not p.is_file():
        raise ToolError(f"{what}: no package {name} in {d} (list_packages lists them). Nothing was sent.")
    real = p.resolve()
    if real.parent != d or inside_build(real):
        raise ToolError(f"{what}: {name} does not sit in X0X_FIRMWARE_DIR itself. Nothing was sent.")
    return p


def t_list_packages(args):
    reject_unknown(args, [])
    d = firmware_dir("list_packages")
    sums = read_sums(d)
    files = sorted(d.glob(PKG_GLOB))
    lines = [f"{d}: {len(files)} package(s) ({PKG_GLOB}); " + (f"{SUMS} found" if sums is not None else f"NO {SUMS}")]
    rows = []
    for p in files:
        if p.is_symlink():
            rows.append(((0,), p.name, f"{p.name}: a link; fm1_flash refuses it"))
            continue
        i = pkg_info(p, sums)
        if i["why"]:
            rows.append(((0,), p.name, f"{p.name}: not flashable: {i['why']}; {SUM_WORDS[i['sum']]}"))
            continue
        fmt = i["fmt"]
        fmt_words = f"data format {fmt} ({x0x_backup.releases(fmt)})"
        row = (f"{p.name}: X0X {x0x_backup.vtext(i['ver'])}, FM-1 id {i['id']}, {fmt_words}; {SUM_WORDS[i['sum']]}; "
               f"sha256 {i['sha']}")
        rows.append((i["ver"], p.name, row + ("" if i["sum"] == "ok" else "; fm1_flash refuses it")))
    lines += [r for _, _, r in sorted(rows, key=lambda r: (r[0], r[1]))]
    lines.append("fm1_flash(package, confirm): confirm is the FM-1 id of the package. This asked no FM-1 and wrote nothing.")
    return [text("\n".join(lines))]


def finish_cmd(path):
    """what finishes an update the loader holds: the installer on the package (no --port: the loader's port is not the
    running firmware's name)"""
    return shlex.join([midi_python(), str(ROOT / "tools" / "fm1_install.py"), str(path)])


def fm1_state():
    """the FM-1 as it answers now, in words (and never an error)"""
    try:
        ident, mode, port = fm1_identity("fm1_flash")
    except ToolError as e:
        return f"the FM-1 does not answer now ({str(e).splitlines()[0]})"
    return f"the FM-1 now: {ident} [{mode}] on port {port}"


PROGRESS = re.compile(r"(checking the package|writing)\b")


def installer_words(said):
    """the installer's lines without its screen codes and with only the last of each progress line"""
    lines = [l.strip() for l in said.replace("\x1b[K", "").replace("\r", "\n").splitlines() if l.strip()]
    last = {m[1]: k for k, l in enumerate(lines) if (m := PROGRESS.match(l))}
    return [l for k, l in enumerate(lines) if not (m := PROGRESS.match(l)) or last[m[1]] == k]


def flash_failed(rc, said, path, bk, stopped=None):
    """The words for a flash that did not finish: where it stopped (by what the installer printed: "switching to update
    mode" once the check is done, "restarting" once the write is), what the FM-1 is now, what to run. STOPPED: the
    seconds after which the installer was killed."""
    loader, restarted = "switching to update mode" in said, "restarting" in said
    finish = (f"Finish it with the same package (it detects the update loader and only writes): "
              f"{finish_cmd(path)}   (replug the USB cable first if the FM-1 is not found)")
    if rc == 6 and "written, but" in said:
        where = "written, but the FM-1 reports another identity than the package: power-cycle it, then fm1_identify."
    elif rc == 6:
        where = "refused by the installer (the model): nothing was written."
    elif rc == 2:
        where = "refused by the installer (its arguments or the package): nothing was written."
    elif restarted:
        where = "written, but the FM-1 did not come back: power-cycle it, then fm1_identify."
    elif loader:
        where = ("stopped at the update: the FM-1 stays in the Felucca update loader until the write is done "
                 "(it answers as ota-FM-1_..., and fm1_identify says [update loader (update not finished)]). " + finish)
    elif rc in (4, 5, -1):
        where = ("stopped while the running firmware read the package, before the update loader started: nothing was "
                 "written and the old firmware still runs (fm1_identify says). Run fm1_flash again.")
    else:
        where = f"exit {rc}: where it stopped is not known; the FM-1 now says (below) whether it is in update mode. " + finish
    if stopped:
        where = f"the installer ran past {stopped} s and was stopped: " + where
    return (f"fm1_flash: NOT finished: {where}\n{fm1_state()}\n"
            f"If the FM-1 does not start at all and shows only as the chip's own update mode (USB 4C4A:8057, a blank screen "
            f"and the red charging light), tools/fm1_rescue.sh puts M-VAVE's stock firmware back (docs/MANUAL.md, "
            f"Troubleshooting); run it in a terminal, it needs sudo.\n"
            f"The project's backup from before is kept: {bk}\ninstaller output:\n" + tail("\n".join(installer_words(said)), 12))


def flash_format_note(old, new, bk):
    if old is None:
        return (f"the data format of what ran before is not known (a dev build): fm1_restore of {bk} works only when the "
                f"new firmware's data format ({new}) is the one it was saved in")
    if old == new:
        return (f"data format {new} stays: the project is kept; if it is not, fm1_restore x0b={bk} puts it back")
    return (f"DATA FORMAT CHANGES, {old} -> {new}: the project in {bk} will not restore across formats (fm1_restore "
            f"refuses it), and the new firmware does not load the old sounds and patterns (they start as the "
            f"factory's; GLO settings and the PC map stay). The song file rebuilds the project: fm1_restore song=<file>")


def way_back(d, sums, old, skip):
    """the packages in D that would put the FM-1's old identity back: sha ok, ours, identity OLD"""
    found = []
    for p in sorted(d.glob(PKG_GLOB)):
        if p.name == skip or p.is_symlink():
            continue
        i = pkg_info(p, sums)
        if i["sum"] == "ok" and not i["why"] and i["id"] == old:
            found.append(p.name)
    return found


def t_fm1_flash(args):
    reject_unknown(args, ["package", "confirm"])
    what = "fm1_flash"
    name, confirm = check_str(args, "package", True), check_str(args, "confirm", True)
    # 1. the package and the confirm: files only, nothing sent
    d = firmware_dir(what)
    path = pkg_path(d, name, what)
    sums = read_sums(d)
    info = pkg_info(path, sums)
    if info["sum"] != "ok":
        raise ToolError(f"{what}: {name}: {SUM_WORDS[info['sum']]} (the sha256 of the file is {info['sha']}). Nothing was "
                        f"sent, the FM-1 was not asked.")
    if info["why"]:
        raise ToolError(f"{what}: {name}: {info['why']}. Nothing was sent, the FM-1 was not asked.")
    if confirm != info["id"]:
        raise ToolError(f"{what}: confirm {confirm!r} is not the FM-1 id of {name}: give the id list_packages shows for "
                        f"it. Nothing was sent, the FM-1 was not asked.")
    # 2. who is on the Mac, and whether this goes on it
    fm1_stop()                                         # (a line or a sweep of this server holds the port)
    ident, mode, port = fm1_identity(what)
    if mode != "running":
        raise ToolError(f"{what}: {ident} on {port} is in {mode}: an earlier flash was cut off. The update loader cannot "
                        f"take a backup, so this does not flash over it. The loader writes whatever package it is given "
                        f"and the FM-1 then runs that one: to finish the flash that was cut off, give it that package; "
                        f"to end on this one ({name}, {info['id']}), run: {finish_cmd(path)}   Nothing was sent.")
    old_v = x0x_backup.version_of(ident)
    if ident.startswith(x0x_backup.STOCK):
        raise ToolError(f"{what}: the FM-1 runs {ident}, X0X's own release: this flashes our build over our build "
                        f"(FM-1_8XXYYZZ). Nothing was sent.")
    if not ident.startswith(x0x_backup.X0X):
        raise ToolError(f"{what}: the FM-1 runs {ident}, not X0X ({x0x_backup.X0X}XXYYZZ): there is no backup format for "
                        f"it, so this does not flash it. Nothing was sent.")
    if old_v and x0x_backup.format_of(old_v) is None:
        raise ToolError(f"{what}: the FM-1 runs X0X {x0x_backup.vtext(old_v)}, before 1.4: its project cannot be backed up "
                        f"first. Nothing was sent.")
    if ident == info["id"]:
        raise ToolError(f"{what}: the FM-1 already runs {ident}: nothing to flash. Nothing was sent.")
    # 3. the backup, before anything is written
    BACKUPS.mkdir(parents=True, exist_ok=True)
    stamp, k = time.strftime("%Y%m%d-%H%M%S"), 1
    while (BACKUPS / f"before-flash-{ident}-{stamp}.x0b").exists():
        k += 1
        stamp = time.strftime("%Y%m%d-%H%M%S") + f"-{k}"
    bk = BACKUPS / f"before-flash-{ident}-{stamp}.x0b"
    try:
        fm1_take(bk, what, keep=False, port=port)      # (the port identified: the backup is of the FM-1 flashed)
    except ToolError as e:
        bk.unlink(missing_ok=True)                     # (a refusal leaves no before-flash file: none was flashed)
        raise ToolError(f"{e}\nNothing was flashed, and no before-flash backup was kept.") from None
    # 4. flash the bytes that were hashed
    copy = new_outdir(what) / name
    copy.write_bytes(info["raw"])
    try:
        rc, said = fm1_cli("fm1_install.py", [str(copy), "--yes", "--port", port], TIMEOUT["fm1_flash"], what, True)
    except TimedOut as e:
        raise ToolError(flash_failed(-1, e.out, path, bk, stopped=TIMEOUT["fm1_flash"])) from None
    except ToolError as e:                             # (not found, no mido: nothing was sent)
        raise ToolError(f"{e}\nThe backup from before is kept: {bk}") from None
    if rc:
        raise ToolError(flash_failed(rc, said, path, bk))
    # 5. what the FM-1 says now
    try:
        new, new_mode, _ = fm1_identity(what)
    except ToolError as e:
        raise ToolError(f"{what}: the installer says it is done, but then: {e}\nThe package is {info['id']}; the "
                        f"backup from before is {bk}") from None
    parts = [f"flashed {name} (sha256 {info['sha']}) on {port}",
             f"old id {ident} -> new id {new} [{new_mode}] (the package is {info['id']})"]
    if new != info["id"] or new_mode != "running":
        parts.append("WARNING: the FM-1 does not report the package's id as running: power-cycle it, then fm1_identify")
    parts.append(f"the project's backup from before: {bk}")
    parts.append(flash_format_note(x0x_backup.format_of(old_v) if old_v else None, info["fmt"], bk))
    back = way_back(d, sums, ident, name)
    parts.append(f"way back: fm1_flash package={back[0]} confirm={ident}" + (f" (also {', '.join(back[1:])})" if back[1:] else "")
                 if back else f"way back: no package for {ident} in {d}: there is none that checks against {SUMS}")
    return [text("\n".join(parts))]


# ----------------------------------------------------------- playing on the FM-1 ---
# fm1_audition, fm1_pattern, fm1_cc and fm1_panic send notes, CCs and program changes: tools/fm1_play.py, on
# $X0X_MIDI_PYTHON, keeps the time (one subprocess a call, from an events file kept in build/mcp/). Never clock,
# Start/Stop or SysEx: it refuses those. A line (fm1_audition) and a sweep (fm1_cc's move) run on in their own
# subprocess; a new one of the same kind stops the one before; fm1_panic stops both.
fm1_players = {}                                    # "line" | "move" -> the subprocess playing
fm1_sweep = {}                                      # the (channel, CC) the sweep in fm1_players["move"] moves


def fm1_reap():
    """Forget the players that have ended by themselves (and reap them: no zombie, no open pipe)."""
    for k in [k for k, p in fm1_players.items() if p.poll() is not None]:
        fm1_players.pop(k).stdout.close()
        fm1_sweep.pop(k, None)


def fm1_stop(kind=None):
    """Stop what this server is playing on the FM-1 (KIND 'line' or 'move'; none: both). The player lets go of its notes
    as it ends. -> the kinds that were still playing."""
    fm1_reap()
    was = []
    for k in [kind] if kind else list(fm1_players):
        p = fm1_players.pop(k, None)
        fm1_sweep.pop(k, None)
        if p is None:
            continue
        if p.poll() is None:
            was.append(k)
            p.terminate()
            try:
                p.wait(3)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                p.wait()
        p.stdout.close()
    return was


def fm1_events_file(events, what):
    """EVENTS [(seconds, message)] checked (channel messages only) and kept as build/mcp/<what>-.../events.json."""
    try:
        ev = fm1_play.check_events(events)
    except ValueError as e:                         # (fm1_play.Refused too)
        raise ToolError(f"{what}: {e}. Nothing was sent.") from None
    f = new_outdir(what) / "events.json"
    f.write_text(json.dumps({"events": ev}), "utf-8")
    return f


def fm1_send(events, what):
    """Send EVENTS (all at once, or a moment's worth) and wait for the end -> the port's name."""
    fm1_reap()
    f = fm1_events_file(events, what)
    rc, out = fm1_cli("fm1_play.py", ["play", str(f)], TIMEOUT["fm1"], what)
    m = re.search(r"^ready (.+) [\d.]+$", out, re.M)
    if rc or not m or "done" not in out:
        raise ToolError(f"{what}: not sent (exit {rc}):\n" + tail(out, 10))
    return m[1]


def fm1_start(events, what, kind, sweep=None):
    """Start playing EVENTS in the background as KIND, in place of the one of that kind -> (the port's name, whether it
    replaced one). It returns once the port is open and the first message is about to go. SWEEP: the (channel, CC) of a
    sweep, for fm1_cc to know. The one it replaces is stopped first (two on one port would let go of each other's
    notes); if the new one does not start, the error says the old one is gone."""
    f = fm1_events_file(events, what)
    py = midi_python()
    replaced = bool(fm1_stop(kind))
    gone = f"\n(the {'sweep' if kind == 'move' else 'audition'} that was playing before it was stopped)" if replaced else ""
    try:
        p = subprocess.Popen([py, str(ROOT / "tools" / "fm1_play.py"), "play", str(f)], cwd=ROOT,
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             start_new_session=True)
    except OSError as e:
        raise ToolError(f"{what}: cannot run {py} (X0X_MIDI_PYTHON, default python3): {e.strerror or e}. Set it to a "
                        f"Python with mido and python-rtmidi, in the env block of the user settings or the shell, and "
                        f"reconnect this server (/mcp){gone}") from None
    fm1_players[kind] = p                           # (at once: a stop of the server between here and "ready" finds it)
    fm1_sweep[kind] = sweep
    try:
        got, end = b"", time.monotonic() + TIMEOUT["fm1_ready"]     # (read the pipe itself: a buffered reader would keep
        while b"\n" not in got and (left := end - time.monotonic()) > 0:   # the rest of an error from communicate)
            if select.select([p.stdout], [], [], left)[0]:
                chunk = os.read(p.stdout.fileno(), 4096)
                if not chunk:
                    break
                got += chunk
        m = re.match(r"ready (.+) [\d.]+$", got.split(b"\n")[0].decode("utf-8", "replace").strip())
        if not m:
            try:                                    # (an error's first line comes before the process ends)
                rest = p.communicate(timeout=5)[0]
            except subprocess.TimeoutExpired:
                os.killpg(p.pid, signal.SIGKILL)
                rest = p.communicate()[0]
            out = (got + rest).decode("utf-8", "replace")
            fm1_fail(p.returncode, out, what, py)
            raise ToolError(f"{what}: could not start (exit {p.returncode}):\n" + tail(out, 10))
    except ToolError as e:
        fm1_players.pop(kind, None)
        fm1_sweep.pop(kind, None)
        raise ToolError(f"{e}{gone}") from None
    except BaseException:                           # (anything else, the server's own stop included: the player goes too)
        fm1_stop(kind)
        raise
    return m[1], replaced


def fm1_part(args):
    part = re.sub(r"[\s_-]", "", check_str(args, "part", True)).upper()
    if part not in ("303A", "303B", "STAB"):
        raise ArgError("part is 303A, 303B or STAB (the SUB and the PAD are not played from here)")
    return part


def chan_said(args):
    """Words for a reply: the channel is GLO's default, unless the call gave one (the Mac cannot read GLO)."""
    return "" if args.get("channel") is not None else " (GLO's default for this part: if you set another there, give channel)"


def fm1_channel(args, default):
    ch = check_type(args, "channel", int)
    if ch is not None and not 1 <= ch <= 16:
        raise ArgError("channel is 1-16")
    return default if ch is None else ch


def t_fm1_audition(args):
    reject_unknown(args, ["part", "chart", "tempo", "loops", "rate", "transpose", "channel"])
    part, chart = fm1_part(args), check_str(args, "chart", True)
    tempo = args.get("tempo")
    if isinstance(tempo, bool) or not isinstance(tempo, (int, float)) or not 20 <= tempo <= 275:
        raise ArgError("tempo is required: a number of BPM, 20-275")
    loops, tr = check_type(args, "loops", int), check_type(args, "transpose", int)
    loops = 1 if loops is None else loops
    rate = check_str(args, "rate") or "1/16"
    if not 1 <= loops <= 64:
        raise ArgError("loops is 1-64")
    if rate not in fm1_play.TICKS:
        raise ArgError(f"rate is one of {', '.join(fm1_play.TICKS)}")
    if tr is not None and not -24 <= tr <= 24:
        raise ArgError("transpose is -24 to 24")
    ch = fm1_channel(args, fm1_play.PART_CH[part])
    try:
        steps = x0x_song.chart_parse(chart)
    except ValueError as e:
        raise ToolError(f"fm1_audition: the chart is refused: {e}. Nothing was sent.") from None
    events, secs = fm1_play.chart_events(steps, float(tempo), ch, rate, loops, tr or 0)
    if secs > MAX_LINE:
        raise ArgError(f"{secs:.0f} s is too long: at most {MAX_LINE} s (fewer loops, or a faster tempo)")
    port, replaced = fm1_start(events, "fm1_audition", "line")
    return [text(
        f"playing {part} on channel {ch}{chan_said(args)}, port {port}: "
        f"{len(steps)} steps, {float(tempo):g} BPM, {rate}, {loops} loop{'s' * (loops > 1)}, {secs:.1f} s"
        + (", transposed %+d" % tr if tr else "") + (". The line before it was stopped" if replaced else "")
        + ".\nAn accent is velocity 127 (the others 90); a slide is a note that overlaps the next; a tie holds the note, "
          "as the FM-1's own NOTES OUT sends a line. It sounds as the part's sound is now on the FM-1. Nothing is "
          "written to the FM-1. If the TR-8S is running, its notes come in with these: stop it first. It ends by "
          "itself; fm1_panic stops it.")]


def fm1_backup_pc_ch(path):
    """PC IN CH (0 = OFF, 1-16) in a backup's settings, or None (no settings in it)."""
    d = dict(x0x_backup.parse(Path(path).read_bytes())[1]).get(0)
    return d[26] if d and len(d) > 26 and d[26] <= 16 else None


def t_fm1_pattern(args):
    reject_unknown(args, ["n", "x0b", "song", "base", "channel"])
    n = check_type(args, "n", int, True)
    if not 1 <= n <= x0x_song.NPAT:
        raise ArgError(f"n is a pattern, 1-{x0x_song.NPAT}")
    x0b, song, base = file_arg(args, "x0b", False), file_arg(args, "song", False), file_arg(args, "base", False)
    if x0b and (song or base):
        raise ArgError("give x0b, or song (with base): not both")
    if base and not song:
        raise ArgError("base goes with song")
    ch = fm1_channel(args, 10)
    if not (x0b or song):
        raise ToolError("fm1_pattern: the PC map is not in the FM-1's reach from here, so I need it: give x0b (a backup "
                        "of the FM-1's project: fm1_backup writes one) or song (a song file, applied on base, a backup; "
                        "default the factory project). Nothing was sent.")
    ensure_host()
    src = x0b or song
    try:
        sg = x0x_song.parse(song.read_text("utf-8"), song.name) if song else None
        pcs = x0x_song.dump(x0b or base, sg).pcs
        pc_ch = fm1_backup_pc_ch(x0b or base) if (x0b or base) else None
    except (x0x_song.SongError, x0x_backup.BackupError, OSError, UnicodeDecodeError) as e:
        raise ToolError(f"fm1_pattern: {e}") from None
    got = sorted(pc for pc, pat in pcs.items() if pat == n)
    if not got:
        have = sorted((pc, pat) for pc, pat in pcs.items() if pat)
        listed = ("it maps " + ", ".join(f"PC {pc} to {pat}" for pc, pat in have[:10]) + (" ..." if len(have) > 10 else "")
                  if have else "its PC map is empty")
        raise ToolError(f"fm1_pattern: pattern {n} has no PC in the PC map of {src.name}; {listed}. Nothing was sent. "
                        f"To give it one: GLO > PC MAP on the FM-1, or a `pc N {n}` line in a song and fm1_restore.")
    pc = got[0]
    port = fm1_send([(0.0, fm1_play.program_change(ch, pc))], "fm1_pattern")
    notes = []
    if pc_ch is None:
        notes.append((f"{(x0b or base).name} has no readable settings, so I cannot see GLO > PC IN CH" if (x0b or base)
                      else "a song on the factory base says nothing of GLO > PC IN CH (give base, a backup, to read it)")
                     + f": it must be {ch}")
    elif pc_ch == 0:
        notes.append(f"{(x0b or base).name} says PC IN CH is OFF: the FM-1 ignores this until GLO > PC IN CH is {ch}")
    elif pc_ch != ch:
        notes.append(f"{(x0b or base).name} says PC IN CH is {pc_ch}, not {ch}: the FM-1 ignores this one; "
                     f"call again with channel {pc_ch}")
    return [text(f"sent program change {pc} on channel {ch}, port {port}: pattern {n} by the PC map of {src.name}"
                 + (f" (the other PCs for it: {', '.join(map(str, got[1:]))})" if len(got) > 1 else "")
                 + ".\nThe FM-1 plays the pattern at once when it is stopped, at the next bar when it plays; a song "
                   "that plays decides itself and ignores it. This is the map as it is in that file: back the FM-1 up "
                   "again if its PC MAP changed since." + "".join(f"\nnote: {t}" for t in notes))]


def t_fm1_cc(args):
    reject_unknown(args, ["part", "name", "value", "move", "channel"])
    part, name = fm1_part(args), check_str(args, "name", True)
    value, move = check_type(args, "value", int), args.get("move")
    if (value is None) == (move is None):
        raise ArgError("give exactly one of value, move")
    try:
        num, label, low, high = fm1_play.cc_lookup(part, name)
    except ValueError as e:
        raise ToolError(f"fm1_cc: {e}. Nothing was sent.") from None
    ch = fm1_channel(args, fm1_play.PART_CH[part])
    if value is not None:
        if not 0 <= value <= 127:
            raise ArgError("value is the CC's value, 0-127")
        words = fm1_play.cc_words(part, name, value)
        cut = ""
        if fm1_sweep.get("move") == (ch, num) and fm1_stop("move"):     # (a sweep on this knob would overwrite the value)
            cut = f"The sweep that was moving this knob was stopped. "
        port = fm1_send([(0.0, fm1_play.cc(ch, num, value))], "fm1_cc")
        said = f"{words}\n{cut}sent CC {num} = {value} on channel {ch}{chan_said(args)}, port {port}."
    else:
        if not isinstance(move, dict) or set(move) != {"from", "to", "seconds"}:
            raise ArgError('move is {"from": 0-127, "to": 0-127, "seconds": 0.2-60}')
        a, b, secs = move["from"], move["to"], move["seconds"]
        if any(isinstance(v, bool) or not isinstance(v, int) or not 0 <= v <= 127 for v in (a, b)) \
                or isinstance(secs, bool) or not isinstance(secs, (int, float)) or not 0.2 <= secs <= 60:
            raise ArgError('move is {"from": 0-127, "to": 0-127, "seconds": 0.2-60}')
        port, replaced = fm1_start(fm1_play.sweep_events(ch, num, a, b, float(secs)), "fm1_cc", "move", (ch, num))
        said = (f"sweeping {part} {label} from {fm1_play.cc_words(part, name, a).split(': ')[1]} ({a}) to "
                f"{fm1_play.cc_words(part, name, b).split(': ')[1]} ({b}) over {secs:g} s: CC {num} on channel {ch}"
                f"{chan_said(args)}, port {port}" + (", in place of the sweep before it" if replaced else "") + ". fm1_panic stops it.")
    note = ""
    if part == "STAB" and num in fm1_play.STAB_FM:
        note = (f"\nCC {num} is {fm1_play.STAB_CHORD[num]} on the STAB's Chord engine and {fm1_play.STAB_FM[num]} on FM: "
                f"the FM-1's STAB engine decides, and this cannot read it.")
    return [text(said + note + "\nThis turns the FM-1's own knob, as your hand would: the FM-1 keeps the value (it saves "
                 "by itself when idle), a sweep is one undo step, and the value it had before is not known here. If the "
                 "knob has motion in the pattern, the CC wins over it for one pass.")]


def t_fm1_panic(args):
    reject_unknown(args, ["channels"])
    chans = check_list(args, "channels", int)
    if chans is None:
        chans = sorted(set(fm1_play.PART_CH.values()))
    elif not chans or any(not 1 <= c <= 16 for c in chans):
        raise ArgError("channels are 1-16, at least one (leave it out for the part channels, 2-6)")
    was = fm1_stop()
    port = fm1_send(fm1_play.panic_events(chans), "fm1_panic")
    return [text(("stopped what this server was playing (" + ", ".join({"line": "an audition", "move": "a sweep"}[k]
                                                                       for k in was) + "); " if was else "")
                 + f"sent all sound off, all notes off and a note-off for every note on channel"
                   f"{'s' * (len(chans) > 1)} {', '.join(map(str, chans))}"
                 + ("" if args.get("channels") is not None else " (GLO's default part channels: if you set others there, "
                                                                "give channels)")
                 + f", port {port}. The TR-8S's clock and transport are not touched.")]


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
    "list_packages": (t_list_packages,
                      "List the release packages (vbrig-*.fwsc) in X0X_FIRMWARE_DIR: each one's version, FM-1 id, data "
                      "format, and whether its sha256 matches the SHA256SUMS there. Reads files only: it never touches "
                      "the FM-1 and writes nothing.", obj({})),
    "fm1_flash": (t_fm1_flash,
                  "Flash a release package onto the FM-1. package is a file name from list_packages (only X0X_FIRMWARE_DIR, "
                  "never build/); its sha256 must match SHA256SUMS; confirm must equal the package's FM-1 id. Identifies "
                  "the FM-1, backs it up to build/backups/before-flash-ID-TIME.x0b (refused when the FM-1 has changes not "
                  "saved: stop the TR-8S), then runs tools/fm1_install.py. The reply gives the old and the new id, the "
                  "backup, the way-back package, and says when the data format changes (the project does not restore "
                  "across formats; the song file rebuilds it). A flash cut halfway leaves the FM-1 in the update loader: "
                  "the reply says what to run. Claude Code asks first (permissions.ask).",
                  obj({"package": S, "confirm": S}, ["package", "confirm"])),
    "fm1_audition": (t_fm1_audition,
                     "Play a step chart (docs/SONGS.md) on the FM-1 on this Mac as MIDI notes on a part's channel (303A 2, "
                     "303B 3, STAB 4; channel overrides): accent is velocity, a slide is overlapping notes, a tie holds the "
                     "note, as the FM-1's NOTES OUT sends a line. The Mac keeps the time, so use it when the TR-8S is "
                     "stopped. tempo in BPM, loops (default 1), rate (1/16, 1/16T, 1/32, 1/8T), transpose. Returns at "
                     "once, the line plays on and ends by itself; a new audition stops the one before. Writes nothing "
                     "to the FM-1. Sends notes only: never clock, Start/Stop or SysEx. Runs on X0X_MIDI_PYTHON. Claude "
                     "Code asks first (permissions.ask).",
                     obj({"part": S, "chart": S, "tempo": {"type": "number"}, "loops": I, "rate": S, "transpose": I,
                          "channel": I}, ["part", "chart", "tempo"])),
    "fm1_pattern": (t_fm1_pattern,
                    "Switch the FM-1 to pattern n (1-32): the program change, on channel 10 (channel overrides), that "
                    "the PC map ties to it. It reads the PC map from x0b (a backup of the FM-1: fm1_backup) or from song "
                    "(applied on base) and says when pattern n has no PC. Warns when the backup's PC IN CH is not that "
                    "channel. Sends one program change only. Runs on X0X_MIDI_PYTHON. Claude Code asks first.",
                    obj({"n": I, "x0b": S, "song": S, "base": S, "channel": I}, ["n"])),
    "fm1_cc": (t_fm1_cc,
               "Turn a knob of a part on the FM-1 with a CC, on the part's channel: 303A / 303B cutoff, resonance, envmod, "
               "decay, accent, drive; STAB cutoff, reso, envmod, fdecay, shape, attack, decay, volume, sustn, rel, "
               "detune, drive (and FM's mod, fine, index, fdbk, ienv, idecay, car, drift). Give value (0-127) or move "
               "({from, to, seconds}: a sweep in the background, that fm1_panic stops). Answers in musical words. It "
               "turns the FM-1's own knob: the FM-1 keeps it. Runs on X0X_MIDI_PYTHON. Claude Code asks first.",
               obj({"part": S, "name": S, "value": I, "move": {"type": "object"}, "channel": I}, ["part", "name"])),
    "fm1_panic": (t_fm1_panic,
                  "Stop what fm1_audition and fm1_cc play, and send all sound off, all notes off and a note-off for "
                  "every note on every part channel (2-6; channels overrides) of the FM-1. Never clock or Start/Stop. "
                  "Claude Code asks first.", obj({"channels": {"type": "array", "items": I}})),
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
    atexit.register(fm1_stop)                                   # (an audition does not outlive the server)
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
