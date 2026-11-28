/**
 * Cartridge pin S timing: Atari XL/XE versus Atari 400/800
 *
 * On the XL/XE (and XEGS) cartridge pin S is PHI2. The firmware waits for PHI2
 * to rise, samples the address bus, S4/S5, CCTL and R/W, and answers.
 *
 * On a stock 400 or 800, pin S is NOT PHI2. It carries RASTIME, made on the
 * motherboard (400: Z104C, 74LS10) or personality board (800) as
 *     RASTIME = NAND(PHI1, PHI2 delayed by an LC delay line of ~100ns)
 * so pin S falls with PHI2's falling edge, stays low for only ~100ns, and is
 * high for the rest of the cycle. Its rising edge comes ~100ns into PHI1, about
 * 180ns before PHI2 really rises and before the address bus, S4/S5 and CCTL
 * have settled. Sampling there gives the wrong address, misses cartridge and
 * $D5xx cycles, and can drive the data bus during a CPU write.
 * (400/800 Field Service Manual: 400 motherboard schematic, J108 pin S =
 * "RAS TIME"; 800 motherboard J108/J109 pin S = "RAS"; scope comparison at
 * wudsn.com "Atari 800 fix": "RAS is much shorter low than PHI2".)
 *
 * What both machines share is the falling edge: pin S falls when PHI2 falls.
 * So in "RAS mode" the firmware treats a pin S fall as PHI2 falling and
 * samples the bus just under half a bus cycle later, just before PHI2 rises.
 *
 * The firmware measures pin S at start-up (average low time and period, in
 * core clock cycles) and classifies it here. Kept free of Pico SDK headers so
 * the rule can be unit tested on a PC (tests/test_bus_timing.c).
 */

#ifndef __BUS_TIMING_H__
#define __BUS_TIMING_H__

#include <stdbool.h>
#include <stdint.h>

// The cart runs its core at 250MHz (4ns per cycle). An Atari bus cycle is
// ~559ns NTSC / ~564ns PAL = ~140 cycles. Anything far outside that is noise.
#define BUS_PERIOD_MIN_CYCLES	112
#define BUS_PERIOD_MAX_CYCLES	170

// RAS mode samples the bus this many cycles before half a bus cycle after the
// pin S fall. The firmware sees the fall ~30ns late (the RASTIME gate, the
// input synchronizer and a poll) and the delay loop overshoots by up to ~30ns,
// so this lands ~50ns before PHI2 rises, ~200ns into PHI1: the address bus
// has settled by then (6502A worst case ~140ns plus buffers and decoders;
// 400/800 DRAM row strobes need it ~110ns in) and the cart's data reaches the
// bus as early in PHI2 as the XL/XE code's does, which matters for the 800's
// 74LS243 data buffers. Checked in tests/sim with rp2040js: the address may
// settle up to ~240ns into PHI1, and data is on the bus 180ns before PHI2
// falls, the same as the XL/XE code.
#define BUS_SAMPLE_LEAD_CYCLES	25

// If no select line (S4, S5, CCTL) is active at the sample, RAS mode keeps
// sampling for up to this many more cycles (to ~70ns after PHI2 rises) for
// one that settles late: on the 800, CCTL passes through one more decoder
// than S4/S5. A read found that late is still answered within the 6502's
// data setup time.
#define BUS_SAMPLE_LATE_CYCLES	30

// ...but never sooner than this after pin S rises again: the emulation loops
// need pin S high at the sample to find the end of the bus cycle
#define BUS_SAMPLE_AFTER_RISE_CYCLES	8

typedef struct {
	bool ras_mode;			// true: pin S is RASTIME (stock 400/800)
	uint32_t sample_delay;	// RAS mode: cycles from the pin S fall to sampling the bus
} bus_timing_t;

static inline bus_timing_t bus_timing_classify(uint32_t low_cycles, uint32_t period_cycles)
{
	bus_timing_t t = { false, 0 };
	if (low_cycles == 0 || period_cycles < BUS_PERIOD_MIN_CYCLES || period_cycles > BUS_PERIOD_MAX_CYCLES)
		return t;	// no usable measurement: keep the XL/XE behaviour
	// PHI2 is low for half the cycle; RASTIME is low for well under a third
	if (low_cycles * 3 >= period_cycles)
		return t;
	t.ras_mode = true;
	// PHI2 rises half a cycle after it falls
	t.sample_delay = period_cycles / 2 - BUS_SAMPLE_LEAD_CYCLES;
	if (t.sample_delay < low_cycles + BUS_SAMPLE_AFTER_RISE_CYCLES)
		t.sample_delay = low_cycles + BUS_SAMPLE_AFTER_RISE_CYCLES;
	return t;
}

#endif
