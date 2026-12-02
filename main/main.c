#include "board_services.h"
#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "panel.h"

void app_main(void) {
	bsp_display_cfg_t config = {
		.lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
		.rotation = ESP_LV_ADAPTER_ROTATE_0,
		.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
		.touch_flags = {.swap_xy = 0, .mirror_x = 1, .mirror_y = 1},
	};
	config.lv_adapter_cfg.task_core_id = 0;
	lv_display_t *display = bsp_display_start_with_config(&config);
	ESP_ERROR_CHECK(display ? ESP_OK : ESP_FAIL);
	ESP_ERROR_CHECK(bsp_display_lock(-1) ? ESP_OK : ESP_ERR_TIMEOUT);
	panel_boot();
	bsp_display_unlock();
	board_set_brightness(55);
	board_services_init();
	board_set_brightness(board_prefs()->brightness);
	ESP_ERROR_CHECK(bsp_display_lock(-1) ? ESP_OK : ESP_ERR_TIMEOUT);
	panel_ready();
	bsp_display_unlock();
}
