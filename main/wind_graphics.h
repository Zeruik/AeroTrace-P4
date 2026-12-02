#pragma once
#include "wind_scene.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

typedef struct {
	float x, y, depth;
} projected_t;
typedef struct {
	float ca, sa, ce, se, ox, oy, zoom;
	int height;
} camera_t;
static inline float bound(float v, float lo, float hi) {
	return fminf(hi, fmaxf(lo, v));
}
static inline uint16_t color565(unsigned r, unsigned g, unsigned b) {
	return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}
static inline void *art_alloc(size_t n) {
#ifdef ESP_PLATFORM
	return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
	return calloc(1, n);
#endif
}
static inline projected_t project3(const camera_t *c, float x, float y,
								   float z) {
	float across = c->ca * x + c->sa * y, away = -c->sa * x + c->ca * y;
	float depth = away * c->ce + z * c->se;
	float scale = c->zoom * (1.0f + .00024f * depth);
	return (projected_t){c->ox + across * scale,
						 c->oy + (away * c->se - z * c->ce) * scale, depth};
}
void wind_model_draw(uint16_t *destination, const camera_t *camera, float yaw,
					 float phase, float reveal);
