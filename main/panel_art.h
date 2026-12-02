#pragma once
#include "lvgl.h"
typedef enum {
	ART_BRAND,
	ART_HOME,
	ART_ORBIT,
	ART_WIFI,
	ART_SETTINGS,
	ART_FAN,
	ART_SMOKE,
	ART_PLAY,
	ART_POWER,
	ART_SUN,
	ART_VOLUME,
	ART_RADAR,
	ART_WAVE,
	ART_IMPULSE,
	ART_DISK,
	ART_RAMP,
	ART_STREAM
} field_art_t;
lv_obj_t *field_art(lv_obj_t *parent, int x, int y, int w, int h,
					field_art_t kind, unsigned color);
void field_level(lv_obj_t *o, int percent);
