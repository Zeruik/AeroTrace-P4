#pragma once
#include "wind_scene.h"
bool scene_player_start(void);
bool scene_player_request(const wind_state_t *state, bool observation,
						  unsigned generation);
bool scene_player_collect(uint16_t **displayed, unsigned generation,
						  unsigned *render_us);
