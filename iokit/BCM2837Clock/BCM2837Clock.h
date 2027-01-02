/*
 * BCM2837Clock - ARM clock, temperature and throttling of the BCM2837 boards.
 *
 * Adapted to IOKit from FreeBSD's sys/arm/broadcom/bcm2835/bcm2835_cpufreq.c
 * (Copyright (C) 2013-2015 Daisuke Aoyama <aoyama@peach.ne.jp>, BSD-2-Clause):
 * the same firmware requests and clock ids. The kernel is Darwin's; only the
 * way to talk to this chip comes from there.
 *
 * Why it exists: the firmware runs the ARM at full speed only for the first
 * seconds (config.txt "initial_turbo", "until cpufreq sets a frequency").
 * With no driver asking, the cores then stay at arm_freq_min, 600 MHz, instead
 * of 900 (Pi 2B v1.2), 1200 (3B) or 1400 MHz (3B+). config.txt force_turbo=1
 * covers the usual image; this driver covers a card whose config.txt was
 * edited, and tells programs what the clock really is.
 * They read it, with the temperature and the power warnings, in the sysctls
 * kern.pd_soc.{temperature,arm_clock,arm_clock_max,throttled}; writing
 * kern.pd_soc.display_blank turns the screen off and on.
 *
 * No board table: the maximum comes from the firmware, which knows the board.
 * The firmware keeps the last word: it lowers the clock by itself when hot or
 * on a weak supply. Idle cores wait in WFI, so full speed costs little at rest.
 *
 * The core clock is left alone: the mini UART and SDHOST divide it.
 *
 * Read through the registry (class BCM2837Clock):
 *   ArmClockHz, ArmClockMinHz, ArmClockMaxHz   Hz
 *   Temperature, TemperatureLimit              thousandths of a degree C
 *   Throttled                                  the firmware's flags, below
 */
#ifndef _BCM2837CLOCK_H
#define _BCM2837CLOCK_H

#include <IOKit/IOService.h>
#include <kern/thread_call.h>

class BCM2837Clock : public IOService {
	OSDeclareDefaultStructors(BCM2837Clock);

public:
	// Creates the one instance under `parent`; called by BCM2837ArmIO.
	static void publish(IOService *parent);

	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;

	// "Get throttled" flags; the same flags << 16 mean "since power-on".
	enum {
		kUnderVoltage   = 1u << 0,
		kArmCapped      = 1u << 1,
		kThrottled      = 1u << 2,
		kSoftTempLimit  = 1u << 3,
	};

private:
	static void tick(thread_call_param_t self, thread_call_param_t);
	void update();
	void publishNumber(const char *key, uint32_t value);

	thread_call_t fCall;
	uint32_t fMaxHz;
	uint32_t fClockHz;
	uint32_t fThrottled;
	uint32_t fRefused;      // requests in a row that changed nothing
};

#endif
