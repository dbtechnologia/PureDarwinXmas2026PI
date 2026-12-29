#include "BCM2837Clock.h"
#include "BCM2837Mailbox.h"

#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <sys/sysctl.h>

#define super IOService

OSDefineMetaClassAndStructors(BCM2837Clock, IOService);

// Property tags and clock ids: Linux include/soc/bcm2835/raspberrypi-firmware.h,
// FreeBSD bcm2835_firmware.h.
static const uint32_t kTagGetMaxClockRate = 0x00030004;
static const uint32_t kTagGetMinClockRate = 0x00030007;
static const uint32_t kTagGetTemperature  = 0x00030006;
static const uint32_t kTagGetMaxTemp      = 0x0003000a;
static const uint32_t kTagGetThrottled    = 0x00030046;
static const uint32_t kTagGetClockRate    = 0x00030002;
static const uint32_t kTagBlankScreen     = 0x00040002;
static const uint32_t kClockIdARM         = 3;

static const uint32_t kTickMs = 5000;
static const uint32_t kMaxRefused = 3;

// {id} in, {id, value} out: every "get" request used here has this form.
static uint32_t
get(uint32_t tag, uint32_t id)
{
	uint32_t words[2] = { id, 0 };
	uint32_t resp = 0;
	if (!BCM2837Mailbox::propertyTagWords(tag, words, 2, &resp) || (resp & 0x80000000u) == 0) {
		return 0;
	}
	return words[1];
}

// One word both ways. The request value asks for no "since power-on" flag to be cleared.
static bool
getThrottled(uint32_t *flags)
{
	uint32_t word = 0, resp = 0;
	if (!BCM2837Mailbox::propertyTagWords(kTagGetThrottled, &word, 1, &resp) ||
	    (resp & 0x80000000u) == 0) {
		return false;
	}
	*flags = word;
	return true;
}

/*
 * kern.pd_soc: the same facts for programs, asked of the firmware at the time
 * they are read (Settings, Activity). BSDKernel exports the kern node to
 * extensions, not hw.
 */
static int
sysctlNumber(struct sysctl_oid *oidp, void *, int tag, struct sysctl_req *req)
{
	uint32_t value = get((uint32_t)tag, tag == (int)kTagGetTemperature ? 0 : kClockIdARM);
	if (value == 0) {
		return ENOTSUP;
	}
	return sysctl_handle_int(oidp, &value, 0, req);
}

static int
sysctlThrottled(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
	uint32_t flags = 0;
	if (!getThrottled(&flags)) {
		return ENOTSUP;
	}
	return sysctl_handle_int(oidp, &flags, 0, req);
}

/*
 * 1 turns the HDMI picture off, 0 on again. With hdmi_blanking=1 in config.txt
 * the firmware stops the signal too and the monitor goes to standby. The
 * compositor writes it, as the person at the console.
 */
static int
sysctlBlank(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
	static uint32_t blank;
	uint32_t wanted = blank;
	int error = sysctl_handle_int(oidp, &wanted, 0, req);
	if (error != 0 || req->newptr == USER_ADDR_NULL) {
		return error;
	}
	uint32_t word = wanted != 0, resp = 0;
	if (!BCM2837Mailbox::propertyTagWords(kTagBlankScreen, &word, 1, &resp) ||
	    (resp & 0x80000000u) == 0) {
		return ENOTSUP;
	}
	blank = wanted != 0;
	return 0;
}

SYSCTL_DECL(_kern);
SYSCTL_NODE(_kern, OID_AUTO, pd_soc, CTLFLAG_RD | CTLFLAG_LOCKED, 0, "BCM2837 firmware readings");
SYSCTL_PROC(_kern_pd_soc, OID_AUTO, temperature, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    0, (int)kTagGetTemperature, sysctlNumber, "IU", "millidegrees Celsius");
SYSCTL_PROC(_kern_pd_soc, OID_AUTO, arm_clock, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    0, (int)kTagGetClockRate, sysctlNumber, "IU", "Hz");
SYSCTL_PROC(_kern_pd_soc, OID_AUTO, arm_clock_max, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    0, (int)kTagGetMaxClockRate, sysctlNumber, "IU", "Hz");
SYSCTL_PROC(_kern_pd_soc, OID_AUTO, throttled, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    0, 0, sysctlThrottled, "IU", "the firmware's flags, now and since power-on");
SYSCTL_PROC(_kern_pd_soc, OID_AUTO, display_blank,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    0, 0, sysctlBlank, "IU", "1 while the HDMI picture is off");

