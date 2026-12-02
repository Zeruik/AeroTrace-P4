#pragma once
#include <stdbool.h>
#include <stdint.h>
#define RADIO_LIMIT 24
typedef struct {
	char ssid[33];
	int rssi;
	bool open;
} radio_ap_t;
typedef struct {
	radio_ap_t aps[RADIO_LIMIT];
	int count;
	char connected[33], status[64];
	bool busy, synced;
	unsigned version;
} radio_view_t;
void radio_init(bool automatic);
bool radio_view(radio_view_t *out, unsigned last);
void radio_scan(void);
void radio_join(const radio_ap_t *ap, const char *password);
void radio_drop(bool forget);
void radio_auto(bool on);
