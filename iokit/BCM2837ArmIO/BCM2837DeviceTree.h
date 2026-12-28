/*
 * BCM2837DeviceTree - asks the firmware's own device tree what is wired to a
 * controller. The three boards differ only in it: a Pi 3B and 3B+ have the
 * radio as child "wifi" of the Arasan controller and "bluetooth" of the PL011
 * (Linux bcm283x-rpi-wifi-bt.dtsi), a Pi 2B v1.2 has neither, and those pins
 * go elsewhere there.
 */
#ifndef _BCM2837DEVICETREE_H
#define _BCM2837DEVICETREE_H

#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>
#include <string.h>

class BCM2837DeviceTree {
public:
	static bool hasChild(IORegistryEntry *node, const char *name)
	{
		OSIterator *it = node->getChildIterator(gIODTPlane);
		if (it == NULL) {
			return false;
		}
		size_t n = strlen(name);
		bool found = false;
		while (OSObject *o = it->getNextObject()) {
			IORegistryEntry *child = OSDynamicCast(IORegistryEntry, o);
			const char *c = child != NULL ? child->getName(gIODTPlane) : NULL;
			if (c != NULL && strncmp(c, name, n) == 0 && (c[n] == '\0' || c[n] == '@')) {
				found = true;
				break;
			}
		}
		it->release();
		return found;
	}
};

#endif /* _BCM2837DEVICETREE_H */
