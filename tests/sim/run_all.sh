#!/bin/bash
# Runs the firmware in rp2040js against simulated XL/XE and 400/800 cartridge
# buses (see bus_sim.mjs). Needs node >= 18; run ../../build.sh first.
#   ./run_all.sh [new.uf2] [upstream.uf2]
set -u
cd "$(dirname "$0")"
NEW="${1:-../../build/a8_pico_cart.uf2}"
NEWMAP="${NEW%.uf2}.elf.map"
OLD="${2:-../../build/baseline/a8_pico_cart.uf2}"
[ -d node_modules/rp2040js ] || npm install --no-audit --no-fund >/dev/null
[ -f bootrom.ts ] || curl -fsSL -o bootrom.ts https://raw.githubusercontent.com/wokwi/rp2040js/main/demo/bootrom.ts
PAL=$(node -e 'console.log(1e9/1773447)')
fails=0
run() { node --max-old-space-size=4096 bus_sim.mjs "$@" || { echo "  ^^^ UNEXPECTED RESULT"; fails=$((fails+1)); }; echo; }

echo "### this firmware"
# RD5 high first thing in main(), and kept high until the menu is served;
# reset=por: after a power-on the cart measures until 200ms, then serves
run "$NEW" ras expect-pass "$NEWMAP" rd5by=1 reset=por readyby=300
run "$NEW" ras expect-pass "$NEWMAP" td=70
run "$NEW" ras expect-pass "$NEWMAP" td=130
run "$NEW" ras expect-pass "$NEWMAP" period="$PAL"
run "$NEW" ras expect-pass "$NEWMAP" tads=200
run "$NEW" xl expect-pass "$NEWMAP" reset=por
run "$NEW" xl expect-pass "$NEWMAP" period="$PAL"
# CCTL settling late (on the 800 it passes one more decoder than S4/S5)
run "$NEW" ras expect-pass "$NEWMAP" cctl=120
# the Atari's clock still settling when the cart measures it
run "$NEW" ras expect-pass "$NEWMAP" wobble=20 reset=por
# ... starting late (pin S high meanwhile), and not at all: the menu is
# served by ~250ms after the Pico's boot whatever happens (RD5 high from 0)
run "$NEW" ras expect-pass "$NEWMAP" clockstart=150 readyby=300 rd5by=1 reset=por
run "$NEW" ras expect-pass "$NEWMAP" clockstart=2000 readyonly readyby=300 rd5by=1 reset=por
# a misread command byte that would switch the cart off ($FF with nothing chosen)
run "$NEW" ras expect-pass "$NEWMAP" badcmd
# the menu's bus timing scan: the cart finds its sample point with the menu
# echoing reads back; it must never drive RAM cycles, even past the eye's edge
run "$NEW" ras expect-pass "$NEWMAP" scan maxms=600
run "$NEW" ras expect-pass "$NEWMAP" scan maxms=600 td=130
run "$NEW" ras expect-pass "$NEWMAP" scan maxms=600 tads=200
run "$NEW" xl expect-pass "$NEWMAP" scan maxms=600
if [ -f flashfs.img ]; then
	echo "### the menu's first commands against a real flash file system (tests/run_tests.sh builds flashfs.img)"
	run "$NEW" ras expect-pass "$NEWMAP" fs=flashfs.img dirtest=3:ALPHA.CAR reset=por
	run "$NEW" ras expect-pass "$NEWMAP" fs=flashfs.img dirtest=3:ALPHA.CAR cctl=120
	run "$NEW" xl expect-pass "$NEWMAP" fs=flashfs.img dirtest=3:ALPHA.CAR
fi
echo "### cartridge emulation loops (white box: cart_ram filled with a pattern)"
for e in emulate_standard_8k emulate_XEGS_32k:0 emulate_atarimax_128k emulate_megacart:64 feed_XEX_loader emulate_atr400; do
	run "$NEW" ras expect-pass "$NEWMAP" engine=$e
	run "$NEW" xl expect-pass "$NEWMAP" engine=$e
done
echo "### control: the XL/XE (= upstream) loop on a 400/800 bus must fail"
run "$NEW" ras expect-fail "$NEWMAP" engine=emulate_XEGS_32k:0 fn=emulate_XEGS_32k
run "$NEW" ras expect-fail "$NEWMAP" engine=emulate_atr400 fn=emulate_atr400
echo "### 400/800 ATR mode bus loop at the timing margins"
run "$NEW" ras expect-pass "$NEWMAP" engine=emulate_atr400 td=70
run "$NEW" ras expect-pass "$NEWMAP" engine=emulate_atr400 td=130
run "$NEW" ras expect-pass "$NEWMAP" engine=emulate_atr400 period="$PAL"
run "$NEW" ras expect-pass "$NEWMAP" engine=emulate_atr400 tads=200
if [ -f "$OLD" ]; then
	echo "### upstream firmware (control: should fail on the 400/800 bus, pass on XL)"
	# checked against upstream's own menu ROM: this fork's has changed since
	UPROM="$(mktemp)"
	git show "fb0b361:source/Pico VSCode Project/a8_pico_cart/rom.h" > "$UPROM"
	run "$OLD" ras expect-fail "" rom="$UPROM"
	run "$OLD" xl expect-pass "" rom="$UPROM"
	rm -f "$UPROM"
fi
echo "$fails unexpected result(s)"
exit $fails
