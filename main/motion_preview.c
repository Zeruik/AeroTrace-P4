/* USB movie export uses the P4 JPEG engine only while a computer is recording.
 */
#include "motion_preview.h"
#include "board_services.h"
#include "bsp/esp-bsp.h"
#include "driver/jpeg_encode.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	WIDTH = 1024,
	HEIGHT = 600,
	PADDED_H = 608,
	RECORD_FRAMES = 48,
	INTERVAL_MS = 82
};
typedef struct {
	uint8_t *data;
	uint32_t size, ms;
} shot_t;
typedef struct {
	lv_display_t *display;
	uint8_t *pixels;
} display_mirror_t;
/* Mirror the exact dirty rectangles sent to the LCD. The GUI lock protects the
   mirror while the recorder copies a frame. The callback exists only during
   export. */
static void copy_flush(lv_event_t *e) {
	display_mirror_t *mirror = lv_event_get_user_data(e);
	const lv_area_t *area = lv_event_get_param(e);
	lv_draw_buf_t *buf = lv_display_get_buf_active(mirror->display);
	if (!buf || !area || buf->header.cf != LV_COLOR_FORMAT_RGB565 ||
		area->x1 < 0 || area->y1 < 0 || area->x2 >= WIDTH || area->y2 >= HEIGHT)
		return;
	int w = lv_area_get_width(area), h = lv_area_get_height(area);
	const uint8_t *src = buf->data;
	if (lv_display_get_render_mode(mirror->display) !=
		LV_DISPLAY_RENDER_MODE_PARTIAL)
		src += area->y1 * buf->header.stride + area->x1 * 2;
	uint8_t *dst = mirror->pixels + 2 * (area->y1 * WIDTH + area->x1);
	for (int y = 0; y < h; y++)
		memcpy(dst + y * WIDTH * 2, src + y * buf->header.stride, w * 2);
}
static bool emit_jpeg(unsigned n, const shot_t *shot) {
	static const char alphabet[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char row[780];
	uint32_t hash = 2166136261u;
	for (unsigned i = 0; i < shot->size; i++)
		hash = (hash ^ shot->data[i]) * 16777619u;
	int header = snprintf(row, sizeof(row), "WT-JPEG %u %lu %lu %08lx\n", n,
						  (unsigned long)shot->ms, (unsigned long)shot->size,
						  (unsigned long)hash);
	if (!board_preview_write(row, header))
		return false;
	for (unsigned start = 0; start < shot->size; start += 540) {
		unsigned remaining = shot->size - start,
				 count = remaining < 540 ? remaining : 540;
		const uint8_t *s = shot->data + start;
		int at = snprintf(row, sizeof(row), "WT-B %u %u ", n, start);
		for (unsigned i = 0; i < count; i += 3) {
			unsigned v = (unsigned)s[i] << 16;
			if (i + 1 < count)
				v |= (unsigned)s[i + 1] << 8;
			if (i + 2 < count)
				v |= s[i + 2];
			row[at++] = alphabet[(v >> 18) & 63];
			row[at++] = alphabet[(v >> 12) & 63];
			row[at++] = i + 1 < count ? alphabet[(v >> 6) & 63] : '=';
			row[at++] = i + 2 < count ? alphabet[v & 63] : '=';
		}
		row[at++] = '\n';
		if (!board_preview_write(row, at))
			return false;
	}
	return true;
}
void motion_preview_job(void *requester) {
	shot_t shots[RECORD_FRAMES] = {0};
	int got = 0;
	esp_err_t result = ESP_ERR_NO_MEM;
	jpeg_encoder_handle_t engine = NULL;
	jpeg_encode_engine_cfg_t ec = {.timeout_ms = 1000};
	jpeg_encode_cfg_t cfg = {.width = WIDTH,
							 .height = PADDED_H,
							 .src_type = JPEG_ENCODE_IN_FORMAT_RGB565,
							 .sub_sample = JPEG_DOWN_SAMPLING_YUV422,
							 .image_quality = 81};
	jpeg_encode_memory_alloc_cfg_t input_cfg = {
		.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER};
	jpeg_encode_memory_alloc_cfg_t output_cfg = {
		.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
	size_t in_size = 0, out_size = 0;
	uint8_t *in =
		jpeg_alloc_encoder_mem(WIDTH * PADDED_H * 2, &input_cfg, &in_size);
	uint8_t *out = jpeg_alloc_encoder_mem(220 * 1024, &output_cfg, &out_size);
	display_mirror_t mirror = {
		.pixels = heap_caps_malloc(WIDTH * HEIGHT * 2,
								   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)};
	if (!in || !out || !mirror.pixels)
		goto finish;
	result = jpeg_new_encoder_engine(&ec, &engine);
	if (result != ESP_OK)
		goto finish;
	if (!bsp_display_lock(1500)) {
		result = ESP_ERR_TIMEOUT;
		goto finish;
	}
	lv_draw_buf_t *initial =
		lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
	if (!initial) {
		bsp_display_unlock();
		result = ESP_ERR_NO_MEM;
		goto finish;
	}
	for (int y = 0; y < HEIGHT; y++)
		memcpy(mirror.pixels + y * WIDTH * 2,
			   initial->data + y * initial->header.stride, WIDTH * 2);
	lv_draw_buf_destroy(initial);
	mirror.display = lv_display_get_default();
	lv_display_add_event_cb(mirror.display, copy_flush, LV_EVENT_FLUSH_START,
							&mirror);
	bsp_display_unlock();
	printf("WT-MOTION-START %d\n", RECORD_FRAMES);
	fflush(stdout);
	int64_t begin = esp_timer_get_time();
	for (int i = 0; i < RECORD_FRAMES; i++) {
		int64_t target = begin + (int64_t)i * INTERVAL_MS * 1000;
		int64_t wait = target - esp_timer_get_time();
		if (wait > 2000)
			vTaskDelay(pdMS_TO_TICKS((uint32_t)(wait / 1000)));
		if (!bsp_display_lock(1500)) {
			result = ESP_ERR_TIMEOUT;
			break;
		}
		shots[i].ms = (uint32_t)((esp_timer_get_time() - begin) / 1000);
		memcpy(in, mirror.pixels, WIDTH * HEIGHT * 2);
		bsp_display_unlock();
		for (int y = HEIGHT; y < PADDED_H; y++)
			memcpy(in + y * WIDTH * 2, in + (HEIGHT - 1) * WIDTH * 2,
				   WIDTH * 2);
		result = jpeg_encoder_process(engine, &cfg, in, in_size, out, out_size,
									  &shots[i].size);
		if (result != ESP_OK)
			break;
		shots[i].data = heap_caps_malloc(shots[i].size,
										 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
		if (!shots[i].data) {
			result = ESP_ERR_NO_MEM;
			break;
		}
		memcpy(shots[i].data, out, shots[i].size);
		got++;
	}
finish:
	if (mirror.display) {
		bsp_display_lock(-1);
		lv_display_remove_event_cb_with_user_data(mirror.display, copy_flush,
												  &mirror);
		bsp_display_unlock();
	}
	free(mirror.pixels);
	if (engine)
		jpeg_del_encoder_engine(engine);
	free(in);
	free(out);
	bool sending = true;
	for (int i = 0; i < got; i++) {
		if (sending)
			sending = emit_jpeg(i, &shots[i]);
		free(shots[i].data);
	}
	char status[65];
	int n = snprintf(status, sizeof(status), "WT-MOTION-END %d %d\n", got,
					 (int)result);
	board_preview_write(status, n);
	xTaskNotifyGive((TaskHandle_t)requester);
	vTaskDelete(NULL);
}
