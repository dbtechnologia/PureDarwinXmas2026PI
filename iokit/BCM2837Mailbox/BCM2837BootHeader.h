/*
 * Lines of the kernel's boot header that the BCM2837 drivers fill in: the fixed
 * area at the top of the text screen, beside the mascot. The numbers are XNU's
 * VC_BOOT_HEADER_* (osfmk/console/video_console.c, added by
 * patches/puredarwin-bcm2837-xnu-board.patch).
 */
#ifndef _BCM2837_BOOT_HEADER_H_
#define _BCM2837_BOOT_HEADER_H_

enum {
	kBootHeaderCard    = 8,
	kBootHeaderUSB     = 10,
	kBootHeaderNetwork = 11,
};

extern "C" void vc_boot_header_set(unsigned int line, const char *text);

#endif /* _BCM2837_BOOT_HEADER_H_ */
