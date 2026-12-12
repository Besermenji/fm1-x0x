#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# X0X host tests: the maths, the sequencer + TB-3PO (against schwung-tb3po), each engine
# against its reference implementation, and the whole firmware app in the simulator
# (tests/scenarios/*.x0x: UI, patterns, persistence, MIDI clock), with screenshots and
# audio in build/scenarios/. Needs the reference sources (see tests/host/run_*.sh).
#   tests/run_tests.sh
set -u
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
FAIL=0
RAN=0
OUT=build/host
mkdir -p "$OUT" build/scenarios
# what a chosen test reads: host-build's simulator (the scenarios, the mcp test: of the sources as they are now),
# and backup's image (x0x-backup and backup-page read $OUT/backup.x0b)
needed() {
    case "$1" in
        host-build) return 0 ;;
        backup)
            case "x0x-backup" in ${X0X_TESTS}) return 0 ;; esac
            case "backup-page" in ${X0X_TESTS}) return 0 ;; esac ;;
    esac
    return 1
}
# a test that is not run here: said so, unless the filter left it out
skipnote() {
    if [ -n "${X0X_TESTS:-}" ]; then
        case "$1" in ${X0X_TESTS}) RAN=$((RAN + 1)) ;; *) return 0 ;; esac
    fi
    echo "  skip $1 $2"
}
run() {
    name="$1"; shift
    # X0X_TESTS: a shell glob of test names to run (e.g. 'scenario-stab*'); unset runs them all. What the chosen
    # tests need runs too (needed): not counted in RAN, which is how many of the chosen ones there were
    if [ -n "${X0X_TESTS:-}" ]; then
        case "$name" in ${X0X_TESTS}) RAN=$((RAN + 1)) ;; *) needed "$name" || return 0 ;; esac
    fi
    if "$@" > "$OUT/$name.log" 2>&1; then
        echo "  ok   $name"
    else
        echo "  FAIL $name (see $OUT/$name.log)"
        tail -15 "$OUT/$name.log" | sed 's/^/       /'
        FAIL=1
    fi
}
W="-O2 -ffp-contract=off -Wall -Wextra -Wdouble-promotion -Werror"
run fastmath sh -c "$CC -O2 -ffp-contract=off -Wall -Wextra -Werror -o $OUT/fastmath_test tests/host/fastmath_test.c -lm && $OUT/fastmath_test"   # its reference is double on purpose
TB3PO_REF="${TB3PO_REF:-../schwung-tb3po/src/dsp/tb3po.c}"
seq_test() {
    if [ -f "$TB3PO_REF" ]; then
        ref="$(cd "$(dirname "$TB3PO_REF")" && pwd)/$(basename "$TB3PO_REF")"
        $CC -O2 -ffp-contract=off -Wall -Wextra "-DREF_TB3PO=\"$ref\"" -o $OUT/seq_test tests/host/seq_test.c \
            firmware/src/seq/sequencer.c firmware/src/seq/tb3po.c firmware/src/seq/pattern.c || return 1
    else
        echo "(no schwung-tb3po checkout at $TB3PO_REF: the TB-3PO comparison is skipped)"
        $CC -O2 -ffp-contract=off -Wall -Wextra -o $OUT/seq_test tests/host/seq_test.c \
            firmware/src/seq/sequencer.c firmware/src/seq/tb3po.c firmware/src/seq/pattern.c || return 1
    fi
    $OUT/seq_test
}
run sequencer seq_test
run encoder sh -c "$CC -O2 -w -Ifirmware/hal -o $OUT/encoder_test tests/host/encoder_test.c && $OUT/encoder_test"
run bass303_lite sh -c "$CC -std=c99 -O2 -ffp-contract=off -w -Ifirmware/src/dsp -Ifirmware/src -o $OUT/bass303_lite_test tests/host/bass303_lite_test.c firmware/src/dsp/bass303.c -lm && $OUT/bass303_lite_test"
run bass303_drive sh -c "$CC -std=c99 -O2 -ffp-contract=off -w -Ifirmware/src/dsp -Ifirmware/src -o $OUT/bass303_drive_test tests/host/bass303_drive_test.c firmware/src/dsp/bass303.c -lm && $OUT/bass303_drive_test"
# Drive, Volume and the drive type turned while a note sounds: no zipper or click (the slew)
run bass303_slew sh -c "$CC -std=c99 -O2 -ffp-contract=off -w -Ifirmware/src/dsp -Ifirmware/src -o $OUT/bass303_slew_test tests/host/bass303_slew_test.c firmware/src/dsp/bass303.c -lm && $OUT/bass303_slew_test"
run uac sh -c "$CC -O2 -w -Ifirmware/src -Ifirmware/hal -o $OUT/uac_test tests/host/uac_test.c -lm && $OUT/uac_test"
run trs sh -c "$CC -O2 -w -Ifirmware/src -Ifirmware/hal -o $OUT/trs_test tests/host/trs_test.c && $OUT/trs_test"
run undo sh -c "$CC -O2 -Wall -Wextra -Wno-unused-function -o $OUT/undo_test tests/host/undo_test.c && $OUT/undo_test"
run lz sh -c "$CC $W -o $OUT/lz_test tests/host/lz_test.c && $OUT/lz_test"
run chart sh -c "$CC $W -Ifirmware/src -o $OUT/chart_test tests/host/chart_test.c && $OUT/chart_test"
run motion sh -c "$CC $W -o $OUT/motion_test tests/host/motion_test.c firmware/src/seq/motion.c && $OUT/motion_test"
# the DSP tables the tests below include (build/gen, as the host build makes them): a fresh checkout has none yet
if [ ! -f build/gen/x0x_dsp_tables.h ] || [ tools/gen_dsp_tables.py -nt build/gen/x0x_dsp_tables.h ]; then
    mkdir -p build/gen && python3 tools/gen_dsp_tables.py build/gen/x0x_dsp_tables.h >/dev/null   # (or its generator changed)
