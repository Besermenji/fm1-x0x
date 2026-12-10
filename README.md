# X0X for the M-VAVE FM-1

> **This is a modified version of [X0X](https://github.com/charlesvestal/fm1-x0x), modified by
> Besermenji, 2026-11-27.** It's based on X0X 1.3. It plays two 303s, a chord STAB, a SUB and a PAD
> (the STAB and the PAD also as 2-operator FM), and follows another box's Program Changes. The USB
> name is "X0X VB RIG FM-1", and the firmware number starts with 8 instead of 9
> (`./build.sh --release 1.7` gives `FM-1_8010700`). Back the project up with `tools/x0x_backup.py`
> (docs/MANUAL.md, "Back up your project"): X0X's own backup page refuses that number. Projects
> saved by X0X 1.3 or earlier don't load.

X0X turns the M-VAVE FM-1 into two **303s** with an acid line generator, a chord **STAB**, a **SUB**
and a **PAD**, made to play beside a drum machine. Each part can play its own pattern, you can
string patterns into a song, and you can record knob moves. Everything runs in stereo, with a shared
reverb and tape delay and a punchy master compressor. Over USB, the FM-1 is both a MIDI device and
an audio input, with no driver needed.

- **Read the manual**: [docs/MANUAL.md](docs/MANUAL.md)
- **Build and install it**: [BUILDING.md](BUILDING.md)

> **Installing it is at your own risk,** though it's hard to get stuck: an FM-1 that keeps crashing
> starts in a safe mode, and the manual's Troubleshooting section covers the rest.

## What's inside

| Part | What it is | Based on |
|---|---|---|
| 303 A and B | Open303 with Devilfish-style ranges, each with a TB-3PO line generator | [schwung-303](https://github.com/charlesvestal/schwung-303), [schwung-tb3po](https://github.com/charlesvestal/schwung-tb3po) |
| STAB and PAD | A chord voice (a saw per note, the 303's filter, an envelope and drive; the PAD wide and slow), or a 2-operator FM voice from four starts | X0X's own blocks |
| SUB | A sine, a reese, or a blend of the two, under the 303s | X0X's own blocks |
| Effects and master | Reverb with FREEZE, tempo-synced delay, drive, compressor, filter and limiter | the delay and drive ported from [9W9](https://github.com/athousanddetails/schwung-9W9) (after ER-99); the reverb by luchak |

Each part has its own step length (up to 64 steps) and rate, so they can drift against each
other and against the 16-step bar. Pattern changes wait for the end of the bar, and patterns can
be chained.

X0X is a fork of [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (Hügelton
Instruments). It keeps Felucca's foundations (the hardware layer, USB, the update loader, the web
installer and the storage) and replaces the instrument on top.

## Building and testing

[BUILDING.md](BUILDING.md) explains the toolchain. In short:

```
tests/run_tests.sh      # the maths, the sequencer, every engine against its original, the app in a simulator
./build.sh              # build/x0x.fwsc
```

`host/x0x_host` runs the whole app on a computer from a script (`tests/scenarios/*.x0x`). Button
presses, keys, knob turns and MIDI go in; audio and screenshots come out. That's how most of
X0X is tested before it reaches the FM-1.

## Licence and credits

X0X is GPL-3.0-only, like Felucca, 9W9 and schwung-tb3po. Open303 (by Robin Schmidt) is MIT. The
delay, the drive and some DSP building blocks are ported from 9W9, which is after ER-99 (Matthew
Cieplak, GPL-3.0). The fonts are Barlow Semi Condensed and Terminus (SIL OFL 1.1).

The second core follows what keremimo's [Melodee](https://github.com/keremimo/melodee) found on the
device (how to start it, the jobs done kept in a register), with zednaked's
[Jangada](https://github.com/zednaked/jangada) measurements and mailbox layout.

The 303's render in passes is after [Optimist](https://github.com/w0ts/optimist) (henri), a fork
of X0X: the same sound, bit for bit, for less of the CPU.

Felucca's own assets that aren't under its GPL (the icon set, the panel photo and the Hügelton
drum pack) aren't part of this fork.

M-VAVE and FM-1 are trademarks of their owners. TB-303 is a Roland trademark, used here only to
describe what the parts are modelled on. X0X isn't affiliated with or endorsed by M-VAVE, Roland
or Hügelton Instruments.
