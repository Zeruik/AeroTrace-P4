#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef struct {
	uint8_t brightness, volume, muted, network, automatic, speed, accent, light;
} prefs_t;
enum { SFX_TOUCH, SFX_ZERO, SFX_FAN_ON, SFX_FAN_OFF, SFX_SMOKE, SFX_READY };
void board_services_init(void);
prefs_t *board_prefs(void);
bool board_save_prefs(void);
bool board_audio_ready(void);
void board_tone(int effect);
bool board_preview_write(const char *bytes, size_t count);
void board_set_brightness(int percent);
int board_flash_mib(void);
int board_app_kib(void);
int board_slot_kib(void);
int board_free_psram_kib(void);
bool board_clock(char out[12]);
bool board_usb_synced(void);
