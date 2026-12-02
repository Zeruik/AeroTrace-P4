#pragma once
#include <stdbool.h>
#include <stdint.h>

#define VIEW_W 1024
#define HOME_VIEW_H 334
#define OBS_VIEW_H 468
#define VIEW_BUFFER_H 472
typedef struct {
	float fan_level;
	float yaw, target, spin, fog, rotor, travel, phase, camera, camera_goal,
		tilt, tilt_goal;
	float touch_x, touch_y, touch_age;
	bool fan, smoke, gallery;
	float smoke_cells[69];
} wind_state_t;

void wind_advance(wind_state_t *state, float seconds);
void wind_render(uint16_t *pixels, const wind_state_t *state, bool observation);
void wind_boot_frame(uint16_t *pixels, float progress, float seconds);
void wind_touch(wind_state_t *state, int x, int y);
#ifdef WIND_PANEL_ACCEPTANCE
void wind_profile(unsigned us[5]);
#endif
