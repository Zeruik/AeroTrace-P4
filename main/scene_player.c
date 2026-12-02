#include "scene_player.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdlib.h>

typedef struct {
	wind_state_t state;
	unsigned generation;
	bool observation;
} work_t;
typedef struct {
	uint16_t *pixels;
	unsigned generation, render_us;
} result_t;
static QueueHandle_t requests, results, available;
/* One surface belongs to LVGL. The paint core owns a second surface and can
   publish to a third while the GUI is refreshing. Stale unpublished frames
   return to the pool. Only the GUI can release the surface currently on screen.
 */
static void paint_task(void *arg) {
	work_t work, latest;
	for (;;) {
		xQueueReceive(requests, &work, portMAX_DELAY);
		uint16_t *pixels;
		xQueueReceive(available, &pixels, portMAX_DELAY);
		if (xQueueReceive(requests, &latest, 0) == pdTRUE)
			work = latest;
		int64_t start = esp_timer_get_time();
		wind_render(pixels, &work.state, work.observation);
		result_t result = {pixels, work.generation,
						   (unsigned)(esp_timer_get_time() - start)},
				 old;
		if (xQueueReceive(results, &old, 0) == pdTRUE)
			xQueueSend(available, &old.pixels, portMAX_DELAY);
		xQueueSend(results, &result, portMAX_DELAY);
	}
}
bool scene_player_start(void) {
	uint16_t *buffers[2] = {NULL, NULL};
	requests = xQueueCreate(1, sizeof(work_t));
	results = xQueueCreate(1, sizeof(result_t));
	available = xQueueCreate(3, sizeof(uint16_t *));
	if (requests && results && available) {
		for (unsigned i = 0; i < 2; i++) {
			buffers[i] =
				heap_caps_aligned_calloc(128, 1, VIEW_W * VIEW_BUFFER_H * 2,
										 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
			if (buffers[i])
				xQueueSend(available, &buffers[i], 0);
		}
		if (buffers[0] && buffers[1] &&
			xTaskCreatePinnedToCore(paint_task, "wind_field", 8192, NULL, 4,
									NULL, 1) == pdPASS)
			return true;
	}
	if (requests)
		vQueueDelete(requests);
	if (results)
		vQueueDelete(results);
	if (available)
		vQueueDelete(available);
	free(buffers[0]);
	free(buffers[1]);
	return false;
}
bool scene_player_request(const wind_state_t *s, bool observation,
						  unsigned generation) {
	work_t work = {*s, generation, observation};
	return xQueueOverwrite(requests, &work) == pdTRUE;
}
bool scene_player_collect(uint16_t **shown, unsigned generation, unsigned *us) {
	result_t result;
	if (xQueueReceive(results, &result, 0) != pdTRUE)
		return false;
	*us = result.render_us;
	if (result.generation != generation) {
		xQueueSend(available, &result.pixels, portMAX_DELAY);
		return false;
	}
	uint16_t *old = *shown;
	*shown = result.pixels;
	xQueueSend(available, &old, portMAX_DELAY);
	return true;
}
