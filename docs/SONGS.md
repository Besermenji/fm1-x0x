# Song files

A song file is a text file (`.x0s`) that says what a song plays: the lines, their sounds, the FX and master, the
song's rows and the PC map. It is meant to be read and written by people and by Claude, and it is kept apart from the project's binary
format (`.x0b`, which changes with `DATA_FORMAT`): a song stays valid when the format moves.

A song is applied **on top of a base project** and changes only what it names. A restore wipes every object a
backup leaves out, and the global settings, the PC map and the knob motion are among them, so a song never
replaces a project: whatever it does not name (the other patterns, swing, the FX and master params it leaves out, MIDI
channels, motion) stays as the base has it. This page covers the step chart, the file, building a backup from it and back, hearing it, and the
simulator commands they are made of.

## The step chart

One token per step, apart by spaces. `|` is ignored (use it to mark the bars). 1 to 64 steps.

| token | the step |
|---|---|
| `C2`, `D#3`, `A1` | a note, C0 to C8 (sharps, as the screen shows them; `C2` is MIDI 36) |
| `C2^` | the note, accented |
| `C2~` | the note, sliding into the next step |
| `C2^~` | accent and slide |
| `-` | a tie: the note before it goes on, with no new attack |
| `-~` | a tie that slides into the next step |
| `-^`, `-E2`, `-E2^~` | a tie with its own accent and/or note (see below) |
| `.` | a rest |

```
C2 C2^ . D#2~ | F2 - . C3^ | C2 . C2 . | G1~ C2 - -~
```

A tie only holds a note that is sounding. When it starts with nothing sounding (after a rest, or when the part plays
backwards or at random) it is a note of its own, with its own note and accent. A plain `-` carries the note before it;
`-E2` names another, `-^` accents it. `dumpline` writes a tie with its own note or accent in this form, so a line made
on the panel comes back exactly; a rest shows nothing, because nothing of it plays.