static void
registerSysctls(void)
{
	sysctl_register_oid(&sysctl__kern_pd_soc);
	sysctl_register_oid(&sysctl__kern_pd_soc_temperature);
	sysctl_register_oid(&sysctl__kern_pd_soc_arm_clock);
	sysctl_register_oid(&sysctl__kern_pd_soc_arm_clock_max);
	sysctl_register_oid(&sysctl__kern_pd_soc_throttled);
	sysctl_register_oid(&sysctl__kern_pd_soc_display_blank);
}

void
BCM2837Clock::publish(IOService *parent)
{
	BCM2837Clock *clock = OSTypeAlloc(BCM2837Clock);
	if (clock == NULL) {
		return;
	}
	if (clock->init() && clock->attach(parent) && !clock->start(parent)) {
		clock->detach(parent);
	}
	clock->release();       // the registry keeps it
}

void
BCM2837Clock::publishNumber(const char *key, uint32_t value)
{
	OSNumber *now = OSDynamicCast(OSNumber, getProperty(key));
	if (now == NULL || now->unsigned32BitValue() != value) {
		setProperty(key, value, 32);
	}
}

bool
BCM2837Clock::start(IOService *provider)
{
	if (!super::start(provider)) {
		return false;
	}
	fMaxHz = get(kTagGetMaxClockRate, kClockIdARM);
	if (fMaxHz == 0) {
		IOLog("BCM2837Clock: the firmware reports no ARM clock\n");
		return false;
	}
	fCall = thread_call_allocate(tick, this);
	if (fCall == NULL) {
		return false;
	}
	publishNumber("ArmClockMaxHz", fMaxHz);
	publishNumber("ArmClockMinHz", get(kTagGetMinClockRate, kClockIdARM));
	uint32_t limit = get(kTagGetMaxTemp, 0);
	if (limit != 0) {
		publishNumber("TemperatureLimit", limit);
	}
	setName("BCM2837Clock");
	registerSysctls();
	update();
	IOLog("BCM2837Clock: ARM at %u MHz of %u\n", fClockHz / 1000000, fMaxHz / 1000000);
	registerService();
	return true;
}

void
BCM2837Clock::tick(thread_call_param_t self, thread_call_param_t)
{
	((BCM2837Clock *)self)->update();
}

// Runs once from start(), then only from the one thread call it re-arms.
void
BCM2837Clock::update()
{
	uint32_t hz = 0, flags = 0;

	BCM2837Mailbox::getClockRateHz(kClockIdARM, &hz);
	bool haveFlags = getThrottled(&flags);
	bool held = (flags & (kUnderVoltage | kArmCapped | kThrottled | kSoftTempLimit)) != 0;

	// Below the maximum though nothing holds it back: nobody asked. Ask, and
	// stop asking when it makes no difference.
	if (hz != 0 && hz < fMaxHz && !held && fRefused < kMaxRefused) {
		uint32_t before = hz;
		BCM2837Mailbox::setClockRateHz(kClockIdARM, fMaxHz, NULL);
		BCM2837Mailbox::getClockRateHz(kClockIdARM, &hz);
		fRefused = hz > before ? 0 : fRefused + 1;
		if (hz > before) {
			IOLog("BCM2837Clock: ARM raised from %u to %u MHz\n",
			    before / 1000000, hz / 1000000);
		} else if (fRefused == kMaxRefused) {
			IOLog("BCM2837Clock: ARM stays at %u MHz, the firmware keeps it there\n",
			    hz / 1000000);
		}
	}
	fClockHz = hz;
	publishNumber("ArmClockHz", hz);

	uint32_t temperature = get(kTagGetTemperature, 0);
	if (temperature != 0) {
		publishNumber("Temperature", temperature);
	}
	if (haveFlags) {
		uint32_t fresh = flags & ~fThrottled;
		if (fresh & kUnderVoltage) {
			IOLog("BCM2837Clock: supply voltage below 4.63 V, use a stronger power supply\n");
		}
		if (fresh & (kThrottled | kSoftTempLimit)) {
			IOLog("BCM2837Clock: slowed down by the firmware at %u C\n", temperature / 1000);
		}
		fThrottled = flags;
		publishNumber("Throttled", flags);
	}

	uint64_t next;
	clock_interval_to_deadline(kTickMs, kMillisecondScale, &next);
	thread_call_enter_delayed(fCall, next);
}