fi
# the 303 bit for bit as its golden renders (tests/host/dsp_hash.golden): a speed-up changes no sample
run dsp-hash sh -c "$CC $W -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/dsp_hash_test tests/host/dsp_hash_test.c firmware/src/dsp/bass303.c firmware/src/dsp/stab.c firmware/src/dsp/fm.c firmware/src/dsp/sub.c -lm && $OUT/dsp_hash_test tests/host/dsp_hash.golden"
# the STAB: each shape's notes, silence after a release, slides, the same samples in any block sizes
run stab sh -c "$CC -std=c99 -D_DEFAULT_SOURCE -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/stab_test tests/host/stab_test.c firmware/src/dsp/stab.c -lm && $OUT/stab_test"
# the PAD, the same voice with a kind: NOISE, DRIFT, RISE
run pad sh -c "$CC -std=c99 -D_DEFAULT_SOURCE -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/pad_test tests/host/pad_test.c firmware/src/dsp/stab.c -lm && $OUT/pad_test"
# the FM engine (dsp/fm.c): the STAB's and the PAD's second
run fm sh -c "$CC -std=c99 -D_DEFAULT_SOURCE -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/fm_test tests/host/fm_test.c firmware/src/dsp/fm.c -lm && $OUT/fm_test"
# the SUB (dsp/sub.c)
run sub sh -c "$CC -std=c99 -D_DEFAULT_SOURCE -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/sub_test tests/host/sub_test.c firmware/src/dsp/sub.c -lm && $OUT/sub_test"
run stereo sh -c "$CC -O2 -ffp-contract=off -w -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/stereo_test tests/host/stereo_test.c firmware/src/dsp/master.c firmware/src/dsp/fxbus.c -lm && $OUT/stereo_test"
run reverb sh -c "$CC $W -Wno-double-promotion -Ifirmware/src/dsp -Ifirmware/src -Ibuild/gen -o $OUT/reverb_test tests/host/reverb_test.c -lm && $OUT/reverb_test"
run master sh -c "$CC $W -Wno-double-promotion -o $OUT/master_test tests/host/master_test.c firmware/src/dsp/master.c -lm && $OUT/master_test"
for t in bass303; do
    [ -f "tests/host/run_$t.sh" ] && run "$t" sh "tests/host/run_$t.sh"
done
run storage sh -c "$CC -O2 -o $OUT/storage_test tests/storage_test.c && $OUT/storage_test"
run flash-ok sh -c "$CC -std=c99 -Wall -Wextra -Werror -o $OUT/flash_ok_test tests/host/flash_ok_test.c && $OUT/flash_ok_test"   # firmware/hal/fm1_flash_ok.h: the flash parts the storage may use
# backup and restore over USB (firmware/src/backup.c) on storage.c over a simulated flash: the stream's frames, a
# restore refused, cut or damaged changing nothing, SEL restoring it all, a power cut at each write: the old project
# or the new, whole. Then tools/x0x_backup.py against a simulated X0X, on that image
run backup sh -c "$CC -std=c99 -Wall -Wextra -Werror -Wno-unused-function -O2 -o $OUT/backup_test tests/backup_test.c && $OUT/backup_test $OUT/backup.x0b"
run x0x-backup python3 tests/x0x_backup_test.py $OUT/backup.x0b
# the web backup page (web/backup/index.html): the same bytes as x0x_backup.py's on that conversation, replayed;
# then a simulated X0X: a backup and a restore byte for byte, STOP FIRST, HOME, a damaged or another firmware's file
# not sent
if command -v node >/dev/null 2>&1; then
    run backup-page sh -c "python3 tests/x0x_backup_record.py $OUT/backup.x0b $OUT/backup_transcript.json && \
        node tests/host/backup_page_test.mjs $OUT/backup_transcript.json"
    # the web installer's handshake (web/fm1ota.js): an X0X that answers M-UPGRADE 3.11's query short and its whole
    # identity to the one with 01, older builds, M-VAVE's firmware, the loader
    run installer-hs node tests/host/installer_hs_test.mjs
