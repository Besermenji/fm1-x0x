# Building X0X

The build makes three files in `build/`:

| File | What |
| --- | --- |
| `x0x.bin` | the firmware app |
| `loader/ota.bin` | the update loader |
| `x0x.fwsc` | the installable package (app + loader) |

## Prerequisites (macOS)

- Python 3 with Pillow: `pip3 install Pillow`
- Docker Desktop. The JieLi toolchain is Linux x86-64 only; the build runs each tool in a
  `linux/amd64` `debian:bookworm-slim` container (Rosetta on Apple silicon). Keep the source
  tree in a folder Docker can share, e.g. under `/Users`.
- The JieLi Linux toolchain (clang 4.0.1 for pi32v2, from JieLi's package server):

  ```
  tools/get_toolchain.sh            # installs to ~/.jieli/toolchain
  ```

- The JieLi AC79 SDK (Apache-2.0). The package uses three of its files
  (`cpu/wl82/tools/uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`); they are not part of this tree.

  ```
  git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 \
      https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
  ```

- Node.js (optional, for the web tests).

On Linux x86-64 the toolchain runs natively and Docker is not needed.

## Build

```
./build.sh
```

`JIELI_TOOLCHAIN` and `AC79_SDK` override the default locations
(`~/.jieli/toolchain`, `~/fw-AC79_AIoT_SDK`).

`./build.sh --release 0.1-beta` makes a release build; the package is `build/x0x-0.1-beta.fwsc`.

On macOS with podman instead of Docker, put a `docker` script that runs `exec podman "$@"` first
on your PATH. `X0X_JOBS` (default 4) limits parallel compiles: a podman machine drops
connections when many containers start at once.

Build option: `X0X_CDC=1` adds Felucca's USB serial function (off by default: one plain
MIDI interface).

The build also generates `build/gen/`: the font, the DSP tables (`tools/gen_dsp_tables.py`) and
the screen reader's words. It fails if a soft-double routine is linked (a `double` crept in) and
checks the image, RAM and pool sizes.

## Tests

```
tests/run_tests.sh
```

Runs, on the build machine: the maths library against libm; the sequencer and TB-3PO
(against schwung-tb3po, from `../schwung-tb3po` or `TB3PO_REF`); the 303 against schwung-303 (the
script in `tests/host/` says where it looks for the source); flash storage; Felucca's update-path
tests against `build/x0x.fwsc` (the loader test needs `AC79_SDK`); and the whole app in the
simulator (`tests/scenarios/*.x0x`), with its screenshots and audio in `build/scenarios/`.

`host/build_host.sh` builds the simulator alone; `build/host/x0x_host SCRIPT OUTDIR` runs one
script (the command list is at the top of `host/x0x_host.c`). Songs as text, and the commands that set and
read back a song's fields, are in [docs/SONGS.md](docs/SONGS.md).

## MCP server

`tools/x0x_mcp.py` is an MCP server (standard library only, JSON-RPC over stdio) that lets Claude Code run
builds, tests and simulator runs, and work on [song files](docs/SONGS.md) and hear them, as tools. `.mcp.json` registers it as
`x0x`: Claude Code asks once to approve it, then `/mcp` lists it. `build_firmware` runs `./build.sh` with the
`PYTHON` from the environment: set `X0X_PYTHON` in your shell to a Python with Pillow and raqm (see
Prerequisites); unset, it is `python3`.

