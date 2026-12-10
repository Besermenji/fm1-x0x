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

The simulator and song tools rebuild it first when a source is newer than it; `run_tests` always rebuilds it. A script run's and a render's files go to `build/mcp/<tool>-<time>/`; the song tools write only the file named. None of the tools touches an FM-1.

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
