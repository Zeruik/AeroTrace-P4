#include "panel.h"
#include "board_services.h"
#include "esp_app_desc.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "panel_art.h"
#include "radio.h"
#include "scene_player.h"
#include "wind_scene.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(wifi_ssid);
LV_FONT_DECLARE(ui18);
LV_FONT_DECLARE(ui22);
LV_FONT_DECLARE(ui32);
LV_FONT_DECLARE(field_digits);
LV_FONT_DECLARE(field_mono);
LV_FONT_DECLARE(field_small);
LV_FONT_DECLARE(field_clock);
enum { OVERVIEW, OBSERVE, NETWORK, SETTINGS };
enum {
	DEMO = 1,
	ANGLE_BASE = 10,
	FAN = 20,
	SMOKE,
	CAMERA_TOP,
	CAMERA_LEFT,
	CAMERA_RIGHT,
	SCAN = 30,
	NETWORK_1,
	NETWORK_2,
	NETWORK_3,
	AUTOMATIC,
	FORGET,
	JOIN,
	CANCEL_JOIN,
	NEXT_PAGE,
	ACCENT_GREEN = 39,
	ACCENT_RED,
	ACCENT_ORANGE,
	LIGHT_MODE,
	HELP,
	PANEL_AUDIO = 45,
	PANEL_STORAGE,
	MUTE,
	PREVIEW_SOUND,
	CLEAR_RECORDS,
	NAV_BASE = 60
};

#define BG 0x080F1B
#define CARD 0x101A29
#define STAGE 0x060D19
#define EDGE 0x263448
#define INK 0xF0F4F4
#define MUTED 0xA7B8CB
#define MINT 0x79E8E3
#define AMBER 0xFFB37C
#define DEEP 0x163343
#define VIOLET 0xA69CF3
#define LIMIT(a, b, c) (fminf((c), fmaxf((b), (a))))

static wind_state_t wind;
static radio_view_t network;
static radio_ap_t choice;
static int offset;
static lv_obj_t *ap_names[3], *strength[3], *next_page;
static const char *const page_names[] = {"控制台", "观测", "网络", "设置"};
static const int steps[] = {-10, -5, 0, 5, 10};
static lv_obj_t *screen, *body, *page[4], *nav[4], *nav_text[4], *nav_ink[4],
	*nav_mark[4], *stage, *canvas;
static lv_obj_t *view_caption, *legend, *mode_label, *demo_control, *demo_label,
	*scope_caption, *clock_status, *clock_label, *up_label, *net_header;
static lv_obj_t *ripple, *breakout, *angle_target, *angle_now,
	*angle_command_marker, *angle_position_marker;
static lv_obj_t *fan_status, *fog_status, *fan_art, *smoke_art, *fan_graph,
	*fog_graph, *fan_button, *fog_button;
static lv_obj_t *network_status, *network_scan, *network_rows[3],
	*ssid_action[3], *automatic_label, *pass_overlay, *pass_entry, *pass_error,
	*keyboard, *radar, *empty_network;
static lv_obj_t *setting_body[3], *setting_tab[3], *settings_title[3],
	*bright_text, *vol_text, *sun_art, *vol_art, *disk_art;
static lv_obj_t *mute_text, *space_text, *mem_text, *log_labels[3], *log_count;
static lv_obj_t *boot_bar, *boot_status, *boot_pct, *boot_canvas;
static uint16_t *frame;
static lv_obj_t *footer_scrim;
static bool threaded_scene;
static unsigned view_generation;
static lv_indev_t *touch;
static bool ready, started, pressed, dragging, auto_demo, storage_page;
static uint32_t boot_time, last_tick, last_input, last_render, last_second,
	ripple_time, demo_at, last_log_view, last_scene_tick;
