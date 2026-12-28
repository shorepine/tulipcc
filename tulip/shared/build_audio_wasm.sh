#!/bin/bash
# build_audio_wasm.sh -- build the web builds' audio engine: amy/build/amy.js
# and amy.wasm.
#
# On the web AMY runs as its own wasm in an AudioWorklet, apart from
# MicroPython. It is AMY's `make web` with Tulip's sequencer compiled in
# (tsequencer.c, without its Python half): AMY itself only plays a message at
# the time it is given. Every web build (tulip/web, tulip/amyboardweb,
# amyrepl) uses this in place of a bare `make web` in amy/.
#
# Any arguments are passed on to make.
set -e
SHARED="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
AMY="$(cd "$SHARED/../../amy" && pwd)"
# make cannot see that the flags changed: an amy.js left by a bare `make web`
# has no sequencer in it and would look up to date. (The other way round, a
# bare `make web` in amy/ after this keeps ours: rm amy/build/amy.js first.)
if [ -f "$AMY/build/amy.js" ] && [ ! -f "$AMY/build/.tulip_audio_wasm" ]; then
    rm -f "$AMY/build/amy.js" "$AMY/build/amy.wasm"
fi
mkdir -p "$AMY/build" && touch "$AMY/build/.tulip_audio_wasm"
make -C "$AMY" web "$@" \
    WEB_EXTRA_SOURCES="$SHARED/tsequencer.c" \
    WEB_EXTRA_CFLAGS="-I$SHARED -I$AMY/src -DTULIP_AUDIO_WASM -DAMY_WEB_CONFIG_HOOK=tulip_audio_wasm_config -DAMY_WEB_MAIN_LOOP_HOOK=tulip_audio_wasm_main_loop"