fi
# the M-UPGRADE handshake (firmware/src/ota.c): a release's identity cut to NAME_ and three digits for the plain
# query (M-UPGRADE 3.11), the whole one for the query with body 01; a dev build's; the update loader's, whole
for m in long short loader; do
    case $m in long) f="" ;; short) f="-DTEST_ID='\"FM-1_900\"'" ;; loader) f="-DFELUCCA_LOADER=1" ;; esac
    run "ota-hs-$m" sh -c "$CC -std=c11 -O1 -Wall -Wextra -Werror -Wno-unused-function $f -o $OUT/ota_hs_$m tests/ota_hs_test.c && $OUT/ota_hs_$m"
done
# the update path, against the firmware package (Felucca's tests; needs ./build.sh)
if [ -f build/x0x.fwsc ]; then
    run ota-entry sh -c "$CC -o $OUT/ota_test tests/ota_test.c && $OUT/ota_test build/x0x.fwsc"
    if [ -z "${AC79_SDK:-}" ]; then
        skipnote update-loader "(needs AC79_SDK, as the build)"
    else
    run update-loader sh -c "head -c 200000 build/x0x.bin > $OUT/old_app.bin && \
        python3 tools/fm1pkg_make.py $OUT/old_app.bin build/loader/ota.bin $OUT/old.fwsc >/dev/null && \
        $CC -o $OUT/ldr_test tests/ldr_test.c && $OUT/ldr_test $OUT/old.fwsc build/x0x.fwsc"
    fi
    run installer python3 tests/install_test.py
else
    skipnote ota-entry "(no build/x0x.fwsc: run ./build.sh, the update-path tests need it)"
fi
run host-build sh host/build_host.sh
# the MCP server (tools/x0x_mcp.py): a JSON-RPC round trip, an unknown tool, a scenario, a render compared
run mcp python3 tests/host/x0x_mcp_test.py
# the FM-1's play tools: a chart as timed notes, channel messages only, the CC names the firmware's (no MIDI, no mido)
run fm1-play python3 tests/host/fm1_play_test.py
run songs python3 tests/host/x0x_song_test.py
# a song built into a backup and imported back, on a base too; the song file edits (tools/x0x_song.py)
run song-build python3 tests/host/x0x_song_build_test.py
# the MIDI CC map (engine.c): every CC its pot's own (or an alias), a value out and
# back in unchanged (after the host build: the engine needs its generated tables)
ENG_U="$(echo firmware/src/dsp/bass303.c firmware/src/dsp/stab.c firmware/src/dsp/fm.c firmware/src/dsp/sub.c \
    firmware/src/dsp/fxbus.c firmware/src/dsp/master.c firmware/src/seq/sequencer.c firmware/src/seq/tb3po.c \
    firmware/src/seq/pattern.c firmware/src/seq/motion.c firmware/src/app/engine.c)"
run midicc sh -c "$CC -O2 -ffp-contract=off -std=c99 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -DX0X_HOST \
    -Ifirmware/src -Ifirmware/src/dsp -Ibuild/gen -o $OUT/midicc_test tests/host/midicc_test.c $ENG_U -lm && $OUT/midicc_test"
if command -v emcc >/dev/null 2>&1 && command -v node >/dev/null 2>&1; then   # the browser build, when it can be built
    printf 'wav emu_ref.wav\nwait 500\ntap PLAY\ntapkey w0\ntapkey w8\nwait 3000\nwavstop\n' > build/host/emu_ref.x0x
    run emu sh -c "sh web/emu/build.sh >/dev/null 2>&1 && build/host/x0x_host build/host/emu_ref.x0x build/host >/dev/null && \
        node tests/host/emu_test.mjs build/emu/x0x.wasm build/host/emu_ref.wav"
fi
for s in tests/scenarios/*.x0x; do
    n=$(basename "$s" .x0x)
    mkdir -p "build/scenarios/$n"
    run "scenario-$n" build/host/x0x_host "$s" "build/scenarios/$n"
done
if [ -n "${X0X_TESTS:-}" ] && [ $RAN -eq 0 ]; then
    echo "no test matches X0X_TESTS=$X0X_TESTS"
    FAIL=1
fi
[ $FAIL -eq 0 ] && echo "all tests passed" || echo "TESTS FAILED"
exit $FAIL
