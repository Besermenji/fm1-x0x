#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the X0X host simulator (the whole app on this machine) into build/host/x0x_host.
# Same sources as the firmware, -ffp-contract=off like the device (no fused multiply-add).
set -e
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
mkdir -p build/gen build/host
# a generated header is made again when it is missing or its generator is newer (the tables the firmware build makes)
if [ ! -f build/gen/felucca_font.h ] || [ tools/gen_font.py -nt build/gen/felucca_font.h ]; then
    python3 tools/gen_font.py build/gen/felucca_font.h >/dev/null
fi
if [ ! -f build/gen/x0x_dsp_tables.h ] || [ tools/gen_dsp_tables.py -nt build/gen/x0x_dsp_tables.h ]; then
    python3 tools/gen_dsp_tables.py build/gen/x0x_dsp_tables.h >/dev/null
fi
python3 tools/gen_words.py firmware/words.tsv web/words build/gen/ann_words.h >/dev/null
U="firmware/src/dsp/bass303.c firmware/src/dsp/stab.c firmware/src/dsp/fm.c firmware/src/dsp/sub.c firmware/src/dsp/fxbus.c firmware/src/dsp/master.c firmware/src/seq/sequencer.c firmware/src/seq/tb3po.c
   firmware/src/seq/pattern.c firmware/src/seq/motion.c firmware/src/app/engine.c"
# shellcheck disable=SC2086
$CC -O2 -ffp-contract=off -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
    -DX0X_HOST ${X0X_HOST_DEFS:-} -Ifirmware/src -Ifirmware/src/dsp -Ibuild/gen -o ${X0X_HOST_OUT:-build/host/x0x_host} host/x0x_host.c $U -lm
echo "host: build/host/x0x_host"
