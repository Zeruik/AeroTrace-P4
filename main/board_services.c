#include "board_services.h"
#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_codec_dev.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "motion_preview.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "panel.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static prefs_t prefs = {72, 40, 0, 0, 1, 75, 0, 0}, saved;
static nvs_handle_t store;
static esp_codec_dev_handle_t speaker;
static QueueHandle_t tones;
static atomic_bool usb_synced, audio_ok;
static atomic_int sound_gain;
static int flash_mib, app_kib, slot_kib;
prefs_t *board_prefs(void) { return &prefs; }
bool board_audio_ready(void) { return atomic_load(&audio_ok); }
void board_set_brightness(int p) { bsp_display_brightness_set(p); }
bool board_save_prefs(void) {
	if (!store)
		return false;
	if (memcmp(&saved, &prefs, sizeof(prefs)) == 0)
		return true;
	if (nvs_set_blob(store, "prefs", &prefs, sizeof(prefs)) != ESP_OK ||
		nvs_commit(store) != ESP_OK)
		return false;
	saved = prefs;
	return true;
}
void board_tone(int effect) {
	if (!tones || !board_audio_ready())
		return;
	atomic_store(&sound_gain, prefs.muted ? 0 : prefs.volume);
	xQueueOverwrite(tones, &effect);
}
static void audio_task(void *unused) {
	int16_t data[128 * 2];
	uint32_t noise = 37511;
	for (;;) {
		int e;
		xQueueReceive(tones, &e, portMAX_DELAY);
		float vol = atomic_load(&sound_gain) / 100.0f;
		if (vol <= 0)
			continue;
		float duration = e == SFX_TOUCH	  ? 0.075f
						 : e == SFX_ZERO  ? 0.21f
						 : e == SFX_READY ? 0.25f
										  : 0.30f;
		int samples = (int)(16000 * duration);
		float phase = 0;
		bool interrupt = false;
		for (int n = 0; n < samples && !interrupt; n += 128) {
			int count = samples - n < 128 ? samples - n : 128;
			for (int j = 0; j < count; j++) {
				float t = (n + j) / 16000.0f, u = t / duration;
				float f = e == SFX_FAN_ON	 ? 220 + 550 * u
						  : e == SFX_FAN_OFF ? 650 - 420 * u
						  : e == SFX_ZERO	 ? (u < 0.45f ? 740 : 523)
						  : e == SFX_READY	 ? (u < 0.42f ? 523 : 784)
						  : e == SFX_SMOKE	 ? 1100
											 : 880;
				phase += 6.2831853f * f / 16000;
				if (phase > 6.2831853f)
					phase -= 6.2831853f;
				noise = noise * 1664525u + 1013904223u;
				float wave = e == SFX_SMOKE
								 ? ((int)(noise >> 16) - 32768) / 65536.0f
								 : sinf(phase) + 0.12f * sinf(2 * phase);
				float env = fminf(1, t / 0.009f) *
							fminf(1, (duration - t) / 0.025f) * (1 - 0.42f * u);
				int16_t sample = (int16_t)(wave * env * vol * 15000);
				data[j * 2] = sample;
				data[j * 2 + 1] = sample;
			}
			if (esp_codec_dev_write(speaker, data, count * 4) !=
				ESP_CODEC_DEV_OK) {
				atomic_store(&audio_ok, false);
				ESP_LOGE("wind_audio", "Output write failed");
				break;
			}
			interrupt = uxQueueMessagesWaiting(tones) > 0;
		}
		memset(data, 0, sizeof(data));
		esp_codec_dev_write(speaker, data, sizeof(data));
	}
}
bool board_preview_write(const char *bytes, size_t count) {
	if (usb_serial_jtag_is_driver_installed()) {
		if (!usb_serial_jtag_is_connected())
			return false;
		return usb_serial_jtag_write_bytes(bytes, count, pdMS_TO_TICKS(1200)) ==
			   (int)count;
	}
	return fwrite(bytes, 1, count, stdout) == count;
}
static void emit_snapshot(void) {

	if (!bsp_display_lock(1500))
		return;
	lv_draw_buf_t *image =
		lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
	bsp_display_unlock();
	if (!image) {
		puts("WT-SHOT-ERROR");
		return;
	}
	const int w = image->header.w, h = image->header.h;
	char *row =
		heap_caps_malloc(6 * w + 24, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (row) {
		static const char digits[] = "0123456789abcdef";
		int header = snprintf(row, 48, "WT-FRAME %d %d\n", w, h);
		board_preview_write(row, header);
		for (int y = 0; y < h; y++) {
			uint16_t *px = (uint16_t *)(image->data + y * image->header.stride);
			int pos = snprintf(row, 18, "WT-R %d ", y);
			for (int x = 0; x < w;) {
				uint16_t color = px[x];
				unsigned n = 1;
				while (x + (int)n < w && n < 255 && px[x + n] == color)
					n++;
				unsigned packed = (n << 16) | color;
				for (int k = 20; k >= 0; k -= 4)
					row[pos++] = digits[(packed >> k) & 15];
				x += (int)n;
			}
			row[pos++] = '\n';
			if (!board_preview_write(row, pos))
				break;
		}
		board_preview_write("WT-FRAME-END\n", 13);
		free(row);
	}
	bsp_display_lock(-1);
	lv_draw_buf_destroy(image);
	bsp_display_unlock();
	return;
}
static void snapshot_job(void *requester) {
	emit_snapshot();
	xTaskNotifyGive((TaskHandle_t)requester);
	vTaskDelete(NULL);
}
static void clock_command(const char *line) {
#ifdef WIND_PANEL_ACCEPTANCE
	if (!strncmp(line, "WT-TEST ", 8)) {
		panel_acceptance(line + 8);
		return;
	}
#endif
	if (strcmp(line, "WT-INFO") == 0) {
		unsigned fps, microseconds;
		panel_statistics(&fps, &microseconds);
		printf("WT-INFO wind_tunnel_7b app=%d slot=%d speaker=%d freepsram=%d "
			   "fps=%u render_us=%u\n",
			   app_kib, slot_kib, board_audio_ready(), board_free_psram_kib(),
			   fps, microseconds);
		fflush(stdout);
		return;
	}
	if (strcmp(line, "WT-SHOT") == 0 || strcmp(line, "WT-MOTION") == 0) {
		TaskFunction_t job =
			strcmp(line, "WT-SHOT") == 0 ? snapshot_job : motion_preview_job;
		if (xTaskCreate(job, "wind_preview", 16384, xTaskGetCurrentTaskHandle(),
						3, NULL) == pdPASS)
			ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		else
			puts("WT-SHOT-ERROR");
		return;
	}
	if (strncmp(line, "WT-TIME ", 8) != 0)
		return;
	char *end;
	long long t = strtoll(line + 8, &end, 10);
	if (*end || t < 1735689600LL || t > 4102444800LL)
		return;
	struct timeval now = {.tv_sec = (time_t)t, .tv_usec = 0};
	if (settimeofday(&now, NULL) == 0) {
		atomic_store(&usb_synced, true);
		printf("WT-CLOCK-OK %lld\n", t);
		fflush(stdout);
	}
}
static void usb_clock_task(void *unused) {
	char line[48];
	size_t used = 0;
	for (;;) {
		int c = getchar();
		if (c == EOF) {
			clearerr(stdin);
			vTaskDelay(pdMS_TO_TICKS(25));
			continue;
		}
		if (c == '\r' || c == '\n') {
			if (used) {
				line[used] = 0;
				clock_command(line);
				used = 0;
			}
		} else if (c >= 32 && c <= 126 && used + 1 < sizeof(line))
			line[used++] = (char)c;
		else
			used = 0;
	}
}
bool board_clock(char out[12]) {
	time_t t = time(NULL);
	if (t < 1735689600) {
		strcpy(out, "--:--:--");
		return false;
	}
	struct tm local;
	localtime_r(&t, &local);
	strftime(out, 12, "%H:%M:%S", &local);
	return true;
}
bool board_usb_synced(void) { return atomic_load(&usb_synced); }
int board_free_psram_kib(void) {
	return heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
}
int board_flash_mib(void) { return flash_mib; }
int board_app_kib(void) { return app_kib; }
int board_slot_kib(void) { return slot_kib; }
void board_services_init(void) {
	setenv("TZ", "CST-8", 1);
	tzset();
	if (nvs_flash_init() == ESP_OK &&
		nvs_open("wind_ui", NVS_READWRITE, &store) == ESP_OK) {
		size_t len = sizeof(prefs_t);
		prefs_t found = prefs;
		if (nvs_get_blob(store, "prefs", &found, &len) == ESP_OK &&
			(len == 5 || len == sizeof(found)) && found.speed >= 10 &&
			found.speed <= 100 && found.accent < 3 && found.light < 2 &&
			found.brightness >= 10 && found.brightness <= 100 &&
			found.volume <= 100 && found.muted <= 1 && found.network <= 3 &&
			found.automatic <= 1)
			prefs = found;
	}
	saved = prefs;
	const esp_partition_t *app = esp_ota_get_running_partition();
	uint32_t size = 0;
	if (esp_flash_get_size(NULL, &size) == ESP_OK)
		flash_mib = size / (1024 * 1024);
	if (app) {
		slot_kib = app->size / 1024;
		esp_image_metadata_t meta = {0};
		esp_partition_pos_t pos = {.offset = app->address, .size = app->size};
		if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) == ESP_OK)
			app_kib = (meta.image_len + 1023) / 1024;
	}
	speaker = bsp_audio_codec_speaker_init();
	esp_codec_dev_sample_info_t fmt = {
		.sample_rate = 16000, .channel = 2, .bits_per_sample = 16};
	if (speaker && esp_codec_dev_open(speaker, &fmt) == ESP_CODEC_DEV_OK &&
		esp_codec_dev_set_out_vol(speaker, 68) == ESP_CODEC_DEV_OK) {
		tones = xQueueCreate(1, sizeof(int));
		if (tones && xTaskCreate(audio_task, "wind_audio", 4608, NULL, 4,
								 NULL) == pdPASS)
			atomic_store(&audio_ok, true);
	}
	usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 16384,
										   .rx_buffer_size = 512};
	if (usb_serial_jtag_is_driver_installed() ||
		usb_serial_jtag_driver_install(&usb) == ESP_OK)
		usb_serial_jtag_vfs_use_driver();
	setvbuf(stdin, NULL, _IONBF, 0);
	xTaskCreate(usb_clock_task, "wind_clock", 3584, NULL, 3, NULL);
	ESP_LOGI("wind_board",
			 "App %d/%d KiB, flash %d MiB, ES8311 %s, preferences %s", app_kib,
			 slot_kib, flash_mib, board_audio_ready() ? "ready" : "offline",
			 store ? "ready" : "volatile");
}
