/*
 * The driver's own records of a scan, a join and the link. The menus never see
 * them: they talk apple80211 (IO80211Family's apple80211_ioctl.h), which
 * BCM43430Wifi::apple80211Request() answers from these.
 */
#ifndef _BCM43430WIFISHARED_H
#define _BCM43430WIFISHARED_H

#include <stdint.h>

enum {
	kWifiBlobFirmware = 0,
	kWifiBlobNvram    = 1,
	kWifiBlobClm      = 2,
};

#define kWifiChunkMax 4096

enum {
	kWifiStateNone    = 0,  // driver started, chip not probed yet
	kWifiStateProbed  = 1,  // SDIO up, chip identified, waiting for firmware
	kWifiStateLoading = 2,  // firmware upload in progress
	kWifiStateUp      = 3,  // firmware running
	kWifiStateFailed  = 4,
};

enum {
	kWifiSecPrivacy = 1 << 0,  // capability privacy bit
	kWifiSecWPA2    = 1 << 1,  // RSN IE present
	kWifiSecWPA     = 1 << 2,  // WPA vendor IE present
};

typedef struct {
	char     ssid[33];
	uint8_t  bssid[6];
	uint8_t  channel;
	int16_t  rssi;
	uint16_t security;
	uint16_t capability;    // 802.11 capability field
	uint16_t beacon_int;    // in time units
} wifi_scan_entry;

#define kWifiMaxScan 64

typedef struct {
	uint32_t count;
	wifi_scan_entry entries[kWifiMaxScan];
} wifi_scan_results;

typedef struct {
	char ssid[33];
	uint8_t bssid[6];      // the access point asked for, all zero for any
	char passphrase[65];   // empty = open network; 8-63 chars = WPA2-PSK passphrase; 64 hex = PSK
} wifi_join;

typedef struct {
	uint32_t state;        // kWifiState*
	uint32_t associated;   // 1 when the link is up (and keyed, for WPA2)
	char     ssid[33];
	uint8_t  bssid[6];
	uint8_t  mac[6];
	int32_t  rssi;
	uint32_t chipid;
	uint32_t chiprev;
	char     fwversion[128];
	char     lasterror[96];
	uint32_t radio_off;    // 1 after Power(0): firmware loaded, radio down
	// The rest are filled only while associated (GET_BSS_INFO, GET_RATE).
	uint32_t channel;      // control channel (2.4 GHz on the 43430; 2.4 or 5 GHz on the 43455)
	int32_t  noise;        // dBm, 0 if unknown
	uint32_t rate_kbps;    // current transmit rate
	uint32_t ht;           // 1 if the BSS is 802.11n capable
	uint32_t security;     // kWifiSecWPA2 for a WPA2-PSK join, 0 for an open one
} wifi_status;

#endif /* _BCM43430WIFISHARED_H */