static unsigned frame_count, baseline_frames;
static atomic_uint observed_fps, render_us;
static int active_page = -1, stage_demo, ripple_x, ripple_y;
static lv_point_t start_point;
static float camera_start, tilt_start;
static unsigned log_head, log_size;
static char records[24][80];
static int64_t millis64(void) { return esp_timer_get_time() / 1000; }
static uint32_t now_ms(void) { return (uint32_t)millis64(); }
static lv_color_t c(unsigned x) { return lv_color_hex(x); }
static void show(lv_obj_t *o, bool on) {
	if (on)
		lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
	else
		lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static void set_label(lv_obj_t *o, const char *s) {
	if (strcmp(lv_label_get_text(o), s))
		lv_label_set_text(o, s);
}
static void tone(int effect) { board_tone(effect); }
static void record_event(const char *s) {
	unsigned sec = (unsigned)(millis64() / 1000);
	snprintf(records[log_head], sizeof(records[0]), "%02u:%02u  %s",
			 sec / 60 % 100, sec % 60, s);
	log_head = (log_head + 1) % 24;
	if (log_size < 24)
		log_size++;
	last_log_view = 0;
	ESP_LOGI("wind_ui", "%s", s);
}
static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, unsigned bg,
					 int radius) {
	lv_obj_t *o = lv_obj_create(p);
	lv_obj_remove_style_all(o);
	lv_obj_set_pos(o, x, y);
	lv_obj_set_size(o, w, h);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_style_radius(o, radius, 0);
	lv_obj_set_style_bg_color(o, c(bg), 0);
	lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
	return o;
}
static void edge(lv_obj_t *o, unsigned color) {
	lv_obj_set_style_border_width(o, 1, 0);
	lv_obj_set_style_border_color(o, c(color), 0);
}
static lv_obj_t *type(lv_obj_t *p, int x, int y, const char *s,
					  const lv_font_t *font, unsigned color) {
	lv_obj_t *o = lv_label_create(p);
	lv_obj_set_pos(o, x, y);
	lv_obj_set_style_text_font(o, font, 0);
	lv_obj_set_style_text_color(o, c(color), 0);
	lv_label_set_text(o, s);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
	return o;
}
static void align_right(lv_obj_t *label, int width) {
	lv_obj_set_width(label, width);
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
}
static void action(lv_event_t *e);
static lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, const char *s,
						int id, unsigned bg, unsigned fg, lv_obj_t **caption) {
	lv_obj_t *o = box(p, x, y, w, h, bg, 8);
	lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_style_bg_color(o, c(0x344960), LV_STATE_PRESSED);
	lv_obj_set_style_border_width(o, 1, LV_STATE_PRESSED);
	lv_obj_set_style_border_color(o, c(fg), LV_STATE_PRESSED);
	lv_obj_t *label = type(o, 0, 0, s, &ui18, fg);
	lv_obj_center(label);
	if (caption)
		*caption = label;
	lv_obj_add_event_cb(o, action, LV_EVENT_CLICKED, (void *)(intptr_t)id);
	return o;
}
static void style_selected(lv_obj_t *o, bool sel) {
	lv_obj_set_style_bg_color(o, c(sel ? 0x1A3046 : BG), 0);
	lv_obj_set_style_text_color(o, c(sel ? MINT : MUTED), 0);
	lv_obj_set_style_radius(o, 7, 0);
}
static lv_obj_t *small(lv_obj_t *p, int x, int y, const char *s,
					   unsigned color) {
	return type(p, x, y, s, &field_small, color);
}
static lv_obj_t *mono(lv_obj_t *p, int x, int y, const char *s,
					  unsigned color) {
	return type(p, x, y, s, &field_mono, color);
}
static lv_obj_t *key_button(lv_obj_t *p, int x, int y, int w, int h,
							const char *s, int id, unsigned bg, unsigned fg,
							field_art_t icon, lv_obj_t **caption) {
	lv_obj_t *label, *o = button(p, x, y, w, h, s, id, bg, fg, &label);
	field_art(o, 14, (h - 19) / 2, 19, 19, icon, fg);
	lv_obj_align(label, LV_ALIGN_CENTER, 8, 0);
	if (caption)
		*caption = label;
	return o;
}
static void set_page(int index);
static void refresh_controls(void);
static void refresh_network(void);
static void refresh_storage(void);
static void cancel_pass(void) {
	if (!pass_overlay)
		return;
	lv_keyboard_set_textarea(keyboard, NULL);
	lv_textarea_set_text(pass_entry, "");
	lv_obj_delete_async(pass_overlay);
	pass_overlay = NULL;
	keyboard = NULL;
	pass_entry = NULL;
}
static void key_done(lv_event_t *e) {
	if (lv_event_get_code(e) == LV_EVENT_CANCEL) {
		cancel_pass();
		return;
	}
	if (!pass_entry)
		return;
	const char *password = lv_textarea_get_text(pass_entry);
	size_t len = strlen(password);
	if (len < 8 || len > 64 ||
		(len == 64 && strspn(password, "0123456789abcdefABCDEF") != 64)) {
		set_label(pass_error, "WPA: 8–63 / HEX: 64");
		return;
	}
	radio_join(&choice, password);
	cancel_pass();
}
static void password_dialog(int n) {
	choice = network.aps[n];
	pass_overlay = box(screen, 0, 0, 1024, 600, BG, 0);
	lv_obj_add_flag(pass_overlay, LV_OBJ_FLAG_CLICKABLE);
	char text[90];
	snprintf(text, sizeof(text), "连接 %s", choice.ssid);
	type(pass_overlay, 45, 25, text, &wifi_ssid, INK);
	type(pass_overlay, 46, 79, "输入 Wi-Fi 密码", &ui18, MUTED);
	pass_entry = lv_textarea_create(pass_overlay);
	lv_obj_set_pos(pass_entry, 46, 119);
	lv_obj_set_size(pass_entry, 620, 62);
	lv_obj_set_style_text_font(pass_entry, &ui22, 0);
	lv_obj_set_style_bg_color(pass_entry, c(0x142336), 0);
	lv_obj_set_style_text_color(pass_entry, c(INK), 0);
	lv_obj_set_style_border_color(pass_entry, c(MINT), 0);
	lv_obj_set_style_border_width(pass_entry, 1, 0);
	lv_textarea_set_one_line(pass_entry, true);
	lv_textarea_set_password_mode(pass_entry, true);
	lv_textarea_set_max_length(pass_entry, 64);
	button(pass_overlay, 694, 121, 123, 58, "取消", CANCEL_JOIN, CARD, MUTED,
		   NULL);
	button(pass_overlay, 831, 121, 145, 58, "连接", JOIN, DEEP, MINT, NULL);
	pass_error = type(pass_overlay, 48, 199, "", &ui18, AMBER);
	keyboard = lv_keyboard_create(pass_overlay);
	lv_obj_set_size(keyboard, 1024, 303);
	lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_bg_color(keyboard, c(CARD), 0);
	lv_obj_set_style_bg_color(keyboard, c(0x1C2E43), LV_PART_ITEMS);
	lv_obj_set_style_text_color(keyboard, c(INK), LV_PART_ITEMS);
	lv_keyboard_set_textarea(keyboard, pass_entry);
	lv_obj_add_event_cb(keyboard, key_done, LV_EVENT_READY, NULL);
	lv_obj_add_event_cb(keyboard, key_done, LV_EVENT_CANCEL, NULL);
	lv_obj_add_event_cb(pass_entry, key_done, LV_EVENT_READY, NULL);
}
static void run_demo(bool on) {
	auto_demo = on;
	stage_demo = 0;
	demo_at = now_ms();
	if (on) {
		wind.fan = true;
		wind.smoke = false;
		wind.target = 0;
		tone(SFX_FAN_ON);
		record_event("自动演示开始");
	} else {
		wind.fan = false;
		wind.smoke = false;
		wind.target = 0;
		tone(SFX_ZERO);
		record_event("结束演示，车模回零");
	}
	refresh_controls();
}
static lv_color_filter_dsc_t theme_filter, scene_filter;
static lv_color_t theme_color(const lv_color_filter_dsc_t *d, lv_color_t color,
							  lv_opa_t opa) {
	bool light = board_prefs()->light && d != &scene_filter;
	int r = color.red, g = color.green, b = color.blue;
	if (g > r + 18 && g >= b - 14 && g > 95) {
		static const unsigned dark[] = {0x64D9A0, 0xFF737A, 0xFFAD67};
		static const unsigned day[] = {0x136F4C, 0xAD3040, 0xA44A0C};
		return lv_color_hex((light ? day : dark)[board_prefs()->accent]);
	}
	if (!light)
		return color;
	if (r > g + 24 && r > b + 36)
		return lv_color_hex(0xA34819);
	unsigned y = (r * 54 + g * 183 + b * 19) >> 8;
	unsigned v = 255 - y;
	return lv_color_make(v > 5 ? v - 5 : 0, v, v < 251 ? v + 4 : 255);
}
static void settings_select(int which) {
	storage_page = which == 1;
	for (int i = 0; i < 3; i++) {
		show(setting_body[i], i == which);
		style_selected(setting_tab[i], i == which);
	}
	if (storage_page)
		refresh_storage();
}
static void save_pref(void) {
	if (!board_save_prefs())
		record_event("偏好仅在本次生效");
}
static void action(lv_event_t *e) {
	int id = (int)(intptr_t)lv_event_get_user_data(e);
	last_input = now_ms();
	wind.gallery = false;
	if (id >= NAV_BASE && id < NAV_BASE + 4) {
		set_page(id - NAV_BASE);
		tone(SFX_TOUCH);
		return;
	}
	if (id >= ANGLE_BASE && id < ANGLE_BASE + 5) {
		int delta = steps[id - ANGLE_BASE];
		auto_demo = false;
		wind.target = delta ? LIMIT(wind.target + delta, -30, 30) : 0;
		char s[64];
		snprintf(s, sizeof(s), "车身目标 %+d°", (int)wind.target);
		record_event(delta ? s : "车模回零");
		tone(delta ? SFX_TOUCH : SFX_ZERO);
	} else
		switch (id) {
		case DEMO:
			run_demo(!auto_demo);
			break;
		case FAN:
			auto_demo = false;
			wind.fan = !wind.fan;
			tone(wind.fan ? SFX_FAN_ON : SFX_FAN_OFF);
			record_event(wind.fan ? "双风扇起转" : "双风扇减速");
			break;
		case SMOKE:
			auto_demo = false;
			wind.smoke = !wind.smoke;
			tone(SFX_SMOKE);
			record_event(wind.smoke ? "左侧开始发烟" : "左侧停止发烟");
			break;
		case CAMERA_TOP:
		case CAMERA_LEFT:
		case CAMERA_RIGHT:
			wind.camera_goal =
				id == CAMERA_TOP ? -32 : (id == CAMERA_LEFT ? -24 : 26);
			wind.tilt_goal = id == CAMERA_TOP ? 60 : 12;
			tone(SFX_TOUCH);
			break;
		case ACCENT_GREEN:
		case ACCENT_RED:
		case ACCENT_ORANGE:
			board_prefs()->accent = id - ACCENT_GREEN;
			save_pref();
			lv_obj_invalidate(screen);
			break;
		case LIGHT_MODE:
			board_prefs()->light = !board_prefs()->light;
			save_pref();
			lv_obj_invalidate(screen);
			break;
		case HELP:
			settings_select(2);
			break;
		case SCAN:
			offset = 0;
			radio_scan();
			break;
		case NEXT_PAGE:
			offset = offset + 3 < network.count ? offset + 3 : 0;
			refresh_network();
			break;
		case NETWORK_1:
		case NETWORK_2:
		case NETWORK_3: {
			int n = offset + id - NETWORK_1;
			if (n >= network.count || network.busy)
				break;
			if (!strcmp(network.connected, network.aps[n].ssid))
				radio_drop(false);
			else if (network.aps[n].open)
				radio_join(&network.aps[n], "");
			else
				password_dialog(n);
			break;
		}
		case AUTOMATIC:
			board_prefs()->automatic = !board_prefs()->automatic;
			radio_auto(board_prefs()->automatic);
			save_pref();
			refresh_network();
			break;
		case FORGET:
			radio_drop(true);
			break;
		case JOIN:
			key_done(e);
			break;
		case CANCEL_JOIN:
			cancel_pass();
			break;
		case PANEL_AUDIO:
			settings_select(false);
			break;
		case PANEL_STORAGE:
			settings_select(true);
			break;
		case MUTE:
			board_prefs()->muted = !board_prefs()->muted;
			save_pref();
			tone(SFX_TOUCH);
			break;
		case PREVIEW_SOUND:
			tone(SFX_READY);
			record_event(board_audio_ready() ? "扬声器试听" : "音频设备未就绪");
			break;
		case CLEAR_RECORDS:
			log_size = 0;
			log_head = 0;
			refresh_storage();
			break;
		}
	refresh_controls();
}
static void refresh_controls(void) {
	if (!started)
		return;
	char val[64];
	snprintf(val, sizeof(val), "%+.1f°", wind.yaw);
	set_label(angle_now, val);
	snprintf(val, sizeof(val), "目标  %+d°", (int)wind.target);
	set_label(angle_target, val);
	lv_obj_set_x(angle_command_marker, 329 + (int)lroundf(3.12f * wind.target));
	lv_obj_set_x(angle_position_marker, 330 + (int)lroundf(3.12f * wind.yaw));
	char speed_text[48];
	snprintf(speed_text, sizeof(speed_text), "风速 %u%%", board_prefs()->speed);
	set_label(fan_status, wind.fan
							  ? speed_text
							  : (wind.spin > .02f ? "减速中" : speed_text));
	set_label(fog_status, wind.smoke
							  ? (wind.fog < .98f ? "建立烟流" : "发烟中")
							  : (wind.fog > .02f ? "烟雾消散" : "已停止"));
	set_label(fan_button, wind.fan ? "停止风扇" : "开启风扇");
	set_label(fog_button, wind.smoke ? "停止发烟" : "开启发烟");
	set_label(demo_label, auto_demo ? "结束演示" : "运行演示");
	set_label(mute_text, board_prefs()->muted ? "静音已开启" : "静音已关闭");
	set_label(mode_label, wind.gallery ? "待机展演"
									   : (auto_demo ? "自动演示" : "实时模拟"));
	field_level(fan_graph, (int)(wind.spin * 100));
	field_level(fog_graph, (int)(wind.fog * 100));
	if (wind.smoke && active_page == OVERVIEW)
		lv_obj_invalidate(fog_graph);
	field_level(fan_art, (int)(wind.rotor * 100));
	field_level(smoke_art, (int)(wind.fog * (50 + 36 * sinf(wind.phase * 2))));
}
static void refresh_network(void) {
	char label[80];
	if (offset >= network.count)
		offset = 0;
	set_label(network_status, network.busy || !network.connected[0]
								  ? network.status
								  : network.connected);
	set_label(net_header,
			  network.connected[0] ? "Wi-Fi · 已连接" : "Wi-Fi · 离线");
	set_label(network_scan, network.busy ? "请稍候…" : "搜索附近网络");
	set_label(automatic_label, board_prefs()->automatic ? "开机自动连接  开"
														: "开机自动连接  关");
	show(empty_network, !network.count);
	show(next_page, network.count > 3);
	field_level(radar, network.count > 3 ? 3 : network.count);
	for (int i = 0; i < 3; i++) {
		int n = offset + i;
		show(network_rows[i], n < network.count);
		if (n >= network.count)
			continue;
		radio_ap_t *ap = &network.aps[n];
		set_label(ap_names[i], ap->ssid);
		snprintf(label, sizeof(label), "%d dBm   %s", ap->rssi,
				 ap->open ? "OPEN" : "SECURED");
		set_label(strength[i], label);
		set_label(ssid_action[i],
				  strcmp(network.connected, ap->ssid) ? "连接" : "断开");
	}
}
static void refresh_storage(void) {
	char s[120];
	snprintf(s, sizeof(s), "程序 %d KiB  /  应用区 %d KiB", board_app_kib(),
			 board_slot_kib());
	set_label(space_text, s);
	field_level(disk_art, board_slot_kib()
							  ? board_app_kib() * 100 / board_slot_kib()
							  : 0);
	snprintf(s, sizeof(s), "板载闪存 %d MiB     可用扩展内存 %d KiB",
			 board_flash_mib(), board_free_psram_kib());
	set_label(mem_text, s);
	snprintf(s, sizeof(s), "本次记录  %u / 24", log_size);
	set_label(log_count, s);
	for (unsigned i = 0; i < 3; i++)
		set_label(log_labels[i], i < log_size
									 ? records[(log_head + 23 - i) % 24]
								 : i == 0 ? "暂无操作记录"
										  : "");
	last_log_view = now_ms();
}
static void slider_event(lv_event_t *e) {
	bool brightness = (intptr_t)lv_event_get_user_data(e) == 1;
	int value = (int)lv_slider_get_value(lv_event_get_target_obj(e));
	char buf[20];
	snprintf(buf, sizeof(buf), "%d%%", value);
	if (brightness) {
		board_prefs()->brightness = value;
		set_label(bright_text, buf);
		field_level(sun_art, value);
		board_set_brightness(value);
	} else {
		board_prefs()->volume = value;
		set_label(vol_text, buf);
		field_level(vol_art, value);
	}
	if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
		save_pref();
		if (!brightness)
			tone(SFX_READY);
	}
}
static void slider(lv_obj_t *p, int x, int y, int w, bool brightness) {
	lv_obj_t *o = lv_slider_create(p);
	lv_obj_set_pos(o, x, y);
	lv_obj_set_size(o, w, 8);
	lv_obj_set_style_bg_color(o, c(EDGE), 0);
	lv_obj_set_style_bg_color(o, c(brightness ? MINT : AMBER),
							  LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(o, c(INK), LV_PART_KNOB);
	lv_obj_set_style_pad_all(o, 8, LV_PART_KNOB);
	lv_obj_set_style_border_width(o, 2, LV_PART_KNOB);
	lv_obj_set_style_border_color(o, c(brightness ? MINT : AMBER),
								  LV_PART_KNOB);
	lv_obj_set_ext_click_area(o, 18);
	lv_slider_set_range(o, brightness ? 10 : 0, 100);
	lv_slider_set_value(
		o, brightness ? board_prefs()->brightness : board_prefs()->volume,
		LV_ANIM_OFF);
	lv_obj_add_event_cb(o, slider_event, LV_EVENT_VALUE_CHANGED,
						(void *)(intptr_t)brightness);
	lv_obj_add_event_cb(o, slider_event, LV_EVENT_RELEASED,
						(void *)(intptr_t)brightness);
}
static void pages_create(void);
static void start_interface(void);
static void set_page(int index) {
	if (index < 0 || index > 3 || active_page == index)
		return;
	active_page = index;
	wind.gallery = false;
	view_generation++;
	for (int i = 0; i < 4; i++) {
		show(page[i], i == index);
		show(nav_mark[i], i == index);
		lv_obj_set_style_text_color(nav_text[i], c(i == index ? INK : MUTED),
									0);
		lv_obj_set_style_text_color(nav_ink[i], c(i == index ? MINT : MUTED),
									0);
	}
	show(stage, index <= OBSERVE);
	if (index <= OBSERVE) {
		int height = index == OBSERVE ? OBS_VIEW_H : HOME_VIEW_H;
		lv_obj_set_height(stage, height);
		if (canvas)
			lv_canvas_set_buffer(canvas, frame, VIEW_W, height,
								 LV_COLOR_FORMAT_RGB565);
		lv_obj_set_y(legend, height - 35);
		lv_obj_set_y(demo_control, height - 52);
		lv_obj_set_y(footer_scrim, height - 56);
		lv_obj_set_y(scope_caption, height - 33);
		set_label(view_caption, index == OBSERVE ? "观测视角" : "尾流观测");
		last_render = 0;
	}
	if (index == NETWORK)
		refresh_network();
	if (index == SETTINGS && storage_page)
		refresh_storage();
	lv_obj_fade_in(page[index], 120, 0);
}
static void speed_changed(lv_event_t *e) {
	auto_demo = false;
	int value = lv_slider_get_value(lv_event_get_target_obj(e));
	board_prefs()->speed = value;
	wind.fan_level = value * .01f;
	last_input = now_ms();
	if (lv_event_get_code(e) == LV_EVENT_RELEASED)
		save_pref();
	refresh_controls();
}
static void home_page(lv_obj_t *p) {
	lv_obj_t *a = box(p, 0, HOME_VIEW_H, 502, 198, CARD, 0);
	small(a, 27, 16, "车身偏航角", MUTED);
	angle_now = type(a, 25, 39, "+0.0°", &field_digits, INK);
	angle_target = small(a, 221, 19, "目标  +0°", MINT);
	box(a, 236, 69, 190, 1, 0x354457, 0);
	for (int i = -6; i <= 6; i++) {
		int x = 331 + (int)lroundf(i * 15.6f);
		box(a, x, 66, 1, i % 2 == 0 ? 11 : 7, i == 0 ? MUTED : 0x425469, 0);
	}
	angle_command_marker = box(a, 329, 59, 5, 3, INK, 1);
	angle_position_marker = box(a, 330, 64, 3, 14, MINT, 1);
	mono(a, 224, 84, "-30", MUTED);
	mono(a, 326, 84, "0", MUTED);
	mono(a, 412, 84, "+30", MUTED);
	lv_obj_t *strip = box(a, 24, 128, 451, 48, 0x1B293B, 8);
	const char *bt[] = {"−10°", "−5°", "回零", "+5°", "+10°"};
	for (int i = 0; i < 5; i++) {
		lv_obj_t *o =
			button(strip, i * 90, 0, 90, 48, bt[i], ANGLE_BASE + i,
				   i == 2 ? 0x263C51 : 0x1B293B, i == 2 ? MINT : INK, NULL);
		lv_obj_set_style_radius(o, i == 2 ? 6 : 0, 0);
		if (i == 0 || i == 3)
			box(strip, (i + 1) * 90, 13, 1, 22, 0x344258, 0);
	}
	for (int i = 0; i < 2; i++) {
		bool fan = i == 0;
		int x = fan ? 502 : 755, w = fan ? 253 : 269;
		lv_obj_t *unit = box(p, x, HOME_VIEW_H, w, 198, CARD, 0);
		box(unit, 0, 19, 1, 151, EDGE, 0);
		unsigned accent = fan ? MINT : AMBER;
		lv_obj_t *glyph =
			field_art(unit, 21, 21, 32, 32, fan ? ART_FAN : ART_SMOKE, accent);
		type(unit, 64, 15, fan ? "双风扇" : "左侧发烟器", &ui22, INK);
		lv_obj_t *status = small(unit, 65, 48, "已停止", accent);
		lv_obj_t *graph = field_art(unit, 24, 77, w - 51, 29,
									fan ? ART_RAMP : ART_STREAM, accent);
		lv_obj_t *label;
		key_button(unit, 22, 128, w - 45, 48, fan ? "开启风扇" : "开启发烟",
				   fan ? FAN : SMOKE, fan ? 0x163841 : 0x392B29, accent,
				   ART_POWER, &label);
		if (fan) {
			lv_obj_set_height(graph, 14);
			lv_obj_set_y(graph, 70);
			lv_obj_t *speed = lv_slider_create(unit);
			lv_obj_set_pos(speed, 29, 102);
			lv_obj_set_size(speed, 190, 8);
			lv_obj_set_ext_click_area(speed, 13);
			lv_obj_set_style_bg_color(speed, c(MINT), LV_PART_INDICATOR);
			lv_obj_set_style_bg_color(speed, c(MINT), LV_PART_KNOB);
			lv_slider_set_range(speed, 10, 100);
			lv_slider_set_value(speed, board_prefs()->speed, LV_ANIM_OFF);
			lv_obj_add_event_cb(speed, speed_changed, LV_EVENT_VALUE_CHANGED,
								NULL);
			lv_obj_add_event_cb(speed, speed_changed, LV_EVENT_RELEASED, NULL);
			fan_status = status;
			fan_graph = graph;
			fan_art = glyph;
			fan_button = label;
		} else {
			fog_status = status;
			fog_graph = graph;
			smoke_art = glyph;
			fog_button = label;
		}
	}
}
static void observation_page(lv_obj_t *p) {
	lv_obj_t *footer = box(p, 0, OBS_VIEW_H, 1024, 64, CARD, 0);
	small(footer, 26, 19, "观测视角", MUTED);
	button(footer, 123, 9, 102, 45, "俯视", CAMERA_TOP, 0x1B2A3D, INK, NULL);
	button(footer, 239, 9, 114, 45, "左斜视", CAMERA_LEFT, 0x1B2A3D, INK, NULL);
	button(footer, 367, 9, 114, 45, "右斜视", CAMERA_RIGHT, 0x1B2A3D, INK,
		   NULL);
	small(footer, 676, 21, "拖动画面旋转，空闲后自动归位。", MUTED);
}
static void network_page(lv_obj_t *p) {
	lv_obj_t *side = box(p, 0, 0, 360, 532, 0x0B1525, 0);
	small(side, 30, 22, "Wi-Fi", MINT);
	type(side, 28, 49, "无线网络", &ui32, INK);
	radar = field_art(side, 86, 101, 181, 181, ART_RADAR, 0x79DDE5);
	network_status = type(side, 30, 292, "尚未连接", &wifi_ssid, INK);
	lv_obj_set_width(network_status, 300);
	lv_label_set_long_mode(network_status, LV_LABEL_LONG_MODE_DOTS);
	key_button(side, 27, 328, 299, 49, "搜索附近网络", SCAN, DEEP, MINT,
			   ART_WIFI, &network_scan);
	button(side, 27, 390, 299, 45, "开机自动连接  开", AUTOMATIC, 0x152338, INK,
		   &automatic_label);
	button(side, 27, 450, 299, 43, "忘记已存网络", FORGET, 0x111C2C, MUTED,
		   NULL);
	box(p, 360, 25, 1, 466, EDGE, 0);
	type(p, 392, 42, "可用网络", &ui32, INK);
	small(p, 393, 95, "2.4 GHz  /  ESP32-C6", MUTED);
	next_page =
		button(p, 841, 45, 150, 50, "更多网络", NEXT_PAGE, DEEP, MINT, NULL);
	empty_network = small(p, 395, 198, "搜索附近网络", MUTED);
	for (int i = 0; i < 3; i++) {
		lv_obj_t *row = box(p, 390, 145 + i * 101, 607, 89, BG, 0);
		network_rows[i] = row;
		field_art(row, 4, 24, 31, 31, ART_WIFI, i == 0 ? MINT : 0x839EB8);
		ap_names[i] = type(row, 53, 18, "", &wifi_ssid, INK);
		lv_obj_set_width(ap_names[i], 348);
		lv_label_set_long_mode(ap_names[i], LV_LABEL_LONG_MODE_DOTS);
		strength[i] = mono(row, 55, 50, "", MUTED);
		button(row, 416, 18, 176, 48, "连接", NETWORK_1 + i, DEEP, MINT,
			   &ssid_action[i]);
		box(row, 0, 87, 602, 1, EDGE, 0);
	}
}
static void settings_page(lv_obj_t *p) {
	lv_obj_t *side = box(p, 0, 0, 238, 532, 0x0B1525, 0);
	type(side, 26, 39, "设置", &ui32, INK);
	setting_tab[0] =
		key_button(side, 18, 123, 200, 54, "显示与声音", PANEL_AUDIO, BG, INK,
				   ART_SUN, &settings_title[0]);
	setting_tab[1] =
		key_button(side, 18, 191, 200, 54, "存储管理", PANEL_STORAGE, BG, INK,
				   ART_DISK, &settings_title[1]);
	box(p, 238, 25, 1, 466, EDGE, 0);
	setting_tab[2] = key_button(side, 18, 256, 200, 54, "帮助与信息", HELP, BG,
								INK, ART_RADAR, &settings_title[2]);
	small(side, 24, 331, "主题色", MUTED);
	button(side, 18, 360, 62, 46, "绿", ACCENT_GREEN, 0x214A38, INK, NULL);
	button(side, 88, 360, 62, 46, "红", ACCENT_RED, 0x713641, INK, NULL);
	button(side, 158, 360, 62, 46, "橙", ACCENT_ORANGE, 0x75442D, INK, NULL);
	button(side, 18, 429, 202, 50, "浅色 / 深色", LIGHT_MODE, DEEP, INK, NULL);
	for (int i = 0; i < 3; i++)
		setting_body[i] = box(p, 264, 14, 740, 496, BG, 0);
	lv_obj_t *d = setting_body[0];
	field_art(d, 5, 30, 31, 31, ART_SUN, MINT);
	type(d, 55, 25, "屏幕亮度", &ui22, INK);
	small(d, 56, 69, "拖动调节背光，松手后保存。", MUTED);
	char pct[16];
	snprintf(pct, sizeof(pct), "%u%%", board_prefs()->brightness);
	bright_text = type(d, 505, 15, pct, &field_digits, MINT);
	align_right(bright_text, 192);
	slider(d, 57, 137, 617, true);
	sun_art = field_art(d, 58, 163, 617, 25, ART_RAMP, 0x62ABBB);
	field_level(sun_art, board_prefs()->brightness);
	box(d, 1, 206, 717, 1, EDGE, 0);
	field_art(d, 5, 235, 31, 31, ART_VOLUME, AMBER);
	type(d, 55, 231, "扬声器", &ui22, INK);
	small(d, 56, 273, "音量与触摸提示音", MUTED);
	snprintf(pct, sizeof(pct), "%u%%", board_prefs()->volume);
	vol_text = type(d, 505, 219, pct, &field_digits, AMBER);
	align_right(vol_text, 192);
	slider(d, 57, 335, 617, false);
	vol_art = field_art(d, 58, 361, 617, 25, ART_WAVE, 0xBD8E77);
	field_level(vol_art, board_prefs()->volume);
	button(d, 53, 413, 235, 52, "静音已关闭", MUTE, 0x182536, MUTED,
		   &mute_text);
	key_button(d, 305, 413, 260, 52, "试听提示音", PREVIEW_SOUND, 0x392B29,
			   AMBER, ART_PLAY, NULL);
	lv_obj_t *st = setting_body[1];
	type(st, 10, 23, "板载存储", &ui32, INK);
	disk_art = field_art(st, 12, 99, 95, 95, ART_DISK, MINT);
	space_text = type(st, 137, 110, "", &ui18, INK);
	mem_text = small(st, 137, 151, "", MUTED);
	small(st, 13, 211, "无需 SD 卡。仅设置与演示网络偏好写入闪存。", MUTED);
	box(st, 10, 255, 704, 1, EDGE, 0);
	log_count = type(st, 12, 279, "本次记录", &ui22, INK);
	for (int i = 0; i < 3; i++)
		log_labels[i] = small(st, 14, 327 + 42 * i, "", i ? MUTED : INK);
	button(st, 530, 279, 176, 45, "清空本次记录", CLEAR_RECORDS, 0x192635,
		   MUTED, NULL);
	mono(st, 13, 458, "Car Concept / Eric Chadwick, DGG / CC BY 4.0", 0x8597AE);
	lv_obj_t *h = setting_body[2];
	type(h, 15, 20, "AeroTrace", &ui32, MINT);
	char version[80];
	snprintf(version, sizeof(version), "风洞试验台   /   v%s", esp_app_get_description()->version);
	small(h, 16, 89, version, INK);
	small(h, 16, 137, "Hu Xin   ·   zeruik@qq.com", INK);
	box(h, 16, 192, 666, 1, EDGE, 0);
	small(h, 16, 223, "调整偏航角或回零，拖动观测画面旋转视角。", INK);
	small(h, 16, 265, "开启双风扇后拖动风速滑杆，观察烟流与尾流变化。", INK);
	small(h, 16, 307, "网络页搜索 2.4 GHz Wi-Fi，输入密码后自动联网校时。",
		  INK);
	small(h, 16, 370, "舵机、风扇与发烟器为模拟。", MUTED);
	mono(h, 16, 425, "CC BY-NC 4.0  /  Hu Xin", MUTED);
	settings_select(false);
}
static void pages_create(void) {
	for (int i = 0; i < 4; i++)
		page[i] = box(body, 0, 0, 1024, 532, BG, 0);
	home_page(page[OVERVIEW]);
	observation_page(page[OBSERVE]);
	network_page(page[NETWORK]);
	settings_page(page[SETTINGS]);
	stage = box(body, 0, 0, 1024, HOME_VIEW_H, STAGE, 0);
	if (frame) {
		canvas = lv_canvas_create(stage);
		lv_canvas_set_buffer(canvas, frame, VIEW_W, HOME_VIEW_H,
							 LV_COLOR_FORMAT_RGB565);
		lv_obj_set_pos(canvas, 0, 0);
		lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
	} else
		small(stage, 250, 145, "场景内存不足", AMBER);
	footer_scrim = box(stage, 0, HOME_VIEW_H - 56, 1024, 56, BG, 0);
	lv_obj_set_style_bg_grad_color(footer_scrim, c(BG), 0);
	lv_obj_set_style_bg_grad_dir(footer_scrim, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_bg_main_opa(footer_scrim, LV_OPA_TRANSP, 0);
	lv_obj_set_style_bg_grad_opa(footer_scrim, 215, 0);
	box(stage, 31, 20, 6, 6, MINT, 3);
	mode_label = small(stage, 47, 12, "实时模拟", MINT);
	view_caption = type(stage, 26, 38, "尾流观测", &ui32, INK);
	lv_obj_set_style_text_letter_space(view_caption, 2, 0);
	lv_obj_t *strip = box(stage, 466, HOME_VIEW_H - 35, 250, 28, STAGE, 0);
	lv_obj_set_style_bg_opa(strip, LV_OPA_TRANSP, 0);
	legend = strip;
	box(strip, 0, 10, 7, 7, 0x6ADDED, 4);
	small(strip, 16, 0, "气流粒子", MUTED);
	box(strip, 108, 10, 7, 7, AMBER, 4);
	small(strip, 124, 0, "示踪烟流", MUTED);
	scope_caption =
		small(stage, 26, HOME_VIEW_H - 33, "左侧进烟   →   右侧抽风", 0xBBCBDB);
	demo_control = key_button(stage, 844, HOME_VIEW_H - 52, 151, 42, "运行演示",
							  DEMO, 0x18283D, INK, ART_PLAY, &demo_label);
	lv_obj_set_style_radius(demo_control, 21, 0);
	edge(demo_control, 0x40536A);
}
static void update_clock(void) {
	char t[12];
	bool valid = board_clock(t);
	set_label(clock_label, t);
	set_label(clock_status, network.synced ? "NTP 校时"
							: board_usb_synced()
								? "USB 校时"
								: (valid ? "本地时钟" : "等待校时"));
	unsigned sec = (unsigned)(millis64() / 1000);
	char b[45];
	snprintf(b, sizeof(b), "运行  %02u:%02u:%02u", sec / 3600, sec / 60 % 60,
			 sec % 60);
	set_label(up_label, b);
}
static void start_interface(void) {
	lv_obj_clean(screen);
	boot_canvas = NULL;
	field_art(screen, 24, 12, 34, 37, ART_BRAND, MINT);
	type(screen, 68, 9, "风洞试验台", &ui22, INK);
	mono(screen, 70, 38, "FLOW LAB", 0x88A2B7);
	const field_art_t icons[] = {ART_HOME, ART_ORBIT, ART_WIFI, ART_SETTINGS};
	for (int i = 0; i < 4; i++) {
		int x = 219 + i * 104;
		nav[i] = button(screen, x, 0, 100, 64, "", NAV_BASE + i, BG, MUTED,
						&nav_text[i]);
		lv_obj_set_style_radius(nav[i], 0, 0);
		set_label(nav_text[i], page_names[i]);
		lv_obj_align(nav_text[i], LV_ALIGN_CENTER, 10, 0);
		nav_ink[i] = field_art(nav[i], 6, 22, 20, 20, icons[i], MUTED);
		nav_mark[i] = box(nav[i], 12, 60, 65, 2, MINT, 1);
	}
	box(screen, 0, 65, 1024, 1, EDGE, 0);
	net_header = small(screen, 655, 14, "Wi-Fi · 离线", MUTED);
	clock_status = small(screen, 655, 38, "等待校时", 0x7C91AD);
	box(screen, 832, 12, 1, 40, EDGE, 0);
	clock_label = type(screen, 849, 8, "--:--:--", &field_clock, MINT);
	up_label = small(screen, 851, 37, "运行  00:00:00", MUTED);
	body = box(screen, 0, 68, 1024, 532, BG, 0);
	wind.fan_level = board_prefs()->speed * .01f;
	pages_create();
	lv_color_filter_dsc_init(&theme_filter, theme_color);
	lv_color_filter_dsc_init(&scene_filter, theme_color);
	lv_obj_set_style_color_filter_dsc(screen, &theme_filter, 0);
	lv_obj_set_style_color_filter_opa(screen, LV_OPA_COVER, 0);
	lv_obj_set_style_color_filter_dsc(stage, &scene_filter, 0);
	ripple = box(screen, 0, 0, 2, 2, MINT, LV_RADIUS_CIRCLE);
	lv_obj_set_style_bg_opa(ripple, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(ripple, 2, 0);
	lv_obj_set_style_border_color(ripple, c(MINT), 0);
	show(ripple, false);
	breakout = field_art(screen, 0, 0, 102, 102, ART_IMPULSE, MINT);
	show(breakout, false);
	touch = bsp_display_get_input_dev();
	threaded_scene = frame && scene_player_start();
	started = true;
	last_input = now_ms();
	set_page(OVERVIEW);
	refresh_controls();
	refresh_network();
	update_clock();
	radio_init(board_prefs()->automatic);
	record_event("控制台就绪");
	ESP_LOGI("wind_ui",
			 "READY particle field display=1024x600 touch=%s SD=unused",
			 touch ? "GT911" : "unavailable");
	run_demo(true);
}
static void sample_touch(uint32_t now) {
	if (!touch)
		return;
	lv_point_t p;
	lv_indev_get_point(touch, &p);
	bool down = lv_indev_get_state(touch) == LV_INDEV_STATE_PRESSED;
	if (down) {
		last_input = now;
		wind.gallery = false;
		if (!pressed) {
			start_point = p;
			camera_start = wind.camera_goal;
			tilt_start = wind.tilt_goal;
			int h = active_page == OBSERVE ? OBS_VIEW_H : HOME_VIEW_H;
			bool demo_hit = p.x >= 835 && p.y >= 68 + h - 58;
			dragging = !pass_overlay && active_page <= OBSERVE && p.y >= 68 &&
					   p.y < 68 + h && !demo_hit;
			if (dragging)
				wind_touch(&wind, p.x, p.y - 68);
			ripple_time = now;
			ripple_x = p.x;
			ripple_y = p.y;
			show(ripple, true);
			show(breakout, true);
			lv_obj_set_pos(breakout, p.x - 51, p.y - 51);
			lv_obj_move_foreground(ripple);
			lv_obj_move_foreground(breakout);
		} else if (dragging) {
			wind.camera_goal =
				LIMIT(camera_start + (p.x - start_point.x) * .19f, -32, 32);
			wind.tilt_goal =
				LIMIT(tilt_start + (p.y - start_point.y) * .25f, -11, 60);
		}
	} else if (pressed) {
		int dx = p.x - start_point.x, dy = p.y - start_point.y;
		bool slider_area = active_page == SETTINGS && !storage_page &&
						   start_point.x >= 298 &&
						   ((start_point.y >= 194 && start_point.y <= 253) ||
							(start_point.y >= 392 && start_point.y <= 452));
		if (active_page == OVERVIEW && start_point.x >= 510 &&
			start_point.x <= 751 && start_point.y >= 485 &&
			start_point.y <= 528)
			slider_area = true;
		if (!dragging && !slider_area && !pass_overlay && abs(dx) > 85 &&
			abs(dx) > abs(dy) * 1.7f) {
			int next = active_page + (dx < 0 ? 1 : -1);
			if (next >= OVERVIEW && next <= SETTINGS)
				set_page(next);
		}
		dragging = false;
	}
	pressed = down;
	if (ripple_time) {
		unsigned age = now - ripple_time;
		if (age >= 440) {
			show(ripple, false);
			show(breakout, false);
			ripple_time = 0;
		} else {
			int r = 6 + (int)(age * .095f);
			lv_obj_set_pos(ripple, ripple_x - r, ripple_y - r);
			lv_obj_set_size(ripple, 2 * r, 2 * r);
			lv_obj_set_style_border_opa(ripple,
										(lv_opa_t)(192 * (440 - age) / 440), 0);
			field_level(breakout, age * 100 / 440);
		}
	}
}
static void tick(lv_timer_t *timer) {
	uint32_t now = now_ms();
	if (!started) {
		uint32_t age = now - boot_time;
		int pct = (int)(age * 99 / 2850);
		if (pct > (ready ? 100 : 72))
			pct = ready ? 100 : 72;
		lv_bar_set_value(boot_bar, pct, LV_ANIM_OFF);
		char text[12];
		snprintf(text, sizeof(text), "%d%%", pct);
		set_label(boot_pct, text);
		set_label(boot_status,
				  ready ? "正在装载粒子流场" : "正在初始化显示与音频");
		if (frame && now - last_render >= 65) {
			wind_boot_frame(frame, pct / 100.f, age * .001f);
			lv_obj_invalidate(boot_canvas);
			last_render = now;
		}
		if (ready && pct >= 100) {
			start_interface();
			last_tick = now;
			last_render = 0;
		}
		return;
	}
	float dt = fminf((now - last_tick) * .001f, .18f);
	last_tick = now;
	sample_touch(now);
	if (auto_demo) {
		uint32_t age = now - demo_at;
		if (stage_demo == 0 && age >= 1000) {
			wind.smoke = true;
			stage_demo++;
		}
		if (stage_demo == 1 && age >= 3200) {
			wind.target = 10;
			stage_demo++;
		}
		if (stage_demo == 2 && age >= 9000) {
			wind.target = -5;
			stage_demo++;
		}
		if (stage_demo == 3 && age >= 14300) {
			wind.target = 0;
			stage_demo++;
		}
		if (stage_demo == 4 && age >= 17100) {
			wind.smoke = false;
			stage_demo++;
		}
		if (stage_demo == 5 && age >= 19300) {
			wind.fan = false;
			auto_demo = false;
			record_event("演示结束");
		}
	}
	if (now - last_input >= 30000u) {
		if (pass_overlay)
			cancel_pass();
		wind.camera_goal = wind.tilt_goal = 0;
		if (active_page != OVERVIEW)
			set_page(OVERVIEW);
		wind.gallery = !wind.fan && !wind.smoke && !auto_demo;
	}
	wind_advance(&wind, dt);
	if (radio_view(&network, network.version))
		refresh_network();
	unsigned elapsed = 0;
	if (threaded_scene &&
		scene_player_collect(&frame, view_generation, &elapsed)) {
		atomic_store(&render_us, elapsed);
		lv_canvas_set_buffer(canvas, frame, VIEW_W,
							 active_page == OBSERVE ? OBS_VIEW_H : HOME_VIEW_H,
							 LV_COLOR_FORMAT_RGB565);
		lv_obj_invalidate(canvas);
		frame_count++;
	}
	if (active_page <= OBSERVE && frame &&
		(last_render == 0 || now - last_render >= 30)) {
		if (threaded_scene) {
			if (scene_player_request(&wind, active_page == OBSERVE,
									 view_generation))
				last_render = now;
		} else {
			int64_t start = esp_timer_get_time();
			wind_render(frame, &wind, active_page == OBSERVE);
			atomic_store(&render_us, (unsigned)(esp_timer_get_time() - start));
			lv_obj_invalidate(canvas);
			frame_count++;
			last_render = now;
		}
	}
	if (active_page <= OBSERVE && now - last_scene_tick >= 85) {
		refresh_controls();
		last_scene_tick = now;
	}
	if (active_page == NETWORK && now - last_scene_tick > 140) {
		lv_obj_invalidate(radar);
		last_scene_tick = now;
	}
	if (now - last_second >= 1000) {
		atomic_store(&observed_fps, (frame_count - baseline_frames) * 1000 /
										(now - last_second));
		baseline_frames = frame_count;
		last_second = now;
		update_clock();
		if (active_page == SETTINGS && storage_page)
			refresh_storage();
	}
}
void panel_boot(void) {
	screen = lv_screen_active();
	lv_obj_set_style_bg_color(screen, c(BG), 0);
	lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
	lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
	frame = heap_caps_aligned_calloc(128, 1, VIEW_W * VIEW_BUFFER_H * 2,
									 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	field_art(screen, 38, 28, 40, 42, ART_BRAND, MINT);
	type(screen, 91, 27, "风洞试验台", &ui22, INK);
	mono(screen, 94, 57, "FLOW LAB", MUTED);
	if (frame) {
		boot_canvas = lv_canvas_create(screen);
		lv_canvas_set_buffer(boot_canvas, frame, VIEW_W, HOME_VIEW_H,
							 LV_COLOR_FORMAT_RGB565);
		lv_obj_set_pos(boot_canvas, 0, 104);
		wind_boot_frame(frame, 0, 0);
	}
	boot_status = type(screen, 47, 464, "正在初始化显示", &ui18, MUTED);
	boot_pct = type(screen, 818, 438, "0%", &field_digits, MINT);
	align_right(boot_pct, 153);
	boot_bar = lv_bar_create(screen);
	lv_obj_set_size(boot_bar, 928, 5);
	lv_obj_set_pos(boot_bar, 48, 525);
	lv_obj_set_style_bg_color(boot_bar, c(EDGE), 0);
	lv_obj_set_style_bg_color(boot_bar, c(MINT), LV_PART_INDICATOR);
	boot_time = now_ms();
	lv_timer_create(tick, 16, NULL);
}
void panel_ready(void) { ready = true; }
void panel_statistics(unsigned *fps, unsigned *microseconds) {
	*fps = atomic_load(&observed_fps);
	*microseconds = atomic_load(&render_us);
}
#ifdef WIND_PANEL_ACCEPTANCE
/* This input source is compiled only in the bench acceptance build. A real
   finger always takes priority over replayed coordinates. */
static lv_indev_read_cb_t physical_read;
static lv_point_t replay_point;
static bool replay_enabled, replay_down;
static void replay_read(lv_indev_t *dev, lv_indev_data_t *out) {
	physical_read(dev, out);
	if (out->state == LV_INDEV_STATE_PRESSED) {
		replay_enabled = false;
		return;
	}
	if (replay_enabled) {
		out->point = replay_point;
		out->state =
			replay_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
	}
}
void panel_acceptance(const char *arg) {
	if (!bsp_display_lock(1500))
		return;
	if (started && touch) {
		if (!physical_read) {
			physical_read = lv_indev_get_read_cb(touch);
			lv_indev_set_read_cb(touch, replay_read);
		}
		int x, y;
		char mode;
		if (sscanf(arg, "P %c %d %d", &mode, &x, &y) == 3 && x >= 0 &&
			x < 1024 && y >= 0 && y < 600) {
			replay_point = (lv_point_t){x, y};
			replay_down = mode == 'D';
			replay_enabled = true;
		} else if (!strncmp(arg, "TEXT ", 5) && pass_entry) {
			lv_textarea_set_text(pass_entry, arg + 5);
		} else if (!strcmp(arg, "END")) {
			replay_enabled = false;
			replay_down = false;
		}
		unsigned stages[5];
		wind_profile(stages);
		printf("WT-TEST-OK page=%d target=%d yaw=%d fan=%d smoke=%d camera=%d "
			   "tilt=%d scan=%d net=%d saved=%u auto=%u bright=%u vol=%u "
			   "mute=%u entry=%d storage=%d logs=%u demo=%d gallery=%d fps=%u "
			   "us=%u routes=%u background=%u guides=%u dots=%u model=%u\n",
			   active_page, (int)wind.target, (int)wind.yaw, wind.fan,
			   wind.smoke, (int)wind.camera, (int)wind.tilt, network.count,
			   !!network.connected[0], board_prefs()->network,
			   board_prefs()->automatic, board_prefs()->brightness,
			   board_prefs()->volume, board_prefs()->muted,
			   pass_overlay != NULL, storage_page, log_size, auto_demo,
			   wind.gallery, atomic_load(&observed_fps),
			   atomic_load(&render_us), stages[0], stages[1], stages[2],
			   stages[3], stages[4]);
		fflush(stdout);
	}
	bsp_display_unlock();
}
#endif
