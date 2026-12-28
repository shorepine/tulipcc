#!/bin/sh
# Build and run the host tests of the AMYboard firmware: MicroPython + AMY +
# the tulip modules in one process, no hardware, no Rack SDK.
#
#   cd tulip/vcvrack && make -f Makefile.mp -j8 && test/run_host_tests.sh
#
# The firmware keeps its files under $HOME/Documents/AMYboard, and
# sysex_smoke WRITES a sketch.py there, so this runs with HOME pointed at a
# scratch directory. Set AMYBOARD_TEST_HOME to choose it.
set -e
cd "$(dirname "$0")/.."
HOME="${AMYBOARD_TEST_HOME:-$(mktemp -d)}"
export HOME
mkdir -p "$HOME/Documents"

AR_LIB=build-mp/tulip/obj/libamyboardmp.a
CFL="-I../../amy/src -I../shared -DAMY_NO_MINIAUDIO -DGAMMA9001 -DAMYBOARD_VCV -O2"
if [ "$(uname)" = "Darwin" ]; then
    LDL="-lm -lpthread -framework CoreMIDI -framework CoreFoundation"
else
    LDL="-lm -lpthread -ldl -lasound"
fi
${CC:-cc} $CFL -o test/board_smoke test/board_smoke.c src/amy_stubs.c src/vcv_midi.c $AR_LIB $LDL
${CC:-cc} $CFL -o test/sysex_smoke test/sysex_smoke.c src/amy_stubs.c $AR_LIB $LDL
${CC:-cc} $CFL -o test/sequencer_smoke test/sequencer_smoke.c src/amy_stubs.c $AR_LIB $LDL
${CC:-cc} $CFL -o test/link_smoke test/link_smoke.c src/amy_stubs.c $AR_LIB $LDL

fail=0
echo "== board_smoke";     ./test/board_smoke     > "$HOME/board.log" 2>&1     || fail=1
grep -q "clean exit" "$HOME/board.log" || fail=1
tail -3 "$HOME/board.log"
echo "== sysex_smoke";     ./test/sysex_smoke     > "$HOME/sysex.log" 2>&1     || fail=1
grep -q "overall: PASS" "$HOME/sysex.log" || fail=1
grep "==" "$HOME/sysex.log" | tail -8
echo "== sequencer_smoke"; ./test/sequencer_smoke > "$HOME/sequencer.log" 2>&1 || fail=1
grep -E "  ok |  FAIL |all ok|FAILURES" "$HOME/sequencer.log"
echo "== link_smoke";      ./test/link_smoke      > "$HOME/link.log" 2>&1      || fail=1
grep -E "  ok |  FAIL |all ok|FAILURES" "$HOME/link.log"
[ $fail = 0 ] && echo "ALL HOST TESTS PASS" || { echo "HOST TESTS FAILED (logs in $HOME)"; exit 1; }
