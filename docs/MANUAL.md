# X0X

X0X turns your M-VAVE FM-1 into two 303s, a chord STAB, a SUB bass and a PAD, in stereo, made to
play beside a drum machine. Each part can play its own pattern. You can arrange patterns into a song,
record your knob moves, and give single steps a sound and a chance of their own.

![A drawing of the FM-1 running X0X. On the left the knobs MASTER (volume), SELECT (page), PRESETS (pattern) and ALGORITHM (part), with OCT- and OCT+ below them (16 steps back and forward); the screen in the middle; on the right KNOB1 to KNOB4 (the page's four values) above two rows of buttons: FX (effects), SEL (list all), ENV (hold: accent), LFO (mixer), EDIT (sound), GLO (settings), then HOME (pattern, song), SAVE (save; hold: copy), ARP (TB-3PO), SEQ (steps), PLAY/STOP and REC (record). Below, the black keys (the first five are the five parts: mutes and mixer) and the white keys (steps; on HOME, patterns). Section 3 lists each control.](img/fm1-panel.svg "The FM-1 (a drawing), running X0X, each control labeled")

---

## Contents

1. Install
2. Getting started
3. Controls
4. The screen
5. The parts
6. TB-3PO
7. Patterns
8. Recording
9. Knob motion, p-locks and probability
10. Song
11. Effects
12. Mix and master
13. Settings and saving
14. MIDI and USB audio
15. Troubleshooting
16. Parameters
17. Credits

---

## 1. Install

This is a modified build of X0X, so install it from its own package. Get the source from GitHub
and build it (see BUILDING.md), or use a package you've built before. Install Python 3 and run
`pip3 install mido python-rtmidi`. Connect your FM-1 with a USB data cable and run:

```
python3 tools/fm1_install.py build/x0x.fwsc
```

Don't unplug the FM-1 while it's writing. When it finishes, it restarts into X0X.

An update keeps your project, the patterns, sounds, song and settings, unless the new version
changes how they're saved. If only the sounds or patterns can't be loaded, they start from the
defaults and your settings and PC MAP are kept. If only the settings can't be loaded, they start
from their defaults and your sounds and patterns are kept. Version 1.5 changes how sounds and
patterns are saved: after updating from 1.4 or 1.4.1, the sounds go back to the factory sounds, the
patterns, song and knob motion start empty, and your settings and PC MAP are kept. Projects saved
by X0X 1.3 or earlier don't load: you start with an empty project. Installing another firmware
doesn't keep your project either, because that firmware keeps its own things in the same memory.

To go back to M-VAVE's firmware, install its FM-1 file the same way, or use M-VAVE's own updater,
M-UPGRADE.

> Installing other firmware is at your own risk. If your FM-1 ever won't start, see
> [Recovering an FM-1 that won't start](#recovering-an-fm-1-that-won-t-start).

---

## 2. Getting started

This five-minute tour takes you from switching on to saving your first lines. When X0X starts, the
screen shows 303A and both lines are empty.

1. **Write a line.** Press ARP, then OCT+. Each press writes a new line. Keep going until you like
   one.
2. **Press PLAY.** The line plays.
3. **Shape it.** Press EDIT. The knobs now work the 303's filter: KNOB 1 opens and closes it, and
   KNOB 2 sets the resonance.
4. **Add the second 303.** Turn ALGORITHM one click clockwise to 303B, press ARP, then OCT+.
5. **Mute a part.** Press HOME, then press black key 2 to mute 303B. Press it again to bring it
   back.
6. **Record a filter sweep.** Turn ALGORITHM back to 303A and press EDIT. Press REC, slowly turn
   KNOB 1 for a bar or two, then press REC again. Now the sweep plays every time the pattern comes
   round.
7. **Save.** Press PLAY to stop, then press SAVE. Everything is kept when you switch off. X0X also
   saves by itself a few seconds after you stop (see section 13).

Next, section 7 shows you how to make more patterns and switch between them, and section 10 how to
arrange them into a song.

---

## 3. Controls

The drawing at the top of the manual names every control. Here they are in more detail.

A button that opens a screen always opens the same one. Press it again for that screen's next
page. SEQ, EDIT and ARP show the part you choose with ALGORITHM.

| Control | What it does |
|---|---|
| MASTER | Sets the volume. |
| SELECT | Moves to the previous or next page. In a list, it moves up and down. Hold a step and turn it to set the step's chance (section 9). |
| PRESETS | Picks the next pattern. On a part's screens (EDIT, SEQ, TB-3PO) it changes that part only. Anywhere else, every part and the bar. |
| ALGORITHM | Picks the part: 303A, 303B, STAB, SUB or PAD. In a list, it changes the value. |
| OCT-, OCT+ | Move through the steps, 16 at a time (1–16 … 49–64). On HOME and SONG, they switch between patterns 1–16 and 17–32. On the keyboard, they change the octave. On TB-3PO, they mutate the line or write a new one. |
| KNOB 1–4 | Set the four values at the bottom of the screen. Each click is one step, however quickly you turn a few, and when you spin them they speed up. Hold ENV and turn one to put it back to its default. |
| FX | Opens the reverb and the delay. |
| SEL | Shows everything on this screen as a list, including the settings that are on no page (see Lists). In a question, it means yes. |
| ENV | Hold it while you press keys to add an accent. Hold it and turn a knob to put the knob back to its default. |
| LFO | Opens the mixer and the master. Hold it while you press keys to add a slide. |
| EDIT | Opens the selected part's sound. The keys still write its steps. |
| GLO | Opens the settings. Press it again to close them. |
| HOME | Opens the pattern: the parts, which pattern they play, and their mutes. Press it again for the song, and again to come back. In a list, it goes back. In a question, it means no. |
| SAVE | Saves everything (while it plays, when you stop). Hold it to copy the pattern, then press a white key to paste it. |
| ARP | Opens TB-3PO, which writes 303 lines for you. |
| SEQ | Opens the selected part's steps, with its LENGTH, RATE, DIRECTION and TRANSPOSE. |
| PLAY | Starts and stops. |
| REC | Turns recording on and off. It records notes, knob moves, and on the SONG screen the song. On a part's screens, the keys become a keyboard while it's on. |
| White keys | Pick steps. On HOME, they pick patterns. On MASTER and FX, they do nothing. |
| Black keys | The first five are the parts (303A, 303B, STAB, SUB, PAD): on HOME and SONG they mute a part, and on the mixer they pick one. On HOME, the sixth freezes the reverb (section 11). On the keyboard, all the black keys play notes. |

**Hold HOME** for these shortcuts:

- Hold HOME and press REC to undo, or press PLAY to redo.
- Hold HOME and turn SELECT to set the tempo.
- Hold HOME and tap SEQ in time to tap the tempo.
- Hold HOME and press a white key to pick a pattern from any screen.
- Hold HOME and press one of black keys 1 to 5 to mute a part on the mixer's PARTS page.
- Hold HOME and press black key 6 to freeze the reverb from any screen.

![The keys: white keys 1 to 16 are steps 1 to 16 (on HOME, patterns). Black keys 1 to 5 are 303A, 303B, STAB, SUB and PAD (on HOME and SONG their mutes, on the mixer the part the knobs set). Black key 6 on HOME freezes the reverb.](img/fm1-keys.svg "What the keys do")

In Felucca, the SEL button is labeled SCL.

### Lists

Press SEL to turn the screen you're on into a list of everything on it. You'll see every knob from
its pages, grouped, and then
**MORE**, which holds the settings that are on no page. That's where the less used settings live,
such as a 303's TUNE and VOLUME or the compressor's details.

In a list, turn SELECT to move and ALGORITHM to change the highlighted value. Press SEL to run a
row that has a return arrow, which is an action. HOME goes back. X0X always asks before it does
anything that would lose notes: press SEL for yes and HOME for no.

![The MIX screen as a list: LEVEL -5.2 dB (highlighted), PAN C, REV 9%, DLY 62%, DRIVE 41, COMP 78%. At the bottom: SELECT: MOVE, ALGO: CHANGE, HOME: BACK.](img/screen-list.png "A list")
![A question in a box over the screen: FACTORY RESET? SOUND, PATTERNS, SONG, with SEL YES and HOME NO.](img/screen-ask.png "A question")

> **Not sure what a button does?** Hold it for a second on its own, and a card tells you what it
> does on the screen you're on, with its combinations. Let go and nothing happens.

### Undo

Hold HOME and press REC to take back your last change. The screen says what it undid, for example
UNDO 303A P1. Hold HOME and press PLAY to redo it. You can go back up to 32 steps, or fewer after
very big changes. A step is whatever you did before pausing for a moment: a few steps tapped in a
row, one turn of a knob, or a whole recording pass. Undo covers the sounds, patterns, song,
knob motion and PC MAP, even CLEAR PATTERN and FACTORY RESET. It doesn't cover the tempo or the
settings.
The history is cleared when you switch off.

<details><summary>What the key lights show</summary>

The key lights have two levels. Bright shows what is on or chosen, and dim shows what is there to
choose.

| Screen | Bright | Dim |
|---|---|---|
| HOME | the pattern playing (a cued one blinks); the parts playing | patterns with notes; muted parts |
| SONG | the bar's pattern; the bar's parts | patterns with notes; the bar's muted parts |
| 303 | notes | ties |
| 303 with REC on | the keys you hold | the Cs, to find your place |
| Mixer's PARTS | the part the knobs set (blinking while muted) | the other part |

</details>

---

## 4. The screen

![The 303A screen, pattern P1 at 125 BPM, playing: the pattern's notes on a piano roll with rows for accents (AC) and slides (SL). The 303A TONE knobs: CUTOFF 54, RESO 100, ENVMOD 85, DECAY 64.](img/screen-303.png "303A")

The **top line** shows, from left to right:

- The part, in its color (303A green, 303B blue). If you're not
  on the sound, the screen comes next: SEQ, TB-3PO, or KEYS while the keyboard is on.
- The pattern playing, such as P3. P3 >5 means pattern 5 is coming up next. On a part longer than
  16 steps, the steps the white keys show come after it (33-48).
- The tempo. It turns amber when X0X follows an external MIDI clock.
- A play symbol while it plays, and a red dot while you record. A small gray dot means you have
  unsaved changes.

When a button does something, the top line tells you what for a second, for example SAVED or P1
PASTED TO P5.

The **knobs** sit under a tag that says whose they are. That can be a 303's sound (303A TONE),
the pattern (P3 SEQUENCE), the mixer (PARTS), a held step on SEQ (303A STEP 5), or a p-lock
(303A P-LOCK STEP 5). When a section has more than one page, the tag counts them (BAR (1/2)). The
dots at the end of the line stand for all the screen's pages, with the current one lit. Settings
with only a few choices show a row of small squares instead of a ring.

When you turn a knob, its value shows in large type for a second, along with its name: a
sound's (CUTOFF) or a pattern's (P3 LENGTH). Settings that belong to the pattern change when the
pattern does, and they're copied with it. The sound stays the same whatever pattern plays.

The **footer** at the very bottom tells you what the keys do on this screen (WHITE: PATTERN, BLACK:
MUTE). Until you first press a button, it says HOLD ANY BUTTON: WHAT IT DOES.

![The 303A screen while KNOB1 turns: a box over the piano roll says CUTOFF 54, and the CUTOFF knob below is highlighted at 54.](img/screen-readout.png "Turning a knob")

---

## 5. The parts

There are five parts: two identical 303s, then STAB, SUB and PAD. Each has its own line, and the
303s, STAB, SUB and PAD each have their own sound. Everything below about steps, long notes, the keyboard,
SEQ and TB-3PO works the same for every part.

**The STAB** plays chords. A step's note is the root, and SHAPE picks the chord on it. It plays one
chord at a time and follows the 303s' rules: a tie holds the chord, a slide glides every note to
the next chord without starting the envelopes again, and an accent is louder and sweeps the filter
further. TB-3PO writes lines for it too, with fewer notes, accents and slides than for a 303. Its
factory sound sends it to the reverb and delay.

**The PAD** is the STAB's chord voice made wide and slow, for intros, breakdowns and long held
sections. It plays chords by the same rules, comes up gently and fades out over a few seconds. A
line of ties holds one chord for as long as it plays, round the pattern and on. It can also add
noise, move its own filter, and rise over several bars into a drop. TB-3PO writes very few notes
for it, and no slides. Its factory sound sits deep in the reverb.

**The SUB** is the low end under the 303s: a deep sine, a reese (two saws slightly out of tune with
each other, beating) or any blend of the two. It plays one note at a time by the 303s' rules: a tie
holds the note, a slide glides to the next one without starting the envelopes again, and an accent
is louder and sweeps the reese's filter further. TB-3PO writes few notes for it. Its factory sound
is the plain sine, with no reverb or delay, which keeps the bottom clean.

**Steps.** Press a white key to turn that step on, and tap it again to turn it off. To edit a
step, press SEQ, hold the step's key and turn the knobs. KNOB 1 sets the note, KNOB 2 the gate
(REST, NOTE, a length or TIE: see Long notes below), KNOB 3 the accent and KNOB 4 the slide. OCT- and OCT+ move the held note an
octave. An empty step turns on as soon as you press it, so you can press, hold and set its note in
one go. A slide glides from this step's note into the next one. Holding a step on EDIT gives it a
sound of its own instead (see P-locks in section 9).

A **tie** holds the note before it through the step, so the note doesn't play again. On the
screen, a tied note joins the note it holds in one long bar. Turn KNOB 1 on a tie to make it a
note of its own.

**Long notes.** To make a note last several steps, press SEQ, hold the note's step key and press
a later step key. The note now lasts up to and including that step, the steps between become ties,
and the screen shows LEN and the number of steps. To make it one step again, hold its step key and
press its last step key again. A note only grows forward, within the pattern's length. KNOB 2 does
the same one step at a time: after NOTE it offers LEN 2, LEN 3 and so on up to the next note, and
then SLIDE, which holds the note until the next one and glides into it.

**Keyboard.** Press REC and all 27 keys become a keyboard, and KEYS shows on the top line. The
notes you play are written: step by step while the pattern is stopped, and live while it plays.
OCT- and OCT+ change the octave. Play a key while you still hold another, and the line slides
between them, and the slide is written too. While the pattern plays, a note lasts as long as you
hold its key, written as ties (see Long notes). Press REC again to go back to steps.

**Free play.** To play a part without writing anything, press SEQ, turn SELECT to the KEYS page
and set FREE PLAY to ON. Now the keys play the part on all its screens, stopped or playing, so you
can try out lines and turn EDIT's knobs as you go. The top line says FREE PLAY. Nothing is written
until you press REC, which records as above. Set FREE PLAY back to OFF to get the steps back. Each
part has its own FREE PLAY, and all are off when you switch on.

**The pages.** On a 303, EDIT has two pages. TONE has CUTOFF, RESO, ENVMOD and DECAY, and VOICE has ACCENT,
WAVE (saw or square), DRIVE and SLIDE time. TUNE, VOLUME, DRIVE TYPE (off, soft or RAT) and ACCENT
DECAY are in SEL's list. SEQ has the line's LENGTH (1–64 steps), RATE, DIRECTION (forward,
reverse, ping-pong or random) and TRANSPOSE. Its last page, GROOVE, has SWING, which is the
bar's and swings every part (section 7). Each part's level, pan and sends are on the mixer
(LFO).

On the STAB, EDIT has four pages. TONE has CUTOFF, RESO, ENVMOD and FDECAY (the filter envelope's
decay). CHORD has SHAPE (Min, m7, 5th, Sus4 or Phryg, the Phrygian flat second), ATTACK, DECAY and
VOLUME. ENV has SUSTN, REL, DETUNE and DRIVE. SHAPE starts at m7. With SUSTN at 0 the chord is a
short stab; turn it up and it holds as long as the note. The fourth page, ENGINE, has only ENGINE,
on KNOB 4 (see ENGINE below).

The PAD has the STAB's first three pages, with its own factory settings, and a fourth, AIR:

- **DRIFT** moves the filter slowly up and down. Turning it up goes further, and a little faster.
- **NOISE** fades from the chord into noise. All the way up, only the noise is left, and CUTOFF,
  RESO and DRIFT shape it into a drone.
- **RISE** (Off, 1, 2, 4, 8 or 16 bars) brings each new note up from silence, opening the filter as
  it goes, over that many bars of the tempo. A tie or a slide carries on with the rise. Turned on
  while a note is held, it waits for the next one.
- **ENGINE**, on KNOB 4 (below).

**ENGINE: chord or FM.** The STAB and the PAD each have two voices: the chord voice above, and FM.
ENGINE picks one: CHORD, FM BELL, FM CLANG, FM PAD or FM SCREECH. Each FM choice is the FM voice
starting from one of its four sounds. ENGINE is always KNOB 4 of the part's last EDIT page: ENGINE
on the STAB, AIR on the PAD, and MOD while the part plays FM, so it stays under your hand.

Turning ENGINE to another choice:

- loads that choice's sound: the FM start's, or on CHORD the part's factory chord sound. The part's
  sound settings until then are replaced.
- clears the knob motion and p-locks of the part's sound knobs, in every pattern, because the same
  knobs now mean other things. The part's mixer (level, pan, sends) stays as it is, with its motion,
  and so do the other parts.
- is one UNDO step, which puts back the engine, the sound and the motion together.

Turning to the choice the part already has changes nothing. On FM, holding ENV and turning a knob
puts it back to the value it has in the start you chose.

**The FM voice.** Each note of the chord is a pair of sine waves. One, the modulator, bends the
pitch of the other, the carrier, so fast that you hear it as tone color, and it can feed back into
itself. It plays chords by the same rules as the chord voice: a tie holds, and a slide glides every
note without starting again. There's no filter and no drive. INDEX and IENV make it brighter or
duller instead. An accent is louder (about 2.6 dB) and brighter (more IENV). On high notes, X0X
holds INDEX and FDBK back so that they stay clean. On FM, EDIT has four pages:

- **TONE** has MOD (the modulator's pitch, as a ratio to the note: whole numbers sound harmonic,
  and the others, such as 1.41 and 3.14, ring like metal), FINE (the modulator's tuning, ±100 cents;
  64 is in tune, and a few cents off make it beat), INDEX (how far the modulator bends the carrier:
  from a pure sine to bright and rich) and FDBK (the modulator fed back into itself: from smooth to
  a buzz).
- **CHORD** has SHAPE, ATTACK, DECAY and VOLUME, as on the chord voice.
- **ENV** has SUSTN, REL and DETUNE, as on the chord voice, and IENV: extra INDEX at the start of
  each note, for a brighter attack.
- **MOD** has IDECAY (how quickly IENV's brightness fades), CAR (the carrier's pitch as a ratio to
  the note: 0.5 is an octave down, 2 an octave up, 3 an octave and a fifth), DRIFT (moves INDEX
  slowly up and down; 0 is off) and ENGINE.

The four starts:

- **FM BELL**: a struck bell on a 5th chord (MOD 3.5), fading in about half a second, with no
  sustain.
- **FM CLANG**: a short metallic hit (MOD 1.41, FINE a little sharp, some feedback).
- **FM PAD**: a soft m7 chord (MOD 1) that swells in over about a second, holds as long as the note,
  and drifts.
- **FM SCREECH**: a bright, buzzing minor chord (MOD 2, FDBK 100) that holds at SUSTN 80.

On the SUB, EDIT has three pages:

- **TONE** has REESE (all the way down the sine, all the way up the reese), DETUNE (how far apart
  the two saws are, so how fast they beat), CUTOFF and RESO. CUTOFF and RESO shape the reese only,
  so the sine stays full.
- **ENV** has ATTACK, DECAY, SUSTN and REL.
- **MONO** has GLIDE (how long a slide takes), ENVMOD (how far each note opens the reese's filter,
  closing over DECAY), DRIVE (distortion for the SUB alone; 0 is off) and VOLUME.

A pattern can be up to 64 steps long. The white keys show 16 at a time. Press OCT+ to move to the
next 16 and OCT- to go back, and the top line shows which 16 you're on.

**Drive.** DRIVE at 0 is off. Turning it up keeps the 303 about as loud as without it, rising to
3 dB louder at the top; RAT starts mild and distorts steadily more. VOLUME comes after the drive,
so it sets the level without changing how hard the drive is hit.

---

## 6. TB-3PO

TB-3PO writes 303 lines for you. To use it, pick a part with ALGORITHM and press ARP.

![303A with TB-3PO: the generated line on the piano roll, A MIN, SEED A2C4. The P1 GENERATE knobs: DENS 70%, ACCENT 40%, SLIDE 25%, OCTS 2. At the bottom: OCT+: NEW LINE, OCT-: MUTATE.](img/screen-tb3po.png "TB-3PO")

Press **OCT+** to write a completely new line, or **OCT-** to mutate the current one. A mutation
changes about a quarter of its steps.

TB-3PO has two pages. Press ARP again, or turn SELECT, to switch between them.

- On GENERATE, DENS, ACCENT and SLIDE set how many steps play, are accented and slide. OCTS sets
  the range, from 1 to 3 octaves.
- On SCALE, you set the ROOT, the SCALE (minor, Phrygian, harmonic minor, minor pentatonic, Dorian
  or major) and the OCTAVE. MUTATE makes TB-3PO mutate the line by itself every 1–16 bars, or
  never.

These knobs don't change the line you're hearing. They set up the next OCT+ or OCT-, so your line
stays exactly as it is, hand edits included, until you press one. When the knobs no longer match
the line, the screen shows NEW LINE with a star. The same settings and seed always give the same
line, and it's the same line Schwung's TB-3PO module writes.

To edit the line by hand, press SEQ. To shape its sound, press EDIT.

---

## 7. Patterns

![HOME, pattern P1 at 125 BPM: a row of patterns, then a line of steps for each part: 303A, 303B, STAB, SUB and PAD. The PERFORM knobs: TEMPO 125 bpm, SWING 50%, FILTER OFF.](img/screen-home.png "HOME")

There are 32 patterns. A pattern holds each part's steps, length and rate, and any knob motion,
p-locks and probabilities. Sounds, effects and master settings aren't part of a pattern, so they
don't change when the pattern does.

Each part plays its own pattern, so 303A can play pattern 3 while 303B plays pattern 7.

**The bar** is 16 steps, whatever the parts' lengths. It plays a pattern of its own, which holds
the swing and the effects' and master's knob motion. It changes along with the parts when you
change both at once, and stays as it is when you change one part.

**HOME** shows patterns 1–16 as boxes, one per white key. Press OCT+ to see 17–32 (P17-32 appears
under the boxes), and OCT- to go back. Every fourth box is numbered. Each box has a line for each
part with notes in that pattern. The line is bright where that part is playing the pattern now,
and dim otherwise.

**Choosing patterns**

- To change every part and the bar, press a white key on HOME or turn PRESETS there. From any
  other screen, hold HOME and press a white key.
- To change one part, turn PRESETS on that part's screens (EDIT, SEQ, TB-3PO).
- To play a chain, hold two white keys at once on HOME. Every part and the bar play each pattern
  from the first to the second, a bar each, then start again. Choosing a single pattern ends the
  chain.

While it plays, the new pattern starts when the current bar ends. When it's stopped, the new
pattern takes over at once. A part that changes pattern starts again from step 1, and the others
carry on.

**Copy and paste.** Hold SAVE, and the top line says P1 COPIED. Press a white key to paste onto
that pattern (P1 PASTED TO P2). This pastes every part and the bar, as they're playing now. If the
pattern you paste onto has notes, X0X asks first. While you hold SAVE, OCT- and OCT+ switch
between patterns 1–16 and 17–32.

**Clearing.** Hold SAVE and press REC to clear the selected part in its pattern. To clear them all,
with the bar's swing and knob motion, use GLO > CLEAR PATTERN.

**Muting.** On HOME, black keys 1 to 5 mute and unmute the parts. Mutes aren't saved, except
inside a song.

**Lengths and swing.** Parts can have different lengths, so they drift against each other and
against the bar. Swing delays every second 16th note for every part: 50% is straight, and 75% is
the most.

HOME's knobs are for playing live: TEMPO, SWING, and the master's FILTER.

**Tap tempo.** Hold HOME and tap SEQ in time with the beat. This works from any screen, playing or
stopped. From the third tap in a row, it sets the tempo, and if you keep tapping it follows your
last four taps. One or two taps change nothing, so a stray press does no harm. Pause for two
seconds and it starts over. While it plays, from the third tap on, each tap also puts the beat on
your tap: every part jumps to the nearest quarter note and plays on from there. A tap a little
late goes back to the beat just passed, and a tap a little early skips ahead to the coming one.
Just before the bar line, the bar ends on your tap, which brings in the next pattern or the song's
next bar. The TEMPO readout shows the result. While X0X follows an external MIDI clock, the clock
sets the tempo and tapping does nothing.

---

## 8. Recording

Press REC to turn recording on, and press it again to turn it off.

- To record a **303 live**, play its keys while the pattern runs. With REC on, they're a keyboard.
- To record a **303 step by step**, turn REC on while the pattern is stopped. Each key you press
  fills the next step, from step 1. Hold ENV while you press a key for an accent, or LFO for a
  slide. For a rest, hold ENV and press OCT- or OCT+. For a tie, hold LFO and press OCT- or OCT+.
- To record **knob moves**, turn REC on, play the pattern and turn any sound knob (section 9).
- To record **the song**, turn on REC on the SONG screen and press PLAY (section 10).

---

## 9. Knob motion, p-locks and probability

All three give steps values of their own, and all three are saved with the pattern.

### Knob motion

![The 303A screen playing a recorded cutoff sweep: a dot beside CUTOFF marks its motion, and it reads 19; RESO 100, ENVMOD 85, DECAY 64.](img/screen-motion.png "A recorded cutoff sweep playing")

Turn on REC, press PLAY and turn any sound knob. X0X records the knob on the steps where you moved
it and fills in short pauses, so a slow sweep has no gaps. On playback, it glides from step to
step.

- A knob with motion has a dot in its corner, and its ring follows the recording as it plays.
- On steps you didn't touch, the knob's own setting plays.
- If you turn the knob without REC, you take over for one pass of the pattern, and then the
  recording plays again.
- **To clear a knob's motion,** hold SAVE and turn the knob.
- Motion belongs to a part's pattern. A part's knobs record into that part's pattern, and the
  effects and master into the bar's (section 7). Copying or clearing a pattern copies or clears its
  motion too.
- When you stop, every knob goes back to its own setting.

### P-locks

A step can have a sound of its own, such as an open filter on one 303 note or more drive on
another.

- On EDIT, hold a step that's on and turn a sound knob. That step plays the new value, and the
  others keep the knob's. While you hold the step, the knob row says P-LOCK STEP 5, the knobs show
  the step's values, and an amber dot marks the locked ones. When it's stopped, you hear the lock
  while you hold the step.
- A tap still turns a step on or off. Only a hold with a knob turn makes a lock. An empty step
  turns on as soon as you press it, so you can press, hold and lock in one go.
- **To clear one lock,** hold the step, hold SAVE and turn the knob.
- On SEQ, holding a step locks nothing. The knobs set the step's note instead.

### Probability

Hold a step (on SEQ or EDIT) and turn SELECT to set the chance it plays, from 100% down to 5% in
steps of 5. The top line shows it (STEP 5: 50%). The dice are rolled every time the step comes
round, so at 50% it plays about every other pass.

Keep turning past 5% for **cycles**: 1:2, 2:2, 1:3 and so on up to 8:8. A step at 1:4 plays on the
first of every four times round its part's pattern, and 2:4 on the second. There's nothing random
about it. Each part counts its own passes, and starts from 1 again whenever you press PLAY or it
changes pattern.

- A skipped step is a rest. With NOTES OUT on, it sends no MIDI note either.

### Good to know

- Steps with p-locks or a chance below 100% have a small notch on the step grid.
- P-locks and probabilities are stored like recorded motion, as one "knob" per locked setting in
  each part's pattern. There's room for 160 across all patterns. When it's full, the top line says
  MOTION FULL.
- Two locked steps next to each other glide from one value to the other, like a recording.

---

## 10. Song

![The SONG screen, song S3 at 120 BPM, with columns for 303A, 303B, STAB, SUB, PAD and PAT: bar 1 plays P1 in all of them, bar 2 P2 (303B P5), bar 3 P1 with 303B muted, and bar 4 is END; bar 3 is playing. The BAR knobs: BAR 1, 303A P1, 303B P1, PAT P1.](img/screen-song.png "SONG")

A song is a list of up to 192 bars. Each bar says which pattern each part plays, which pattern the
bar itself plays (the PAT column: its swing and the effects' and master's knob motion), and which
parts are muted. To open the song, press HOME twice. Press HOME again to come back to the pattern.

- To **write bars**, press a white key. The selected bar gets that pattern for every part and PAT,
  and the next bar is selected. Press keys at the end of the song to add new bars.
- To **edit a bar**, turn KNOB 1 to select it, then use the other knobs to set each part's pattern
  and PAT for that bar. The BAR knobs take two pages: 303A, 303B and PAT, then STAB, SUB and PAD.
- To **mute parts in a bar**, press black keys 1 to 5.
- To **repeat a bar**, turn SELECT to the SONG screen's third page. REPEAT plays the selected bar
  up to 8 times, and x2 … x8 shows at the end of its row, so four bars of the same pattern take
  one row.
- To **play the song**, press PLAY on the SONG screen. The song starts at the selected bar and
  loops. It keeps playing wherever you go (HOME for mutes, EDIT for sounds) until you stop it.
  While it plays, the top line shows S and the current bar number. PLAY on any other screen plays
  the patterns. The screen you start from decides, and the top line says which (S or P).
- To **record the song**, turn on REC on the SONG screen and press PLAY. As it plays, change
  patterns and mute parts however you like. Each bar is written into the song as it goes by,
  starting from the bar you started on, and the song grows if you play past its end. Recording
  replaces what was in those bars before.

Press SEL on the SONG screen for LENGTH, INSERT BAR, DELETE BAR and CLEAR SONG.

---

## 11. Effects

![The FX screen: REVERB and DELAY sends for 303A, 303B, STAB, SUB and PAD as bars; DELAY 1/8. TAPE, FEEDBACK 40%, REVERB 57. The REVERB knobs: DECAY 73, TONE 57.](img/screen-fx.png "FX")

There is one reverb and one delay, and every part can send to both. Each part's sends are on the
mixer's PARTS page (LFO). FX shows how much each part sends, and it has two pages:

- REVERB has DECAY and TONE. It's a smooth stereo reverb, so whatever you send it comes back wide.
- DELAY has TIME (in note values from 1/32 to a dotted half note), FEEDBACK, TONE and TAPE. With
  TAPE at the far left (DIGI), it's a clean 12-bit digital delay. Turn TAPE up and it becomes a
  tape delay that wobbles, saturates and wears more the further you turn it. At high feedback it
  can feed back on itself.

SEL's list has more under MORE: each effect's low cut and return level, and PING WIDTH. PING WIDTH
bounces the echoes between left and right. At 0 it's off, at 127 the echoes go hard left and
right, and in between they sit closer together. A new project starts at 20, a narrow bounce.

### FREEZE

FREEZE holds the reverb's tail for as long as you like, so a breakdown can hang in the air while
the parts are muted. While it's held, nothing new goes into the reverb. When you let it go, the
tail fades over about a second.

- On HOME, press black key 6. On any other screen, hold HOME and press it.
- Tap the key to latch FREEZE, and tap it again to let go. Or hold the key for 0.4 s or more, and
  FREEZE lets go when you do.
- The top line says FREEZE ON or FREEZE OFF, and on HOME the key is bright while it's held.
- While it's held, DECAY and TONE take effect only after you let go. The reverb's return level
  still works at once.
- FREEZE isn't saved with the project. A restore, a factory reset and PERF TEST let it go.

A MIDI controller can hold it too (CC 85, section 14).

---

## 12. Mix and master

![The MIX screen's MASTER page: the output's waveform, a gain reduction meter (GR), the compressor's gain reduction and the audio load. The MASTER knobs: DRIVE 41, COMP 78%, FILTER OFF.](img/screen-mix.png "MIX, the master")

Press LFO to open the mixer, and press it again (or turn SELECT) for its two pages. The red bar
on the right shows the compressor's gain reduction.

- On **PARTS**, press one of black keys 1 to 5 to pick a part, and the knobs set its LEVEL, PAN,
  REV and DLY. Turning ALGORITHM picks the part too. Hold HOME and press the part's black key to
  mute or unmute it. The key lights show which part the knobs set: it's bright (blinking while
  muted), the others are dim, and a muted one is dark.
- On **MASTER**, three knobs work on the whole mix. The screen shows the output level over the last
  couple of seconds, so you can see the compressor working.

| MASTER | What it does |
|---|---|
| DRIVE | Saturates the whole mix. |
| COMP | Sets the compressor with one knob. At 0 it's off. Turning it up lowers its threshold, raises its ratio and adds makeup gain, all together. Three quarters is the factory's hard squeeze (4:1 from -24 dB, +16 dB). |
| FILTER | One knob. It's off in the middle. Turn it left to close a low-pass, or right to open a high-pass. |

FILTER is also on HOME's PERFORM page, for playing live.

If your drum machine can duck its external input from its own kick, use that to make room for the
kick.

> **The factory sound is a loud one.** The 303s go through RAT distortion into a tape delay, and
> the compressor squeezes hard. For a clean mix, set COMP to 0 and turn the 303s' DRIVE down.

<details><summary>The master in detail</summary>

In SEL's list, under MORE, you'll find the compressor's THRESH (-48 to 0 dB), RATIO (1:1 to 20:1
and INF), ATTACK (0.1 to 100 ms), RELEASE (10 to 1500 ms), MAKEUP (0 to 24 dB) and MIX (dry to
fully compressed, for parallel compression). There's also the filter's RESO, and LIMIT, which
prevents clipping (leave it on). Last come the drive stage's DIST type, its GLUE compressor and
VOLUME. Turning COMP or FILTER sets their details again.

</details>

---

## 13. Settings and saving

![The GLOBAL list: CLOCK OUT ON (highlighted), NOTES OUT OFF, 303A MIDI CH 2, 303B MIDI CH 3, CC OUT OFF.](img/screen-global.png "GLOBAL")

Press GLO for these settings, in six sections (MIDI, PC MAP, AUDIO, KEYS AND SCREEN, PROJECT, SYSTEM):

| Setting | What it does |
|---|---|
| CLOCK OUT | Sends MIDI clock and start/stop messages. |
| NOTES OUT | Sends the patterns out as MIDI notes. |
| 303A, 303B, STAB, SUB, PAD MIDI CH | Sets each part's MIDI channel, for notes and CCs in and out. Choose 1–16, or OFF to ignore incoming notes and CCs for that part (and send none). |
| CC OUT | At OFF (the default), X0X sends no CCs. At KNOBS, the knobs you turn go out as CCs. At ALL, what knob motion and p-locks play goes out too. For details, see section 14. |
| MIX MIDI CH | Sets the channel for the mixer's levels, the effects and the master: 1 (the default) to 16, or OFF. |
| PC IN CH | Sets the channel X0X takes Program Changes on, 1–16, to follow another box's pattern changes through the PC MAP. At OFF (the default), it ignores them. See section 14. |
| PC MAP: PC, PATTERN | Says which pattern each Program Change (PC 0–127) plays, or "-" for none (the default). PC shows the last one that came in on PC IN CH; turn ALGORITHM on PATTERN to choose its pattern. The map is saved with the project. |
| OUTPUT | NORMAL, or LOUD, which gives 6 dB more at the headphones and line out (and USB audio), for headphones that need it. The master's LIMIT (on by default) keeps it from clipping. |
| USB AUDIO | At FOLLOWS KNOB (the default), USB audio is as loud as the FM-1, MASTER knob and all. At FULL, USB audio stays at full level whatever the knob says, so you can record over the cable with the speaker turned down. |
| LIGHTS | At ON, the key lights show the steps, and the unlit buttons glow dimly so you can read them. At KEYS, you get the key lights only. At OFF, neither. |
| KEY SOUND | At STOPPED (the default), editing a step is silent while the pattern plays, unless REC is on. At ALWAYS, you always hear it. The keyboard always plays either way. |
| THEME | Sets the screen's color: green, amber, cyan, red or mono. |
| SAVE PROJECT | Saves everything. |
| AUTOSAVE | At ON (the default), changes are saved by themselves while the pattern is stopped, once nothing has been touched for four seconds. At OFF, only SAVE saves. |
| CLEAR PATTERN | Clears every part of the current pattern, with the bar's swing and knob motion. |
| FACTORY RESET | Goes back to the factory sounds and empty patterns, with no song, no knob motion and an empty PC MAP. PC IN CH and the MIDI channels stay as they are. Your saved project is kept until you save over it. |
| PERFORMANCE | Opens the performance page (below). |
| 2ND CORE | At ON (the default), X0X uses both of the FM-1's processor cores. At OFF, it uses one. The change takes effect the next time you switch on. X0X sets it to OFF by itself if it crashes with two cores (see the performance page, below). |
| ABOUT X0X | Shows the version, how full the memory for patterns is (MEM), and the audio load. |
| BATTERY | Shows the battery's charge: FULL, 2/3, 1/3 or EMPTY, or USB POWER while a computer powers the FM-1. You can't change it. |

### Saving

**SAVE** saves the sounds, all 32 patterns, the song, the knob motion, the tempo and the
settings. A small gray dot at the top right of the screen means you have unsaved changes.
Anything unsaved is lost when you switch off.

With **AUTOSAVE** on (the default), you'll rarely need SAVE. Whenever the pattern is stopped and
nothing has been touched for four seconds, X0X saves and says AUTOSAVED.

If the saved settings are ever damaged, X0X starts them from their defaults and keeps your sounds
and patterns.

> **X0X never saves while playing.** Saving pauses the sound for a moment, because the FM-1 plays
> from the same memory it saves to. So if you press SAVE while it plays, it says SAVES WHEN
> STOPPED and saves when you stop.

<details><summary>How much fits</summary>

X0X packs the patterns, the song and the knob motion to fit them in the FM-1's memory. Empty
steps take almost no room, so a typical project uses a small part of it. To see how much, go to
GLO > ABOUT X0X and read MEM. If a project ever grows too big to fit, X0X says MEMORY FULL: NOT
SAVED and keeps what was saved before. Clear patterns you don't need to make room.

</details>

<details><summary>Performance: how hard the FM-1 is working</summary>

GLO > PERFORMANCE shows how hard the FM-1 is working, updated every second. You'll see the audio
load and its peak, any dropouts, and how much of the processor each part is using.

For a proper measurement, press SEL and choose RUN PERF TEST. X0X plays four runs of its own for
about 20 seconds: ONE 303, BOTH 303S, then 303S+SYN, all five parts as busy as they get, and
303S+FM, the same pattern with the STAB and the PAD on FM (four-note chords held, with feedback,
the PAD drifting). Each run settles for a second and is measured for three. Then X0X puts your
project back exactly as it was and shows the results. Press HOME or PLAY to
stop the test early. The test lets go of FREEZE first. To see what FREEZE costs, hold it with your
own patterns playing and watch the performance page.

X0X uses both of the FM-1's processor cores. 303B, the STAB, SUB and PAD play on the second core, so
the 303B+SYN share on the performance page is the time the first core waits for them. CORE 2 is the
second core's own work, with its busiest moment in brackets. The test's results show each core in
its own column, 1ST CORE and 2ND CORE. On one FM-1, with one or both 303s playing, the first core
was about 30% busy.

The top right of the performance page says 2 CORES. On some FM-1s the second core reads its work
wrongly. X0X notices the first time and carries on with one core, and the page says 1 CORE: BAD
READS in red. Everything still works, but the busiest patterns may drop out.

If X0X crashes while both cores are running, it restarts with one core and sets GLO > 2ND CORE to
OFF, so it doesn't crash again. The page then says 1 CORE (GLO). To try two cores again, set
2ND CORE to ON and switch the FM-1 off and on. After a crash while starting, X0X also starts on
one core, once.

Near the bottom, IRQ STACK and C1 STACK show how deep two of X0X's stacks have gone, out of what
they may use. C1 STACK is the second core's, and it shows only while that core runs. Either turns
red above three quarters.

Under the cores, the page shows the voltages X0X runs the processor's two supplies at: 1.38 /
1.60V, the same as M-VAVE's own firmware. The FM-1's boot loader starts them lower, at 1.26 /
1.40V. At those voltages, some FM-1s misread their memory when both cores are busy.

When the FM-1 gets close to its limit, X0X lightens the load by itself instead of dropping out. The
303s stop oversampling, so bright, resonant notes get a touch grittier (the STAB, SUB and PAD never
oversample, so they sound the same). While this is happening, GUARD lights up in amber next to the audio load,
and it switches off again after three quiet seconds. The performance page counts how often it has
kicked in (GUARD 3x).

If X0X drops out on one of your patterns, a photo of the test results and of the pattern is the
most useful thing you can send.

If X0X crashes, it shows a red screen for a few seconds and starts again. Until you switch the
FM-1 off, the performance page keeps that crash's numbers in red at the bottom (CRASH PC … RA …,
EMU … DBG …). A photo of them is the most useful thing to send with a crash report.

Use KNOB 1 to turn on some extra counters (STALLS). They're experimental, so if the FM-1 acts up
with them on, switch it off and on again.

</details>

### Back up your project

X0X keeps one project. To keep more, or to keep yours while you try other firmware, save it to a
file on your computer and load it back later. With the FM-1 connected by USB, and Python with
`mido` and `python-rtmidi` (section 1), run this in X0X's folder:

```
python3 tools/x0x_backup.py backup my-song.x0b
python3 tools/x0x_backup.py restore my-song.x0b
```

A backup is an .x0b file with the sounds, all 32 patterns, the song, the knob motion, the tempo and
the settings. X0X can keep playing while it's backed up, but changes it hasn't saved yet only go in
the file when it's stopped.

To restore, stop X0X and run `restore`. The tool asks first. X0X checks the whole file before
anything changes, then its screen asks RESTORE FROM USB? Press SEL to restore, or HOME to keep what
you have. The backup replaces the project on the FM-1, and X0X loads it at once.

**Which backups go back.** The sounds and patterns are saved in a data format, and a backup
restores only into a firmware with the same one. The tool refuses any other before it sends
anything.

| Backup made on | Data format | Restores into |
|---|---|---|
| 1.4 or 1.4.1 | 1 | 1.4.x only |
| 1.5 or later | 2 | 1.5 and later |
| 1.3.x, or X0X's own releases | (another kind of file) | Does not restore into this build |

`python3 tools/x0x_backup.py info my-song.x0b` shows what a backup holds and what it restores into.
If you back up just after an update that changed the data format, and nothing has been saved since,
the tool warns you: press SAVE on the FM-1 and back up again.

The backup page on X0X's own website is for X0X's releases and refuses this build's firmware number.

---

## 14. MIDI and USB audio

When you connect it over USB, the FM-1 shows up as a MIDI device called "X0X VB RIG FM-1".

X0X takes MIDI from USB and from the FM-1's TRS MIDI IN jack, and treats both the same way. Each
part listens on its own channel. These are the defaults:

| Input | What it plays |
|---|---|
| Channel 2 | 303A. Overlapping notes slide, and a velocity of 100 or more plays an accent. |
| Channel 3 | 303B, in the same way. |
| Channel 4 | The STAB. A note is the chord's root. Overlapping notes slide, and a velocity of 100 or more plays an accent. |
| Channel 5 | The SUB. Overlapping notes slide, and a velocity of 100 or more plays an accent. |
| Channel 6 | The PAD, in the same way as the STAB. |
| Clock | X0X follows an incoming MIDI clock automatically, and goes back to its own tempo half a second after the clock stops. Start, Stop and Continue start and stop the patterns. |

Use GLO to set each part's channel (303A MIDI CH to PAD MIDI CH), or OFF to ignore its notes. That's
useful when another box sends you its clock with notes on the same channels. X0X can also send
MIDI. It sends clock and start/stop when CLOCK OUT is on, and the patterns as notes on each part's
channel when NOTES OUT is on.

While X0X follows an external clock, the tempo on the top line is averaged over about a second,
so it doesn't flicker with every clock.

### Program Change

X0X can follow another box's pattern changes, for example a drum machine that sends a Program
Change each time its pattern changes. Set GLO > PC IN CH to that box's channel. In GLO > PC MAP,
each Program Change can play one of X0X's patterns:

1. Choose a pattern on the other box. Its Program Change shows as PC in the PC MAP.
2. Turn SELECT to PATTERN and turn ALGORITHM to choose the pattern X0X plays for it.

Now a mapped Program Change works like turning PRESETS on HOME: every part and the bar change to
that pattern when the current bar ends, or at once when it's stopped, and a chain ends. HOME shows the
coming pattern. A Program Change that the map leaves at "-", or one on another channel, changes
nothing. To have X0X go quiet for one of the other box's patterns, map it to an empty pattern.
While a song plays, and while it's stopped on the SONG screen, the song chooses the patterns and
Program Changes are ignored. While you record a song, they're recorded like any other pattern
change.

### MIDI CC

A controller can turn X0X's knobs with MIDI CCs. Each part takes its CCs on its own channel, the
same one as its notes. MIX MIDI CH (channel 1 by default) takes the mixer, the effects and the
master. A CC sets its knob just as turning it would, whatever page is showing. If REC is on while
it plays, the CC records knob motion. Otherwise it sets the knob, and if the knob has motion in
the pattern, the CC wins over it for one pass. A sweep of CCs is one undo step. The map is fixed,
with no MIDI learn. Its first banks match CTL-1's, so CTL-1 plays these knobs as it comes.

On a part's channel (303A on 2, 303B on 3, STAB on 4, SUB on 5, PAD on 6):

| CC | A 303 | The STAB and the PAD | The STAB and the PAD on FM | The SUB |
|---|---|---|---|---|
| 7, 10, 91, 93 | Level, pan, reverb send, delay send | The same | The same | The same |
| 16–19 | CUTOFF, RESO, ENVMOD, DECAY | CUTOFF, RESO, ENVMOD, FDECAY | MOD, FINE, INDEX, FDBK | REESE, DETUNE, CUTOFF, RESO |
| 20–23 | ACCENT, WAVE, DRIVE, SLIDE | SHAPE, ATTACK, DECAY, VOLUME | SHAPE, ATTACK, DECAY, VOLUME | ATTACK, DECAY, SUSTN, REL |
| 24–27 | TUNE, VOLUME, DRVTYP, ACCDEC | SUSTN, REL, DETUNE, DRIVE | SUSTN, REL, DETUNE, IENV | GLIDE, ENVMOD, DRIVE, VOLUME |
| 28–30 | | The PAD only: DRIFT, NOISE, RISE | IDECAY, CAR, DRIFT (the STAB too) | |
| 74, 71, 75 | CUTOFF, RESO, DECAY again | CUTOFF, RESO, FDECAY again | Nothing | CUTOFF, RESO, DECAY again |

CCs 74, 71 and 75 are taken in, never sent. On FM they do nothing, since FM has no filter.

On FM, CCs 16 to 30 follow the order of the FM pages, TONE, CHORD, ENV and MOD. ENGINE has no CC:
change it on the FM-1.

On MIX MIDI CH:

| CC | What it sets |
|---|---|
| 16, 17, 19 | The MASTER page: DRIVE, COMP, FILTER (64 is off) |
| 74, 71 | The master's FILTER again, and its RESO |
| 20, 21 | The reverb's DECAY and TONE |
| 22–25 | The delay's TIME, FEEDBACK, TONE and TAPE |
| 85 | FREEZE: 64 or more holds the reverb's tail, less lets it go |
| 102–106 | The levels of 303A, 303B, STAB, SUB and PAD |

CC 85 is not a knob: it records no motion, isn't an undo step and is never sent out.

A switch such as WAVE flips at 64, and a list such as SHAPE, MOD or CAR spreads its choices
evenly over 0–127. CC 120 (all sound off) and CC 123 (all notes off) on a part's
channel let go of the notes that MIDI holds there.

X0X sends CCs when CC OUT (GLO) is on. With KNOBS, it sends a knob's CC each time you change it by
hand, whether with a knob, a row in a SEL list, or ENV and a knob. A CC that came in is never sent
back, so a DAW that echoes MIDI doesn't loop. A part's level goes out twice, as CC 7 on the part's
channel and as 102 to 106 on MIX MIDI CH. ALL also sends what knob motion and p-locks play, so X0X's
lanes can drive other synths. The lanes send at most 4 CCs every 6 ms, and only while there is
room left for the notes, so a busy pattern never loses a note to its CCs. In ALL, a CC that comes
back with the value a lane just sent is ignored.

When a project loads, and after an undo or a redo, X0X sends every knob on the map once, so a
controller with LED rings shows the values as they are.

### USB audio

Over the same USB cable, the FM-1 also shows up on your computer as an audio input called
"X0X VB RIG FM-1". It has two channels at 44.1 kHz, and there's no driver to install. It carries what the
headphones hear, after VOLUME, in stereo.

Record it in any audio app, or monitor it live through one. The FM-1 keeps its USB audio in step
with the computer's clock, so live monitoring doesn't drift or drop out. The first moment after an
app opens the input can click while the FM-1 settles.

### Screen reader

X0X can tell a screen reader what its screen shows. Connect your FM-1 by USB, open the
[FM-1 Screen Reader](https://charlesvestal.github.io/fm1-reader/) in Chrome or Edge, and click
Connect. It reads out the page you're on and its knobs, and a knob's value as you turn it. It also
reads list rows with their place ("clock out on, 1 of 22"), help cards, questions, steps you turn
on or off, play and stop, and every message. It reads them in words: "envelope mod", not
"ENVMOD".

The page can speak with its own voice, at the speed and pitch you choose, or pass everything to
your own screen reader (VoiceOver, NVDA, JAWS, TalkBack). Press W to hear the whole screen again.
The FM-1 says nothing until the page connects, so a DAW on the same cable never sees it.

---

## 15. Troubleshooting

To put the FM-1 in update mode, hold OCT- and OCT+ together for five seconds. A countdown appears.
Let go before it ends to cancel.

If a button or knob does the wrong thing, calibrate the FM-1. Hold OCT- and OCT+ while you switch
it on, and the screen asks you to press each button and turn each knob in turn.

If X0X crashes, it shows a red CRASH screen and restarts by itself a few seconds later. The next
start shows RESTARTED AFTER A CRASH and an address (PC ...) for a moment. If you report the
problem, include that address and what you were doing.

If X0X crashes twice in a row while starting, it starts in SAFE MODE instead. There's no sound,
but USB works, so you can still install to it. Reinstall X0X, or put the stock firmware back
(section 1). Press PLAY to try starting X0X normally again. If even safe mode fails twice,
the FM-1 drops into the chip's own update mode, and only the rescue below can reach it.

<details><summary>Stuck on the start screen after changing BRIGHTNESS (0.9-beta and earlier)</summary>

Versions up to 0.9-beta had a brightness setting that could freeze the FM-1. Because the setting
was saved, it stayed frozen at every start, even after reinstalling. Install 0.10-beta or later
from the web installer. The setting is gone, the saved value is ignored, and the FM-1 starts
normally.

</details>

### Recovering an FM-1 that won't start

Since 0.5-beta, an FM-1 that keeps crashing starts in safe mode (above), where installing
again can fix it. Older versions instead dropped into the chip's own update mode after two crashes.
0.2-beta did this: you'd see the X0X screen, a red X0X CRASH screen, then a blank screen. An
install cut short, by a pulled cable or a sleeping computer, can leave it there too, with a blank
screen and only the red charging light. Neither the web installer nor M-VAVE's updater can see an
FM-1 in that state. On a Mac, though, a script can put M-VAVE's firmware back, with the USB cable
you already have.

The same script helps if X0X 1.2.0 is on one of the newer FM-1s (sold since autumn 2026, with the
UC25HQ80 flash chip). X0X starts, but it can't save, and no installer can reach it. M-VAVE's updater
can't either. Use the script, then install X0X 1.2.1 or later, which works on these FM-1s.

Open Terminal, paste this line and press Return:

```
bash -c "$(curl -fsSL https://raw.githubusercontent.com/charlesvestal/fm1-x0x/main/tools/fm1_rescue.sh)"
```

1. If a window asks you to install the command line developer tools, click Install. When it has
   finished, paste the line again.
2. If it asks for a password, type your Mac password (nothing shows as you type) and press Return.
3. When it says it's waiting, plug the FM-1 in and switch it on. It crashes and goes blank, and
   the script catches it. If X0X starts normally instead, hold OCT- and OCT+ until the countdown
   ends and the screen goes black. The script checks the chip, saves a backup of the FM-1's memory
   in the `fm1-rescue` folder in your home folder, and asks before it writes anything.
4. Type **yes** and press Return. Don't unplug anything until it says it's restarting the FM-1.
   The FM-1 then starts into its original firmware, and you can install X0X again from there.

The script downloads M-VAVE's FM-1 firmware (V16, and V15 from the Internet Archive) and JieLi's
flash loader, and checks them against known fingerprints. It puts back the version whose
bootloader the FM-1 already has. To go from V15 to V16 after that, use M-VAVE's M-UPGRADE. The
script writes only the firmware area of the memory, never the bootloader or the FM-1's own
settings, and it checks everything it writes. Running it again is always safe. If it fails, copy
everything in the Terminal window and
[open an issue](https://github.com/charlesvestal/fm1-x0x/issues). If the FM-1 never shows up at
all, Felucca's [FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter) can still reach
it. It's a small RP2040 board wired to the USB lines.

---

## 16. Parameters

PAN goes from L64 through C (the middle) to R63.

<details><summary>303</summary>

| 303 setting | Range |
|---|---|
| Cutoff, Reso, EnvMod | 0–127 |
| Decay | 200–2000 ms |
| Accent | 0–127 |
| Wave | Saw or square |
| Tune | A from 400 to 480 Hz; the middle is 440 Hz |
| Volume | 0–127 |
| Drive, Drive type | Off, soft or RAT |
| Slide | 2–360 ms |
| Accent decay | 30–3000 ms |

</details>

<details><summary>STAB and PAD</summary>

| STAB and PAD setting | Range |
|---|---|
| Cutoff | 200 Hz to 8 kHz |
| Reso | 0–127 |
| EnvMod | 0–127: a filter sweep of up to 5 octaves |
| FDecay (the filter envelope) | 20 ms to 8 s |
| Shape | Min (root, minor third, fifth), m7 (with the minor seventh), 5th (root, fifth, octave), Sus4 (root, fourth, fifth), Phryg (root, flat second, fifth) |
| Attack | 1 ms to 4 s |
| Decay | 10 ms to 8 s |
| Sustn | 0–127: how loud the held chord stays |
| Rel | 5 ms to 8 s |
| Volume | 0–127; 0 is silent |
| Detune | 0–20 cents |
| Drive | 0–127; 0 is off |
| Drift (PAD) | 0–127; 0 is still. At the top, 2 octaves either way, once every 2 seconds |
| Noise (PAD) | 0–127: from the chord alone to noise alone |
| Rise (PAD) | Off, 1, 2, 4, 8 or 16 bars |

</details>

<details><summary>STAB and PAD on FM</summary>

| FM setting | Range |
|---|---|
| Engine | CHORD, FM BELL, FM CLANG, FM PAD, FM SCREECH |
| Mod (the modulator's ratio to the note) | 0.5, 1, 1.41, 1.5, 2, 2.41, 2.5, 2.76, 3, 3.14, 3.5, 4, 4.24, 5, 5.19, 6, 7, 7.13, 8, 9, 11 |
| Fine | −100 to +98 cents; 64 is in tune |
| Index | 0–127: a modulation index from 0 to 8, rising faster towards the top |
| Fdbk | 0–127: feedback from 0 to 1.5 |
| Shape | As on the chord voice: Min, m7, 5th, Sus4, Phryg |
| Attack | 1 ms to 4 s |
| Decay | 10 ms to 8 s |
| Volume | 0–127; 0 is silent |
| Sustn | 0–127: how loud the held chord stays |
| Rel | 5 ms to 8 s |
| Detune | 0–20 cents |
| IEnv | 0–127: up to 8 more index at the start of each note, on top of Index |
| IDecay | 5 ms to 8 s |
| Car (the carrier's ratio to the note) | 0.5, 1, 2, 3, 4 |
| Drift | 0–127; 0 is off. At the top, Index swings by three quarters either way, once every 2 seconds |

| Start | Mod | Car | Index | Fdbk | Shape | Sustn | IEnv | Drift |
|---|---|---|---|---|---|---|---|---|
| FM BELL | 3.5 | 1 | 40 | 0 | 5th | 0 | 90 | 0 |
| FM CLANG | 1.41 | 1 | 78 | 25 | 5th | 0 | 110 | 0 |
| FM PAD | 1 | 1 | 49 | 8 | m7 | 127 | 32 | 40 |
| FM SCREECH | 2 | 1 | 71 | 100 | Min | 80 | 90 | 0 |

</details>

<details><summary>SUB</summary>

| SUB setting | Range |
|---|---|
| Reese | 0–127: from the sine alone to the reese alone |
| Detune | 0–40 cents between the two saws |
| Cutoff (the reese) | 50 Hz to 4 kHz |
| Reso (the reese) | 0–127; turned up, the deepest notes get louder |
| Attack | 1 ms to 2 s |
| Decay | 10 ms to 8 s |
| Sustn | 0–127: how loud the held note stays |
| Rel | 5 ms to 8 s |
| Glide | 10 ms to 1 s |
| EnvMod | 0–127: a filter sweep of up to 4 octaves |
| Drive | 0–127; 0 is off |
| Volume | 0–127; 0 is silent |

</details>

<details><summary>Effects and master</summary>

| Effect page | Settings |
|---|---|
| REVERB | Decay, Tone; in the list: low cut, return level |
| DELAY | Time (1/32, 1/16T, 1/16, 1/8T, 1/16., 1/8, 1/4T, 1/8., 1/4, 1/2T, 1/4., 1/2, 1/2.), Feedback, Tone, Tape (DIGI, then tape and its wear); in the list: low cut, return level, ping width (0 = off) |
| MASTER | Drive, Comp, Filter; in the list: the compressor's details, resonance, limiter, the drive's type, glue and volume |

The delay follows the tempo, including an external MIDI clock. A delay longer than two seconds
(1/2. below 90 BPM, 1/2 below 60) plays at half that length, which still lands on the beat. With
PING WIDTH above 0, the echoes bounce from left to right, one delay time apart. Delays longer than
one second play in the middle instead.

</details>

---

## 17. Credits

X0X is free software under the GNU General Public License, version 3. If you share the
firmware, you must also share its source code.

- The platform (hardware layer, USB, update loader, installer and storage) comes from
  **Felucca** by Leo Kuroshita, Hügelton Instruments.
- The delay, the drive and some DSP building blocks come from **9W9** by athousanddetails, which
  is based on **ER-99** by Matthew Cieplak.
- The reverb is by **luchak**.
- The 303 comes from **schwung-303**, built on Open303 by Robin Schmidt (MIT license), with
  extensions based on jc303 and dm-Rat.
- TB-3PO comes from **schwung-tb3po**, which is a port from the Phazerville Hemisphere Suite.
- The fonts are Barlow Semi Condensed and Terminus (SIL Open Font License).

M-VAVE and FM-1 are trademarks of their owners, and TB-303 is a Roland trademark. X0X is not affiliated with M-VAVE, Roland or Hügelton Instruments.
