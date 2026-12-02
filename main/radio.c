#include "radio.h"
#include "esp_event.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "nvs.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
	int op;
	wifi_config_t config;
} request_t;
enum { SCAN = 1, JOIN, DROP, FORGET };
enum { GOT_IP = 1, LOST = 2 };
static QueueHandle_t queue;
static EventGroupHandle_t events;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static radio_view_t view;
static atomic_bool autoretry;
static wifi_config_t saved;
static nvs_handle_t store;
static bool ntp_started;
static void status(const char *msg, bool busy) {
	portENTER_CRITICAL(&lock);
	strlcpy(view.status, msg, sizeof(view.status));
	view.busy = busy;
	view.version++;
	portEXIT_CRITICAL(&lock);
}
static void callback(void *ctx, esp_event_base_t base, int32_t id, void *data) {
	if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
		xEventGroupSetBits(events, GOT_IP);
		return;
	}
	portENTER_CRITICAL(&lock);
	if (view.connected[0] && !view.busy)
		strlcpy(view.status, "尚未连接", sizeof(view.status));
	view.connected[0] = 0;
	view.version++;
	portEXIT_CRITICAL(&lock);
	xEventGroupSetBits(events, LOST);
}
static void synced(struct timeval *tv) {
	portENTER_CRITICAL(&lock);
	view.synced = true;
	view.version++;
	portEXIT_CRITICAL(&lock);
}
static void scan(void) {
	status("搜索中…", true);
	esp_err_t err = esp_wifi_scan_start(NULL, true);
	uint16_t n = RADIO_LIMIT;
	wifi_ap_record_t *list = calloc(n, sizeof(*list));
	radio_ap_t aps[RADIO_LIMIT] = {0};
	int count = 0;
	if (!list || err != ESP_OK ||
		esp_wifi_scan_get_ap_records(&n, list) != ESP_OK) {
		free(list);
		esp_wifi_clear_ap_list();
		status("搜索失败", false);
		return;
	}
	for (int i = 0; i < n; i++) {
		if (!list[i].ssid[0])
			continue;
		int j = 0;
		while (j < count && strcmp(aps[j].ssid, (char *)list[i].ssid))
			j++;
		if (j < count)
			continue;
		memcpy(aps[count].ssid, list[i].ssid, 32);
		aps[count].rssi = list[i].rssi;
		aps[count++].open = list[i].authmode == WIFI_AUTH_OPEN;
	}
	free(list);
	portENTER_CRITICAL(&lock);
	memcpy(view.aps, aps, sizeof(aps));
	view.count = count;
	view.version++;
	portEXIT_CRITICAL(&lock);
	status(count ? "选择网络" : "尚未找到网络", false);
}
static bool connect_ap(wifi_config_t *cfg) {
	status("正在连接…", true);
	esp_wifi_disconnect();
	/* Stop completes the previous association before starting a new attempt. */
	if (esp_wifi_stop() != ESP_OK || esp_wifi_start() != ESP_OK) {
		status("连接失败", false);
		return false;
	}
	xEventGroupClearBits(events, GOT_IP | LOST);
	if (esp_wifi_set_config(WIFI_IF_STA, cfg) == ESP_OK &&
		esp_wifi_connect() == ESP_OK) {
		TickType_t begin = xTaskGetTickCount();
		while (xTaskGetTickCount() - begin < pdMS_TO_TICKS(16000)) {
			EventBits_t bits = xEventGroupWaitBits(
				events, GOT_IP | LOST, pdTRUE, pdFALSE, pdMS_TO_TICKS(500));
			if (bits & GOT_IP) {
				wifi_ap_record_t ap;
				if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK ||
					strncmp((char *)ap.ssid, (char *)cfg->sta.ssid, 32))
					continue;
				portENTER_CRITICAL(&lock);
				memcpy(view.connected, ap.ssid, 32);
				view.connected[32] = 0;
				view.version++;
				portEXIT_CRITICAL(&lock);
				if (!ntp_started) {
					esp_sntp_config_t conf =
						ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
							2, ESP_SNTP_SERVER_LIST("ntp.aliyun.com",
													"pool.ntp.org"));
					conf.sync_cb = synced;
					ntp_started = esp_netif_sntp_init(&conf) == ESP_OK;
				}
				if (memcmp(&saved, cfg, sizeof(saved))) {
					saved = *cfg;
					if (!store ||
						nvs_set_blob(store, "station", &saved, sizeof(saved)) !=
							ESP_OK ||
						nvs_commit(store) != ESP_OK) {
						status("已连接，保存失败", false);
						return true;
					}
				}
				status("已连接", false);
				return true;
			}
			if ((bits & LOST) &&
				xTaskGetTickCount() - begin > pdMS_TO_TICKS(400))
				break;
		}
	}
	esp_wifi_disconnect();
	status("连接失败，请检查密码", false);
	return false;
}
static void worker(void *arg) {
	wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
	esp_err_t net = esp_netif_init();
	esp_err_t loop = esp_event_loop_create_default();
	if ((net != ESP_OK && net != ESP_ERR_INVALID_STATE) ||
		(loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) ||
		!esp_netif_create_default_wifi_sta() ||
		esp_wifi_init(&init) != ESP_OK ||
		esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
		esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
								   callback, NULL) != ESP_OK ||
		esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, callback,
								   NULL) != ESP_OK ||
		esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, callback,
								   NULL) != ESP_OK ||
		esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
		esp_wifi_start() != ESP_OK) {
		status("Wi-Fi / C6 离线", false);
		vTaskDelete(NULL);
		return;
	}
	if (nvs_open("wind_radio", NVS_READWRITE, &store) == ESP_OK) {
		size_t len = sizeof(saved);
		if (nvs_get_blob(store, "station", &saved, &len) != ESP_OK ||
			len != sizeof(saved))
			memset(&saved, 0, sizeof(saved));
	}
	bool manual = false;
	if (atomic_load(&autoretry) && saved.sta.ssid[0])
		connect_ap(&saved);
	else
		status("尚未连接", false);
	TickType_t last = xTaskGetTickCount();
	for (;;) {
		request_t r = {0};
		if (xQueueReceive(queue, &r, pdMS_TO_TICKS(750))) {
			if (r.op == SCAN)
				scan();
			else if (r.op == JOIN) {
				manual = !connect_ap(&r.config);
			} else {
				manual = true;
				esp_wifi_disconnect();
				if (r.op == FORGET) {
					memset(&saved, 0, sizeof(saved));
					if (store) {
						nvs_erase_key(store, "station");
						nvs_commit(store);
					}
				}
				status("尚未连接", false);
			}
			memset(&r, 0, sizeof(r));
			last = xTaskGetTickCount();
		} else if (!manual && atomic_load(&autoretry) && saved.sta.ssid[0] &&
				   xTaskGetTickCount() - last > pdMS_TO_TICKS(15000)) {
			wifi_ap_record_t ap;
			if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK)
				connect_ap(&saved);
			last = xTaskGetTickCount();
		}
	}
}
void radio_init(bool automatic) {
	atomic_store(&autoretry, automatic);
	queue = xQueueCreate(6, sizeof(request_t));
	events = xEventGroupCreate();
	status("Wi-Fi / C6…", true);
	if (!queue || !events ||
		xTaskCreate(worker, "wifi", 10240, NULL, 3, NULL) != pdPASS)
		status("Wi-Fi 离线", false);
}
bool radio_view(radio_view_t *out, unsigned last) {
	portENTER_CRITICAL(&lock);
	bool changed = view.version != last;
	if (changed)
		*out = view;
	portEXIT_CRITICAL(&lock);
	return changed;
}
static void send(request_t *r) {
	if (queue && xQueueSend(queue, r, 0) != pdTRUE)
		status("请稍候…", true);
}
void radio_scan(void) {
	request_t r = {.op = SCAN};
	send(&r);
}
void radio_join(const radio_ap_t *ap, const char *password) {
	request_t r = {.op = JOIN};
	memcpy(r.config.sta.ssid, ap->ssid, strnlen(ap->ssid, 32));
	memcpy(r.config.sta.password, password, strnlen(password, 64));
	r.config.sta.threshold.authmode =
		ap->open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
	r.config.sta.pmf_cfg.capable = true;
	send(&r);
}
void radio_drop(bool forget) {
	request_t r = {.op = forget ? FORGET : DROP};
	send(&r);
}
void radio_auto(bool on) { atomic_store(&autoretry, on); }