| tool | what it does |
|---|---|
| `build_host` | builds the simulator (`host/build_host.sh`) |
| `build_firmware` | `./build.sh [--release X]`: the `image / RAM / pool` line, or the error tail |
| `run_tests` | `tests/run_tests.sh`, optionally only the tests whose names match a glob (`only`, e.g. `scenario-stab*`; the same as `X0X_TESTS` for the script): counts, and the tail of each failing log |
| `list_scenarios` | `tests/scenarios/*.x0x` with their first comment line |
| `run_script` | one simulator script (`script` text, a `path`, or a `scenario` name): stdout, `said:` lines, `midi_out.txt`, the last `shot` as an image, each WAV's peak and RMS |
| `compare_render` | renders a script with `load 0` put first (the overload guard reads this machine's own render time) and compares its first WAV with a reference: bit for bit, or the first differing sample |
| `song_build` | a song file built into a backup (`.x0b`) on a base project (`base`; the factory's without one) |
| `song_import` | a backup written as a song file: what differs from the base |
| `song_show` | a song or a backup: one `pattern` as a step grid, or the whole as song text and grids |
| `line_write` | a part's step chart (and rate, transpose) set in a pattern of a song file; a refused edit changes nothing |
| `sound_set` | a sound param set in a song file; a refused edit changes nothing |
| `fx_set` | an FX or master param (`section` fx or master, the screen's `name`, a number or a label) set in a song file; a refused edit changes nothing |
| `fx_params` | every FX and master param of a song, a backup or the factory project, with its value, readout and range |
| `render` | a song or a backup to a WAV: `patterns` or the song's `rows`, with its peak and RMS. `fx` and `master` (`{"REVERB DECAY": 0}`) set params for that render only |
| `listen` | plays a WAV on this machine (`afplay`, or `X0X_PLAYER`) and returns at once |
| `listen_stop` | stops it |
| `line_generate` | a TB-3PO line as a step chart, for `line_write` |
| `fm1_identify` | the FM-1 on this Mac's USB: its identity, mode and port, and whether songs built here restore on it. Writes nothing |
| `fm1_backup` | the FM-1's project to a `.x0b` (`out`; an existing file is refused without `overwrite`). `song_import` turns it into a song |
| `fm1_restore` | a `song` (or a backup, `x0b`) onto the FM-1: identify and check the data format, back the FM-1 up to `build/backups/way-back-TIME.x0b`, `song_build` the song onto that backup (so GLO, the PC map and motion stay), restore. The FM-1 asks on its screen: SEL yes, HOME no. The reply names both files |
| `fm1_audition` | a step chart (`part` 303A, 303B or STAB, `chart`, `tempo`, `loops`, `rate`, `transpose`) played on the FM-1 as MIDI notes on the part's channel (2, 3, 4; `channel` overrides). Accent is velocity 127 (else 90), a slide is overlapping notes, a tie holds the note: what the FM-1's own NOTES OUT sends. Returns at once and plays on; a new audition stops the one before. Writes nothing to the FM-1 |
| `fm1_pattern` | pattern `n` (1-32): the program change, on channel 10 (`channel` overrides), that the PC map ties to it. The map is read from `x0b` (a backup: `fm1_backup`) or from a `song` (on `base`); a pattern with no PC is said, nothing sent. Warns when the backup's PC IN CH is not that channel |
| `fm1_cc` | a knob of a part turned by CC on its channel: 303A / 303B `cutoff` 16, `resonance` 17, `envmod` 18, `decay` 19, `accent` 20, `drive` 22; the STAB's, from the manual's table (`cutoff`, `reso`, `envmod`, `fdecay`, `shape`, `attack`, `decay`, `volume`, `sustn`, `rel`, `detune`, `drive`, and FM's `mod`, `fine`, `index`, `fdbk`, `ienv`, `idecay`, `car`, `drift`). `value` 0-127, or `move` (`{from, to, seconds}`: a sweep in the background). The answer is in musical words |
| `fm1_panic` | stops what `fm1_audition` and `fm1_cc` are playing, then sends all sound off, all notes off and a note-off for every note on each part channel (2-6; `channels` overrides) |
| `list_packages` | each `vbrig-*.fwsc` in `$X0X_FIRMWARE_DIR`: its version, FM-1 id, data format, and whether its sha256 matches the `SHA256SUMS` there. Reads files only: never touches the FM-1 |
| `fm1_flash` | a release package onto the FM-1 (`package`: a file name from `list_packages`; `confirm`: the package's FM-1 id). Checks the sha256, identifies the FM-1, backs it up to `build/backups/before-flash-ID-TIME.x0b`, runs `tools/fm1_install.py`. The reply gives the old and the new id, the backup and the way-back package, and says when the data format changes. Flashes nothing else than a package of `$X0X_FIRMWARE_DIR` |

The simulator and song tools rebuild it first when a source is newer than it; `run_tests` always rebuilds it. A script run's and a render's files go to `build/mcp/<tool>-<time>/`; the song tools write only the file named. Only the `fm1_*` tools reach an FM-1.

### The `fm1_*` tools

They run `tools/fm1_install.py` (`--info`, and the update of `fm1_flash`) and `tools/x0x_backup.py` as a subprocess, so the server itself stays standard
library. Those need mido and python-rtmidi, which the default `python3` does not have: set `X0X_MIDI_PYTHON` (in your
shell, or in the `env` block of your user `settings.json`) to a Python that has them, and reconnect the server (`/mcp`).
`fm1_identify` says which Python it asked through.

Claude Code must ask before each of them. Put them under `permissions.ask` in your **user** settings
(`~/.claude/settings.json`), never under `allow`, and never in a settings file that is committed:

```json
"permissions": { "ask": ["mcp__x0x__fm1_identify", "mcp__x0x__fm1_backup", "mcp__x0x__fm1_restore",
                         "mcp__x0x__fm1_audition", "mcp__x0x__fm1_pattern", "mcp__x0x__fm1_cc", "mcp__x0x__fm1_panic",
                         "mcp__x0x__fm1_flash"] }
```

`list_packages` only reads files and needs no entry there.

The FM-1 must be on this Mac's USB (in the rig it sits on the DOREMiDi hub): without it a tool says "FM-1 not found" and
lists the MIDI ports it saw. A restore also needs the FM-1 stopped (stop the TR-8S): it says so, and nothing changes.
`fm1_backup` and `fm1_restore` also refuse when the FM-1 has changes it has not saved (it plays, or its last save failed: SAVE, and check it saved), which a backup lacks. `fm1_identify`
cannot tell whether the FM-1 plays: its handshake carries no play state. A restore of a song is on the FM-1's own
project, taken just before, so what a song does not name stays. The way-back backup is kept; to go back,
`fm1_restore` it as `x0b`. The tests use a simulated FM-1 (`tests/host/fake_fm1.py` stands in for `X0X_MIDI_PYTHON`).

#### Flashing a release: `list_packages` and `fm1_flash`

Set `X0X_FIRMWARE_DIR` (in the `env` block of the user settings, then `/mcp`) to the absolute path of a directory
**outside `build/`** that holds the release packages, named `vbrig-*.fwsc`, and a `SHA256SUMS` for them (`sha256sum`'s
lines: `<64 hex>  <file name>`). `list_packages` lists them with their version, FM-1 id (`FM-1_8XXYYZZ`), data format and
whether the sha256 matches. Both tools refuse when the variable is unset, not absolute, or inside `build/`.

`fm1_flash(package, confirm)` is only for a package of `$X0X_FIRMWARE_DIR`: `package` is a bare file name (a path, `../`,
a link, or anything from `build/` is refused), its sha256 must be the one in `SHA256SUMS`, it must be one of ours (the
Felucca update loader inside, identity `FM-1_8XXYYZZ`, 1.4 or later, which can be backed up; X0X's own `FM-1_9...`, dev builds and anything before 1.4 are not), and `confirm` must
equal its FM-1 id. All of that is checked before the FM-1 is asked. The refusal does not print the right `confirm`:
it is the id `list_packages` shows. Then it identifies the FM-1 (the same checks as the others: not found, the hub, X0X's
own release, an update loader left behind), takes a backup to `build/backups/before-flash-ID-TIME.x0b` (refused when the
FM-1 has changes not saved: stop the TR-8S), and runs `tools/fm1_install.py --yes --port NAME` on a copy of the bytes it
hashed (never `--force`). The reply names the package and its sha256, the old and the new id, the backup, and the
**way-back package**: a package in the directory, with a matching sha256, whose id is the old one (`fm1_flash` it with the old id as
`confirm`).

When the data format changes (`x0x_backup.DATA_FORMATS`), the reply says so: the backup does not restore across formats
(`fm1_restore` refuses it), the new firmware starts with the factory sounds and patterns (GLO settings and the PC map stay),
and the song file rebuilds the project (`fm1_restore song=`). The FM-1 keeps the old project until SAVE, and a backup of it is
refused ("press SAVE") until then, so a flash back right after a format change waits for SAVE.

**A flash that stops halfway.** Cut while the running firmware reads the package: nothing was written, run it again. Cut while the loader
writes (a pulled cable, a sleeping Mac, the 15 minute limit): the FM-1 stays in the Felucca update loader
(`fm1_identify` says `[update loader (update not finished)]`), and the reply prints the command that finishes it:
`$X0X_MIDI_PYTHON tools/fm1_install.py PACKAGE` (it sees the loader and only writes; replug the USB first if it is not found).
`fm1_flash` itself does not flash over a loader (a loader cannot take a backup); it prints that command for the package asked for, and the loader writes whatever package it is given. The backup is taken from the port that was identified, and a refused flash leaves no `before-flash` file. If the FM-1 does not start at all and shows only as the
chip's own update mode (USB `4C4A:8057`), `tools/fm1_rescue.sh` is the way back (see Install below); it needs a terminal and sudo, so it is not a tool.

The tests (`tests/host/x0x_mcp_test.py`) run all of this on the simulated FM-1, packages and `SHA256SUMS` included; nothing
flashes a real FM-1 before a release.

#### Playing on the FM-1

`fm1_audition`, `fm1_pattern`, `fm1_cc` and `fm1_panic` send MIDI notes, CCs and program changes, through `tools/fm1_play.py` on
`X0X_MIDI_PYTHON`: one subprocess a call, given the events as a JSON file (kept in `build/mcp/fm1_*-TIME/events.json`, so
what was sent is on record). **The Mac keeps the time**: the subprocess plays the notes against its clock, so use
`fm1_audition` when the TR-8S is stopped. If it runs, its notes come in with these. Nothing here can stop or start it:
**clock, Start/Continue/Stop (`F8`-`FC`), SysEx and every other system byte are refused**, before the port is opened
(there is no argument that carries a message of its own). The FM-1 is found by its port name (X0X, FM-1, Felucca...)
and the reply names the port; nothing is sent to ask who it is.

A line (`fm1_audition`) and a sweep (`fm1_cc` with `move`) go on in their own subprocess after the call returns. A new
audition stops the one before it (the old one lets go of its notes first), a new sweep the one before it; `fm1_panic`
stops both, then lets go of every note on every part channel. Stopping the server stops them too. `fm1_audition`
writes nothing to the FM-1. `fm1_cc` does what a hand on the knob does: the FM-1 keeps the value (it saves by itself
when idle), a sweep is one undo step, and the value before is not known to the Mac. On the STAB, CCs 16-19 and 27 mean
other things on FM than on the Chord engine, which the Mac cannot read: the reply says both. A program change is followed only when GLO > PC IN CH is
its channel; `fm1_pattern` reads that setting from a backup and says when it is OFF or elsewhere.

To listen to the whole rig (the FM-1 and the TR-8S together), use tr8s-mcp `audio.record`: it records the TR-8S's USB mix, with the FM-1 coming in through EXT IN.

## Install

X0X's web installer is <https://charlesvestal.github.io/fm1-x0x/install/> (Felucca's, at
hugelton.github.io, installs Felucca). To install your own build, use the command line, or a local
copy of the site (below).

From the command line (needs `pip3 install mido python-rtmidi`):

```
python3 tools/fm1_install.py build/x0x.fwsc
python3 tools/fm1_install.py --info          # identity of the connected FM-1
```

Or, to install your own build from the web installer, make a local copy of the site and open it from `localhost`
(Web MIDI needs a secure context):

```
./build.sh --release 0.1-beta                     # the site wants a release build (identity FM-1_9XY)
python3 tools/make_pages.py build/x0x-0.1-beta.fwsc 0.1-beta build/pages
cd build/pages && python3 -m http.server 8000
# open http://localhost:8000/install/
```

The MCP tool `fm1_flash` does the same for a release package, behind a prompt (see above).

Installing firmware is at your own risk. If the FM-1 no longer starts but reaches the chip's
update mode (4C4A:8057 on USB), `tools/fm1_rescue.sh` puts stock back from a Mac (V15 or V16, whichever bootloader the FM-1 has) (docs/MANUAL.md,
Troubleshooting); otherwise recovery needs [FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter).

## Publishing a release

Push a version tag (for example `v1.1.1`) to run `.github/workflows/release.yml`. It calls
[`zvenson/fm1-build` at `v1`](https://github.com/zvenson/fm1-build/tree/v1), the same reviewed
builder used by [Melodee](https://github.com/keremimo/melodee/commit/4f5fb6df7cb5573bd4694df78f81a0a416c0dfd2).
The builder runs X0X's `./build.sh --release VERSION` and `tests/run_tests.sh`, then signs
GitHub build provenance for both `x0x-VERSION.fwsc` and `x0x-VERSION-app.bin`. The reference
engines used by the host tests are fetched at fixed commits. Test failures block attestation
and publication.

The workflow prepares a draft, verifies the packages' SHA-256 checksums and attestations
against the shared builder, source tag and commit, then publishes the release. Tags with a
suffix (such as `v1.2-beta`) become prereleases. An existing public release is never rebuilt;
use a new tag. Reruns can resume a draft. A manual run on a branch builds and attests a
development package, available in the run's `packages` artifact, without creating a release.

To verify a downloaded release package yourself (requires GitHub CLI authentication):

```sh
tag=v1.1.1
repo=charlesvestal/fm1-x0x
gh release download "$tag" --repo "$repo" --dir build/verify --pattern '*.fwsc'
git fetch origin "refs/tags/$tag:refs/tags/$tag"
gh attestation verify "build/verify/x0x-${tag#v}.fwsc" --repo "$repo" \
  --signer-workflow zvenson/fm1-build/.github/workflows/build.yml \
  --source-ref "refs/tags/$tag" --source-digest "$(git rev-parse "$tag^{commit}")"
```

The same command verifies the release's `*-app.bin`. `SHA256SUMS` accompanies the downloads;
checksums alone do not establish signed build provenance. The Firmware Hub recognises the
shared builder's signed attestations as evidence that a package was built from source.

GitHub Pages remains a separate publication step. Download the attested `.fwsc` from the
release into `build/`, then run `tools/publish_pages.sh VERSION`. This builds the landing page,
web installer, manual and emulator with `tools/make_pages.py` and pushes the site, including
that exact firmware package, to `gh-pages` at <https://charlesvestal.github.io/fm1-x0x/>.