The chart is the part's whole line: its length is the part's length, and the steps after it are rests (they keep the
notes the part had there). A tie or a
rest carries the note before it (the first ones, the chart's last), as on the panel.

A chart is refused, and nothing changes, for: a token that is none of the above (`E#`, `B#` and flats are not notes
here), a note below C0 or above C8, no steps or more than 64, and a tie that names no note when the chart has no
note step to carry.

The parts are `303A`, `303B`, `STAB`, `SUB` and `PAD`.

## The song file

```
# made-up song: # starts a comment when it begins a word (D#2 is a note)
tempo 128.5
sound 303A Cutoff 70
sound STAB Shape m7
fx REVERB DECAY 90
fx DELAY TIME 1/8
master COMP 60

pattern 1
  line 303A  C2 C2^ . D#2~ | F2 - . C3^ | C2 . C2 . | G1~ C2 - -~
  rate 303A 1/16
  transpose 303A -2
  line STAB  C3 - - - | . . . . | D#3 - . . | . . . .

song
  row 1 1 1 1 1 1
  row 2 2 1 1 1 1  x2  mute SUB PAD

pc 0 1
pc 1 2
```

One statement a line; indentation is free.

| statement | meaning |
|---|---|
| `tempo BPM` | 20 to 275, one decimal at most (`128.5`) |
| `sound PART NAME VALUE` | a sound param by its screen name (below) |
| `fx NAME VALUE` | an FX param by its screen name, which can be several words (below) |
| `master NAME VALUE` | a master param by its screen name (below) |
| `pattern N` | the pattern the next `line`, `rate` and `transpose` belong to: 1 to 32 |
| `line PART CHART` | the part's steps in that pattern |
| `rate PART 1/16\|1/16T\|1/32\|1/8T` | the part's step length |
| `transpose PART N` | -24 to +24 semitones |
| `song` | starts the song's rows: it **replaces** the base's song. A file with no `song` keeps the base's |
| `row P303A P303B PSTAB PSUB PPAD PBAR [xR] [mute PART...]` | a row of the song: the pattern (1 to 32) each part plays, then the bar's (swing and FX lanes); repeated R times (1 to 8); the parts muted. At most 192 rows |
| `pc N PAT` | program change N (0 to 127) plays pattern PAT (1 to 32); `-` plays nothing |

**Sound params** are named as the panel names them, in any case: a 303's `Cutoff Reso EnvMod Decay Accent Wave
Tune Volume Drive DrvTyp Slide AccDec`; the STAB's `Cutoff Reso EnvMod FDecay Shape Attack Decay Volume Sustn Rel
Detune Drive`; the PAD's, the STAB's twelve and `Drift Noise Rise`; the SUB's `Reese Detune Cutoff Reso Attack
Decay Sustn Rel Glide EnvMod Drive Volume`; and every part's mixer, `LEVEL REV DLY PAN`. A
value is a number from 0 up to the param's maximum (127 for a knob), or a switch's label (`Wave Sqr`, `Shape m7`,
`DrvTyp RAT`). `Rise` takes its labels only, `Off 1 2 4 8 16`, in bars (`Rise 4` is
4 bars).

**Engine.** `sound STAB|PAD Engine Chord|Bell|Clang|Pad|Screech` picks the STAB's or the PAD's engine, as ENGINE
does on the panel: `Chord` is the chord voice, and the others are the FM voice from that start. It loads the engine's
whole sound (the start's, or the part's factory chord sound), so it is applied before the part's other `sound`
statements, wherever the file puts it, and they then change that sound. A part takes one `Engine` line. Its mixer
(`LEVEL REV DLY PAN`) is kept.

On FM, the part's params are `Mod Fine Index Fdbk Shape Attack Decay Volume Sustn Rel Detune IEnv IDecay Car Drift`
(the panel's pages in order, as `dumpsound` prints them for a Bell STAB), and the chord voice's names are refused.
`Mod` and `Car` are ratios and take their labels only, as `Rise` does: `Mod 0.5 1 1.41 1.5 2 2.41 2.5 2.76 3 3.14 3.5
4 4.24 5 5.19 6 7 7.13 8 9 11` and `Car 0.5 1 2 3 4` (`Mod 3` is the ratio 3).

```
sound STAB Engine Bell
sound STAB Mod 2
sound STAB Index 60
```

**FX and master params** are named as the screen shows them, in any case. NAME is every word but the last; the last
is the value.

- `fx`: the FX page's knobs, each after its effect: `REVERB DECAY`, `REVERB TONE`, `DELAY TIME`, `DELAY FEEDBACK`,
  `DELAY TONE`, `DELAY TAPE`. Then SEL's list: `REV LOW CUT`, `REV RETURN`, `DLY LOW CUT`, `DLY RETURN`, `PING WIDTH`.
- `master`: the MASTER page's `DRIVE`, `COMP` and `FILTER`, then its list: `THRESH`, `RATIO`, `ATTACK`, `RELEAS`,
  `MAKEUP`, `MIX`, `RESO`, `LIMIT`, `DIST`, `GLUE`, `VOLUME`.

The end of a name will do when only one name ends that way: `fx DECAY 90`, `fx TIME 1/8`, `fx FEEDBACK 60`,
`fx TAPE 40`, `fx WIDTH 0`. `fx TONE` is refused, and the message names both `REVERB TONE` and `DELAY TONE`. So are
`LOW CUT` and `RETURN`.

A value is a number from 0 up to the param's maximum (127 for a knob), or a switch's label: `DELAY TIME 1/32` to
`1/2.`, `RATIO 1:1` to `INF`, `LIMIT ON`, `DIST Off Diode Clip SAT BFZ PDIST Fold Crush`. Use the labels: the numbers
behind them are places in a list (`RATIO 1` is 1.5:1). `TAPE` also takes `DIGI`, which is 0, the clean digital delay.

Each is set as its knob sets it. `COMP` sets THRESH, RATIO and MAKEUP, `FILTER` sets the filter's mode and cutoff, and
`TAPE` sets the delay's type and wear. A `THRESH` after a `COMP` keeps its own value; a `COMP` after a `THRESH`
replaces it. FREEZE is not saved with the project, so a song cannot set it.

Errors name the line: `song.x0s:7: bad step 'H2'`.

What a song does not set (the base keeps it): swing, direction, the TB-3PO settings, the FX and master params it
does not name, the MIDI settings, knob motion, and the patterns it does not name.

## Building and importing

`tools/x0x_song.py` needs the simulator (`sh host/build_host.sh`). None of this touches an FM-1: the `.x0b` goes on it
with `python3 tools/x0x_backup.py restore FILE`, which replaces the project there.

```
python3 tools/x0x_song.py build SONG.x0s OUT.x0b [--base X0B] [--overwrite]
python3 tools/x0x_song.py import X0B OUT.x0s [--base X0B] [--overwrite]
python3 tools/x0x_song.py show FILE [--pattern N] [--base X0B]
```

**The base** is the project a song is applied on: a backup (`--base`), or the factory project without one. To keep what
is on your FM-1, back it up first and build on that file. A base is refused when it is damaged, holds no sounds or
patterns, or is in another data format than this tree's firmware (it would load as an empty project and say nothing).
A restore replaces the whole project, so a file built with no base takes the FM-1's settings, the FX the song does not
name and knob motion back to the factory's.

**build** writes the backup. It refuses a file that is there already unless `--overwrite`, and a project too big for the
FM-1's memory (MEMORY FULL).

**import** writes a backup as a song: only what **differs from the base**, so it is short, and building it on the same
base gives the same lines, sounds, FX and master, tempo, rows and PC map. The fx and master lines follow the sounds,
with their full names. When `COMP` differs from the base, `THRESH`, `RATIO` and `MAKEUP` follow it as the backup has
them. A `song` with no rows means the backup's song is empty and the base's is not; `pc N -` that the base's entry is
cleared. A song does not carry swing, direction, the TB-3PO settings, the MIDI settings or knob motion (nor what a rest or a step past the line's end holds): those
come from the base you build on. A line with a note below C0 or above C8 (the panel's keyboard and TB-3PO reach them)
cannot be said in a chart, so the import is refused and names the pattern and part.

To edit what is on your FM-1: back it up, import the backup, edit the song, and build it **on that backup** (`--base`).

**show** reads a song (applied on the base) or a backup. With `--pattern N` it prints that pattern's five parts as a
step grid, as they will play, the parts the song does not name included:

```
pattern 1
  303A  C2 C2^ . D#2~ | F2 - . C3^   (transpose -2)
  303B  .  .   . .    | .  . . .
```

Without it, the difference from the base as song text, then the lines it names as grids.

**Editing.** The MCP tools `line_write`, `sound_set` and `fx_set` (BUILDING.md) change one line, one sound param or one
FX or master param of a song file, and keep its comments and layout; a missing file starts an empty song. `fx_set`
writes the whole name (`DECAY` becomes `REVERB DECAY`). It replaces the param's last line, or adds one after the song's
other fx and master lines (else after its sounds). As COMP sets THRESH, RATIO and MAKEUP, a new `master COMP` goes
above the song's lines of those, and one of those already above the COMP moves below it, so that what it sets applies.
The file is written only if the edited song
applies in the simulator; otherwise it is left as it was, and the reason is given (a line number in it is the edited
text's).

## Hearing a song

A song or a backup can be heard on the computer, with the firmware's own voices: no FM-1 is needed. The MCP tools
`render`, `listen` and `line_generate` (BUILDING.md) do it from Claude Code; from the shell:

```
python3 tools/x0x_song.py render FILE OUTDIR --patterns 1,2 [--bars N]     # OUTDIR/render.wav
python3 tools/x0x_song.py render FILE OUTDIR --rows all|N|N-M [--bars N]
    [--tempo BPM] [--parts 303A,STAB] [--click] [--base X0B]
    [--fx 'REVERB DECAY=0'] [--master 'COMP=100']     # again for more
python3 tools/x0x_song.py fx [FILE] [--base X0B]     # every FX and master param, its value and what it takes
python3 tools/x0x_song.py generate [--root A1] [--scale MIN] [--length 16] [--octaves 2] [--seed N]
    [--density 70] [--accent 40] [--slide 25]
```

**render** takes a song file (applied on the base) or a backup. Give one of:

- **patterns**: each is played for `bars` bars (4), in the order given, all five parts and the bar (swing, FX motion)
  on that pattern. The song's rows are not used.
- **rows**: the song's own rows (`all`, one, or a range), for their own length, repeats and mutes included. With
  `bars`, that many from the first of them, playing on as the song does.

`parts` mutes every part not named; `click` adds a metronome. A render is at most 128 bars, plus 2 s for the tails.

**FX and master for one render**: `--fx NAME=VALUE` and `--master NAME=VALUE` (the MCP tool's `fx` and `master`
objects) set those params after the song's own statements, to hear a change before you make it. The song file is not
changed. The names and values are the statements'. The render says what it set.

**fx** (the MCP tool `fx_params`) lists the 25 FX and master params of a song (on its base), a backup, or the factory
project: each one's value, the screen's readout, and the numbers or labels it takes.

**generate** rolls a line with the FM-1's own TB-3PO generator and prints its step chart, ready for a song's `line`.
The scales are `MIN PHRY HARM MPEN DOR MAJ`; the defaults are the panel's. The seed is printed: the same seed and
settings give the same line.

`listen` plays a WAV with `afplay` (another program: `X0X_PLAYER`) and `listen_stop` stops it.

## The simulator's commands

`tools/x0x_song.py` turns a song into these commands, which the host simulator (`host/x0x_host.c`) runs through the
panel's own code, so they set what the panel would. They work in any script.

| command | does |
|---|---|
| `pattern N` | shows pattern N on every part (the simulator stopped) |
| `steps PART "chart"` | the part's steps in the pattern shown |
| `rate PART R`, `transpose PART N`, `tempo BPM` | as above |
| `songlen N` | the song's rows: 0 empties it |
| `songrow K P1 P2 P3 P4 P5 PBAR [xR] [mute PART...]` | row K; K can be at most one past the song's end |
| `pcmap PC PAT` | as `pc` |
| `sound PART NAME VALUE` | the names come from the firmware's own tables |
| `fx NAME... VALUE`, `mst NAME... VALUE` | the song's `fx` and `master` statements, set as the knob sets them (`master N` is the MASTER pot, so the statement is `mst` here) |
| `dumpline PART` | `rate`, `transpose` and `steps` commands for the part's line: feed them back and the line is the same |
| `dumpsound PART` | a `sound` command for each of the part's params, its voice's and the mixer's |
| `dumpsong` | `tempo`, `songlen 0`, a `songrow` for each row and a `pcmap` for each PC set |
| `dumpfx` | an `fx` or `mst` command for each of the 25 params, in the order above (labels where a param has them): feed them back and the FX and master are the same |
| `fxinfo [fx\|master NAME...]` | a tab-separated line for each param: section, name, maximum, labels (`-` for none), value and the screen's readout. With a NAME, that param's line, or `?` and why the name is refused |
| `line PART SEED DENSITY ACCENT SLIDE [root NOTE] [scale NAME] [len N] [oct N]` | the part's line from TB-3PO; without the four, C minor, 64 steps, one octave. The octave it starts in stays as the pattern had it unless NOTE gives one (`A1`) |
| `playsong [ROW]` | PLAY on the SONG screen from row ROW |
| `waitbars N [stop]` | runs to N bars after PLAY (or the last `waitbars`), just short of the next one; `stop` stops there |

A refusal prints `line N: why` and stops the script with exit 2.

```
python3 tools/x0x_song.py script tests/songs/madeup.x0s    # the commands a song compiles to
python3 tools/x0x_song.py check tests/songs/madeup.x0s     # parse it, and apply it in the simulator
```
