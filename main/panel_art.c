#include "panel_art.h"
#include <math.h>
#include <stdint.h>
typedef struct {
	lv_layer_t *layer;
	lv_color_t color;
	int x, y, w, h;
} art_t;
static void stroke(art_t *a, float x, float y, float xx, float yy, int width,
				   int opacity) {
	lv_draw_line_dsc_t d;
	lv_draw_line_dsc_init(&d);
	d.color = a->color;
	d.width = width;
	d.opa = opacity;
	d.round_start = 1;
	d.round_end = 1;
	d.p1 = (lv_point_precise_t){a->x + x * a->w, a->y + y * a->h};
	d.p2 = (lv_point_precise_t){a->x + xx * a->w, a->y + yy * a->h};
	lv_draw_line(a->layer, &d);
}
static void circle(art_t *a, float x, float y, float r, float begin, float end,
				   int width, int opacity) {
	lv_draw_arc_dsc_t d;
	lv_draw_arc_dsc_init(&d);
	d.color = a->color;
	d.width = width;
	d.opa = opacity;
	d.rounded = 1;
	d.center.x = a->x + x * a->w;
	d.center.y = a->y + y * a->h;
	d.radius = r * a->w;
	d.start_angle = begin;
	d.end_angle = end;
	lv_draw_arc(a->layer, &d);
}
static void dot(art_t *a, float x, float y, int width, int opacity) {
	stroke(a, x, y, x + .001f, y, width, opacity);
}
static void render(lv_event_t *e) {
	lv_obj_t *o = lv_event_get_target_obj(e);
	lv_area_t coords;
	lv_obj_get_coords(o, &coords);
	art_t a = {lv_event_get_layer(e),
			   lv_obj_get_style_text_color(o, LV_PART_MAIN),
			   coords.x1,
			   coords.y1,
			   lv_area_get_width(&coords) - 1,
			   lv_area_get_height(&coords) - 1};
	int k = (int)(intptr_t)lv_event_get_user_data(e),
		value = (int)(intptr_t)lv_obj_get_user_data(o);
	int w = a.w > 38 ? 3 : 2;
	switch (k) {
	case ART_BRAND:
		for (int j = 0; j < 3; j++) {
			a.color = lv_color_hex(j == 0 ? 0xB8FAEF
										  : (j == 1 ? 0x6CDEEF : 0x918BFF));
			float x = .04f + j * .035f, y = .68f + j * .107f;
			for (int i = 1; i <= 12; i++) {
				float t = i / 12.f,
					  xx = .04f + j * .035f + t * (.92f - j * .04f);
				float yy = .68f + j * .107f - .59f * (t * t * (3 - 2 * t)) +
						   .085f * sinf(t * 6.2832f);
				stroke(&a, x, y, xx, yy, w, 255);
				x = xx;
				y = yy;
			}
		}
		break;
	case ART_HOME:
		for (int i = 0; i < 3; i++) {
			stroke(&a, .13f, .25f + i * .25f, .86f, .25f + i * .25f, 2, 190);
			dot(&a, .33f + .18f * (i % 2), .25f + i * .25f, 4, 255);
		}
		break;
	case ART_ORBIT:
		circle(&a, .5, .51, .34, 0, 360, w, 245);
		circle(&a, .5, .51, .14, 0, 360, 1, 190);
		stroke(&a, .08, .75, .88, .26, 1, 255);
		break;
	case ART_WIFI:
		for (int i = 0; i < 3; i++)
			circle(&a, .5, .85, .22f + i * .22f, 228, 312, w, 245);
		dot(&a, .5, .82, 3, 255);
		break;
	case ART_SETTINGS:
		for (int i = 0; i < 3; i++) {
			float x = .2f + i * .3f;
			stroke(&a, x, .1f, x, .9f, 1, 220);
			float y = i == 1 ? .34f : .65f;
			stroke(&a, x - .08f, y, x + .08f, y, 3, 255);
		}
		break;
	case ART_FAN:
		circle(&a, .5, .5, .41, 0, 360, 1, 135);
		for (int i = 0; i < 5; i++) {
			float q = (i / 5.f + value / 100.f) * 6.2832f;
			stroke(&a, .5f + .10f * cosf(q), .5f + .10f * sinf(q),
				   .5f + .31f * cosf(q + .45f), .5f + .31f * sinf(q + .45f), w,
				   255);
			stroke(&a, .5f + .31f * cosf(q + .45f), .5f + .31f * sinf(q + .45f),
				   .5f + .25f * cosf(q + .81f), .5f + .25f * sinf(q + .81f), w,
				   210);
		}
		dot(&a, .5, .5, 4, 255);
		break;
	case ART_SMOKE:
		for (int j = 0; j < 3; j++) {
			float x = .23f + j * .24f, y = .86f;
			for (int i = 1; i <= 10; i++) {
				float t = i / 10.f,
					  xx = .23f + j * .24f +
						   .09f * sinf(t * 6.28f + value * .03f),
					  yy = .86f - .7f * t;
				stroke(&a, x, y, xx, yy, w, 240);
				x = xx;
				y = yy;
			}
		}
		break;
	case ART_PLAY:
		stroke(&a, .29, .17, .76, .49, w, 255);
		stroke(&a, .76, .49, .29, .82, w, 255);
		stroke(&a, .29, .82, .29, .17, w, 255);
		break;
	case ART_POWER:
		circle(&a, .5, .54, .35, 304, 236, w, 255);
		stroke(&a, .5, .1, .5, .48, w, 255);
		break;
	case ART_SUN:
		circle(&a, .5, .5, .20, 0, 360, w, 255);
		for (int i = 0; i < 12; i++) {
			float t = i * .523599f;
			stroke(&a, .5f + .32f * cosf(t), .5f + .32f * sinf(t),
				   .5f + .43f * cosf(t), .5f + .43f * sinf(t), w,
				   180 + value / 2);
		}
		break;
	case ART_VOLUME:
		stroke(&a, .09, .39, .26, .39, w, 240);
		stroke(&a, .26, .39, .49, .2, w, 240);
		stroke(&a, .49, .2, .49, .79, w, 240);
		stroke(&a, .49, .79, .26, .61, w, 240);
		stroke(&a, .26, .61, .09, .61, w, 240);
		stroke(&a, .09, .61, .09, .39, w, 240);
		circle(&a, .44, .5, .27, 311, 50, w, 235);
		circle(&a, .44, .5, .45, 318, 42, w, 170);
		break;
	case ART_RADAR: {
		unsigned t = lv_tick_get();
		float angle = (t % 4400) * .001428f;
		for (int i = 1; i <= 4; i++)
			circle(&a, .5, .5, .105f * i, 0, 360, 1, 37 + i * 10);
		stroke(&a, .04, .5, .96, .5, 1, 60);
		stroke(&a, .5, .04, .5, .96, 1, 60);
		for (int i = 0; i < 7; i++) {
			float q = angle - i * .053f;
			stroke(&a, .5, .5, .5f + .421f * cosf(q), .5f + .421f * sinf(q), 1,
				   100 - i * 12);
		}
		for (int i = 0; i < value && i < 3; i++) {
			float q = i * 2.34f + .5f, r = .12f + .096f * i;
			float x = .5f + r * cosf(q), y = .5f + r * sinf(q);
			circle(&a, x, y, .026, 0, 360, 1, 160);
			dot(&a, x, y, 3, 245);
		}
		dot(&a, .5, .5, 4, 255);
		break;
	}
	case ART_WAVE:
		for (int i = 0; i < 43; i++) {
			float t = i / 42.f;
			float env = .19f + .82f * sinf(t * 3.14159f);
			float h =
				(.035f +
				 .35f * (value / 100.f) * env *
					 (.3f + .7f * fabsf(sinf(t * 20 + .6f * sinf(t * 13)))));
			stroke(&a, t, .5f - h, t, .5f + h, 2, 105 + (int)(130 * env));
		}
		break;
	case ART_IMPULSE: {
		float t = value / 100.f;
		for (int i = 0; i < 12; i++) {
			float q = i * .5236f + .11f, r = .12f + .36f * t,
				  rr = r + .045f * (1 - t);
			stroke(&a, .5f + r * cosf(q), .5f + r * sinf(q), .5f + rr * cosf(q),
				   .5f + rr * sinf(q), 1, 220 * (1 - t));
		}
		break;
	}
	case ART_DISK:
		circle(&a, .5, .5, .38, 0, 360, w, 85);
		circle(&a, .5, .5, .38, 270, 270 + value * 3.6f, w + 1, 255);
		circle(&a, .5, .5, .23, 0, 360, 1, 105);
		dot(&a, .5, .5, 4, 220);
		break;
	case ART_RAMP:
		for (int i = 0; i < 42; i++) {
			float x = (i + .5f) / 42.f;
			float top = .85f - .68f * x;
			stroke(&a, x, top, x, .88f, 2, i * 100 / 42 < value ? 224 : 58);
		}
		break;
	case ART_STREAM: {
		float phase = (lv_tick_get() % 3600) * .00174533f;
		for (int j = 0; j < 3; j++) {
			float prior = .5f;
			for (int i = 1; i <= 32; i++) {
				float x = i / 32.f;
				float y = .5f + (value / 100.f) * sinf(x * 3.14159f) *
									(.27f * sinf(x * 10 - phase + j * .7f) +
									 (j - 1) * .15f);
				stroke(&a, (i - 1) / 32.f, prior, x, y, 1, 80 + j * 49);
				prior = y;
			}
		}
		break;
	}
	}
}
lv_obj_t *field_art(lv_obj_t *p, int x, int y, int w, int h, field_art_t kind,
					unsigned color) {
	lv_obj_t *o = lv_obj_create(p);
	lv_obj_remove_style_all(o);
	lv_obj_set_pos(o, x, y);
	lv_obj_set_size(o, w, h);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
	lv_obj_add_event_cb(o, render, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)kind);
	return o;
}
void field_level(lv_obj_t *o, int v) {
	if (!o || (int)(intptr_t)lv_obj_get_user_data(o) == v)
		return;
	lv_obj_set_user_data(o, (void *)(intptr_t)v);
	lv_obj_invalidate(o);
}
