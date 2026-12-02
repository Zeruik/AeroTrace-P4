#include "wind_graphics.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "driver/ppa.h"
#include "esp_log.h"
static ppa_client_handle_t ambient_scaler;
static uint8_t *ambient_input;
#endif
#ifdef WIND_PANEL_ACCEPTANCE
#include "esp_timer.h"
#include <stdatomic.h>
static atomic_uint costs[5];
void wind_profile(unsigned us[5]) {
	for (int i = 0; i < 5; i++)
		us[i] = atomic_load(&costs[i]);
}
#define TIME_BEGIN() int64_t checkpoint = esp_timer_get_time()
#define TIME_END(i)                                                            \
	do {                                                                       \
		int64_t end = esp_timer_get_time();                                    \
		atomic_store(&costs[i], (unsigned)(end - checkpoint));                 \
		checkpoint = end;                                                      \
	} while (0)
#else
#define TIME_BEGIN() ((void)0)
#define TIME_END(i) ((void)0)
#endif

enum {
	LANES = 108,
	AIR_LANES = 76,
	NODES = 69,
	MAX_DOTS = 94,
	G = 8,
	GW = VIEW_W / G + 1,
	GH = (OBS_VIEW_H + G - 1) / G + 1,
	CELLS = GW * GH
};
#define TAU 6.28318530718f
typedef struct {
	int16_t x, y;
} vertex2_t; /* quarter-pixel screen coordinates */
typedef struct {
	uint16_t phase;
	uint8_t brightness, style;
} spark_t;
typedef struct {
	float ct, st, offset, speed, radius, jitter;
	uint8_t family;
} lane_t;
typedef struct {
	vertex2_t routes[LANES][NODES];
	lane_t lanes[LANES];
	uint16_t glow[3][CELLS], work[CELLS];
	uint8_t base[CELLS][3], light[CELLS][3];
	float obstruction[NODES], wake[NODES], mouth[NODES], station[NODES];
	uint16_t ink[4][NODES];
	int base_height;
} field_t;
static field_t *field;
static uint16_t *frame;
static camera_t view;
static float table[1024];
static uint32_t rng = 0x62457u;
static spark_t *seeds;
static uint16_t exposure[4][18][32];
static float random_unit(void) {
	rng = rng * 1664525u + 1013904223u;
	return (rng >> 8) * (1 / 16777216.f);
}
static float wave(float turns) {
	return table[(unsigned)(int)(turns * 1024) & 1023];
}
static float ease(float x) {
	x = bound(x, 0, 1);
	return x * x * (3 - 2 * x);
}
static unsigned hue_channel(unsigned color, int shift) {
	return (color >> shift) & 255;
}
static uint16_t ramp(unsigned a, unsigned b, float t) {
	float u = 1 - t;
	return color565((unsigned)(hue_channel(a, 16) * u + hue_channel(b, 16) * t),
					(unsigned)(hue_channel(a, 8) * u + hue_channel(b, 8) * t),
					(unsigned)(hue_channel(a, 0) * u + hue_channel(b, 0) * t));
}
static bool prepare(void) {
	if (field)
		return true;
#ifdef ESP_PLATFORM
	if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL |
										 MALLOC_CAP_8BIT) >
		sizeof(*field) + 100 * 1024)
		field = heap_caps_calloc(1, sizeof(*field),
								 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
	if (!field)
		field = art_alloc(sizeof(*field));
	if (!field)
		return false;
	seeds = art_alloc(sizeof(*seeds) * LANES * MAX_DOTS);
	if (!seeds) {
		free(field);
		field = NULL;
		return false;
	}
	for (int i = 0; i < 1024; i++)
		table[i] = sinf(i * (TAU / 1024));
	for (int j = 0; j < LANES; j++) {
		lane_t *l = &field->lanes[j];
		bool smoke = j >= AIR_LANES;
		float angle =
			(j * (smoke ? .618034f : .381966f) + random_unit() * .027f);
		l->ct = wave(angle + .25f);
		l->st = wave(angle);
		l->radius = .24f + .76f * random_unit();
		l->offset = random_unit();
		l->speed = .87f + random_unit() * .28f;
		l->jitter = random_unit();
		l->family =
			smoke ? 2
				  : (l->st + .45f * l->ct < -.22f ? 1 : (j % 9 == 0 ? 3 : 0));
		int count = smoke ? MAX_DOTS : 79;
		for (int i = 0; i < count; i++) {
			unsigned seed = (unsigned)(i * 1723 + j * 7351 + i * j * 47);
			unsigned jitter = (seed ^ (seed >> 4)) & 255;
			seeds[j * MAX_DOTS + i] = (spark_t){
				(uint16_t)((i + .83f * jitter / 255.f) * (NODES - 1) * 256 /
						   count),
				(uint8_t)(119 + (jitter * 136 >> 8)),
				(uint8_t)((seed % 13 < 3 ? 1 : 0) | ((seed & 7) < 2 ? 2 : 0) |
						  ((seed & 255) == 1 ? 4 : 0))};
		}
	}
	for (int k = 0; k < NODES; k++) {
		float x = -455 + 1010.f * k / (NODES - 1);
		float q = (x + 4) / 154, q2 = q * q;
		field->station[k] = x;
		field->obstruction[k] = 1 / (1 + q2 * q2);
		field->wake[k] = ease((x - 80) / 178);
		field->mouth[k] = ease((x + 405) / 190);
		float t = ease((x - 40) / 375);
		field->ink[0][k] = ramp(0x39C8F3, 0x64F3DF, t);
		field->ink[1][k] = ramp(0x5678EF, 0xAA80FA, t);
		field->ink[2][k] = ramp(0xFFA65F, 0xFFD49B, t);
		field->ink[3][k] = ramp(0x9AE8FC, 0xE2F7F5, t);
	}
	for (int family = 0; family < 4; family++)
		for (int slice = 0; slice < 18; slice++) {
			uint16_t c = field->ink[family][slice * 4];
			unsigned r = c >> 11, g = (c >> 5) & 63, b = c & 31;
			for (int a = 0; a < 32; a++)
				exposure[family][slice][a] =
					(uint16_t)(((r * a + 15) / 31) << 11 |
							   ((g * a + 15) / 31) << 5 | ((b * a + 15) / 31));
		}
#ifdef ESP_PLATFORM
	ppa_client_config_t client = {.oper_type = PPA_OPERATION_SRM};
	ambient_input =
		heap_caps_aligned_calloc(128, 1, (VIEW_W / 4) * (VIEW_BUFFER_H / 4) * 3,
								 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (ambient_input &&
		ppa_register_client(&client, &ambient_scaler) == ESP_OK)
		ESP_LOGI("wind_field", "PPA atmosphere enabled");
#endif
	return true;
}
static inline void add(int x, int y, uint16_t c, unsigned a) {
	if (!a || (unsigned)x >= VIEW_W || (unsigned)y >= (unsigned)view.height)
		return;
	uint16_t *p = frame + y * VIEW_W + x;
	unsigned old = *p, r = (old >> 11) + (((c >> 11) * a + 128) >> 8);
	unsigned g = ((old >> 5) & 63) + ((((c >> 5) & 63) * a + 128) >> 8),
			 b = (old & 31) + (((c & 31) * a + 128) >> 8);
	*p = (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 |
					(b > 31 ? 31 : b));
}
static void line(float ax, float ay, float bx, float by, uint16_t col,
				 int alpha) {
	float dx = bx - ax, dy = by - ay;
	int steps = (int)fmaxf(fabsf(dx), fabsf(dy));
	if (steps < 1) {
		add((int)ax, (int)ay, col, alpha);
		return;
	}
	bool horizontal = fabsf(dx) > fabsf(dy);
	float ix = dx / steps, iy = dy / steps;
	for (int i = 0; i < steps; i++, ax += ix, ay += iy) {
		int x = (int)floorf(ax), y = (int)floorf(ay);
		unsigned lower = (unsigned)((horizontal ? ay - y : ax - x) * alpha);
		add(x, y, col, alpha - lower);
		add(x + !horizontal, y + horizontal, col, lower);
	}
}
static void wire(float x, float y, float z, float xx, float yy, float zz,
				 uint16_t col, int a) {
	projected_t p = project3(&view, x, y, z), q = project3(&view, xx, yy, zz);
	line(p.x, p.y, q.x, q.y, col, a);
}
static void background(int height) {
	int gh = (height + 7) / 8 + 1;
	if (field->base_height == height)
		return;
	field->base_height = height;
	for (int j = 0; j < gh; j++)
		for (int i = 0; i < GW; i++) {
			float x = i / (float)(GW - 1), y = j / (float)(gh - 1);
			float a = fmaxf(0, 1 - ((x - .34f) * (x - .34f) * 2.5f +
									(y - .54f) * (y - .54f) * 2.8f));
			float v = fmaxf(0, 1 - ((x - .79f) * (x - .79f) * 7 +
									(y - .52f) * (y - .52f) * 3.1f));
			uint8_t *dst = field->base[j * GW + i];
			dst[0] = (uint8_t)(5 + 4 * a * a + 6 * v * v);
			dst[1] = (uint8_t)(10 + 12 * a * a + 2 * v);
			dst[2] = (uint8_t)(21 + 18 * a + 18 * v * v);
		}
}
static void energy_at(int x, int y, int group, int intensity) {
	if ((unsigned)x >= VIEW_W || (unsigned)y >= (unsigned)view.height)
		return;
	int k = (y / G) * GW + x / G, fx = x & 7, fy = y & 7;
	uint16_t *p = field->glow[group] + k;
	p[0] += (intensity * (8 - fx) * (8 - fy)) >> 6;
	p[1] += (intensity * fx * (8 - fy)) >> 6;
	p[GW] += (intensity * (8 - fx) * fy) >> 6;
	p[GW + 1] += (intensity * fx * fy) >> 6;
}
static void routes(const wind_state_t *s, float power, float exhibit,
				   float reveal) {
	float sn = sinf(s->yaw * .01745329f);
	float time = s->phase, flow = s->travel;
	int gh = (view.height + 7) / 8 + 1;
	for (int i = 0; i < 3; i++)
		memset(field->glow[i], 0, gh * GW * sizeof(uint16_t));
	for (int j = 0; j < LANES; j++) {
		lane_t l = field->lanes[j];
		bool smoke = j >= AIR_LANES;
		float side = l.ct >= 0 ? 1 : -1;
		float group = l.ct * .24f + l.st * .18f + l.jitter * .14f;
		for (int k = 0; k < NODES; k++) {
			float x = field->station[k], body = field->obstruction[k],
				  wake = field->wake[k], inlet = field->mouth[k];
			float spread = smoke ? (4 + inlet * (12 + 23 * l.radius))
								 : (38 + 68 * l.radius);
			float y = l.ct * spread;
			float z = 46 + l.st * spread * .56f;
			if (smoke)
				z = 39 + (z - 46) * inlet;
			float wav = wave(x * .0016f - flow * .00085f + group);
			y += body * (l.ct * (71 + 16 * l.radius) + x * sn * .78f);
			z += body * (fmaxf(-12, l.st * 30) + 18 + 11 * l.radius);
			y += wav * (3 + 9 * inlet) * (.24f + .76f * power);
			float theta = (x - 114) * .00405f - flow * .00090f + group +
						  (side < 0 ? .47f : 0);
			float radius = (smoke ? 47 : 60) * (.55f + .95f * l.radius) *
						   (1 + .18f * wave(time * .13f + group));
			float wake_y = side * (29 + 18 * l.radius) + s->yaw * 1.1f +
						   wave(theta + .25f) * radius;
			float wake_z = 53 + wave(theta) * radius * .85f +
						   10 * wave(theta * .54f + .16f);
			y += wake * (wake_y - y);
			z += wake * (wake_z - z);
			float intake = ease((x - 385) / 178);
			y += intake * (side * 55 - y) * .77f;
			z += intake * (48 - z) * .64f;
			if (smoke && power < .9f)
				z += (1 - power) * inlet *
					 (32 + 11 * wave(time * .16f + x * .004f));
			z = fmaxf(5, z);
			float roll = wake * (1 - .65f * intake) * (40 + 32 * l.radius) *
						 wave(theta + .19f);
			projected_t p = project3(&view, x + roll, y, z);
			if (s->touch_age > 0 && s->touch_age < .86f) {
				float dx = p.x - s->touch_x, dy = p.y - s->touch_y,
					  rr = dx * dx + dy * dy;
				if (rr < 64000 && rr > 9) {
					float r = sqrtf(rr),
						  ring = 1 - fabsf(r - s->touch_age * 255) / 42;
					if (ring > 0) {
						float force =
							ring * ring * (1 - s->touch_age / .86f) * 15 / r;
						p.x += dx * force;
						p.y += dy * force;
					}
				}
			}
			field->routes[j][k] =
				(vertex2_t){(int16_t)(p.x * 4), (int16_t)(p.y * 4)};
			float plume = smoke ? fmaxf(s->smoke_cells[k], exhibit * .83f)
								: (.21f + .79f * power);
			float fade =
				ease((x + (smoke ? 405 : 473)) / 55) * (1 - .67f * intake);
			if ((k & 1) == (j & 1) && plume > .012f && reveal > .03f)
				energy_at((int)p.x, (int)p.y, l.family == 3 ? 0 : l.family,
						  (int)((smoke ? 118 : 83) * plume * fade * reveal));
		}
	}
}
static void atmosphere(void) {
	int gh = (view.height + 7) / 8 + 1;
	background(view.height);
	for (int ch = 0; ch < 3; ch++) {
		uint16_t *g = field->glow[ch], *work = field->work;
		for (int j = 0; j < gh; j++)
			for (int i = 0; i < GW; i++) {
				int k = j * GW + i, left = i ? i - 1 : i,
					right = i + 1 < GW ? i + 1 : i;
				work[k] =
					(g[j * GW + left] + 2 * g[k] + g[j * GW + right]) >> 2;
			}
		for (int j = 0; j < gh; j++)
			for (int i = 0; i < GW; i++) {
				int k = j * GW + i, above = j ? j - 1 : j,
					below = j + 1 < gh ? j + 1 : j;
				g[k] = (work[above * GW + i] + 2 * work[k] +
						work[below * GW + i]) >>
					   2;
			}
	}
	for (int k = 0; k < gh * GW; k++) {
		unsigned a = field->glow[0][k], b = field->glow[1][k],
				 h = field->glow[2][k];
		a = 98 * a / (78 + a);
		b = 90 * b / (70 + b);
		h = 98 * h / (82 + h);
		uint8_t *v = field->light[k], *base = field->base[k];
		v[0] = base[0] + (a >> 4) + (b >> 1) + h;
		v[1] = base[1] + (a * 5 >> 3) + (b >> 2) + (h * 3 >> 3);
		v[2] = base[2] + (a * 3 >> 2) + b + (h >> 3);
	}
#ifdef ESP_PLATFORM
	if (ambient_scaler) {
		int h = (view.height + 3) / 4;
		static const uint8_t dither[4][4] = {
			{0, 5, 1, 6}, {4, 2, 7, 3}, {1, 6, 0, 5}, {7, 3, 4, 2}};
		for (int y = 0; y < h; y++)
			for (int x = 0; x < VIEW_W / 4; x++) {
				uint8_t *in = ambient_input + (y * (VIEW_W / 4) + x) * 3;
				int xy = (y >> 1) * GW + (x >> 1), right = x & 1,
					down = (y & 1) * GW;
				const uint8_t *a = field->light[xy],
							  *b = field->light[xy + right];
				const uint8_t *c = field->light[xy + down],
							  *d = field->light[xy + down + right];
				unsigned noise = dither[y & 3][x & 3];
				for (int ch = 0; ch < 3; ch++) {
					unsigned sample =
						((a[ch] + b[ch] + c[ch] + d[ch] + 2) >> 2) +
						(ch == 1 ? noise >> 1 : noise);
					in[2 - ch] = sample > 255 ? 255 : sample;
				}
			}
		ppa_srm_oper_config_t op = {
			.in = {.buffer = ambient_input,
				   .pic_w = VIEW_W / 4,
				   .pic_h = h,
				   .block_w = VIEW_W / 4,
				   .block_h = h,
				   .srm_cm = PPA_SRM_COLOR_MODE_RGB888},
			.out = {.buffer = frame,
					.buffer_size = VIEW_W * VIEW_BUFFER_H * 2,
					.pic_w = VIEW_W,
					.pic_h = h * 4,
					.srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.scale_x = 4,
			.scale_y = 4,
			.rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
			.mode = PPA_TRANS_MODE_BLOCKING};
		if (ppa_do_scale_rotate_mirror(ambient_scaler, &op) == ESP_OK)
			return;
		ESP_LOGW("wind_field", "Using software atmosphere");
		ppa_unregister_client(ambient_scaler);
		ambient_scaler = NULL;
	}
#endif
	static const unsigned dither[2][4] = {{0, 5, 1, 6}, {4, 2, 7, 3}};
	for (int y = 0; y < view.height; y += 2) {
		uint32_t *dst = (uint32_t *)(frame + y * VIEW_W);
		int j = y / 8, fy = y & 7;
		uint8_t (*a)[3] = field->light + j * GW, (*b)[3] = a + GW;
		int left[3];
		for (int ch = 0; ch < 3; ch++)
			left[ch] = a[0][ch] * (8 - fy) + b[0][ch] * fy;
		for (int i = 0; i < GW - 1; i++) {
			int end[3];
			for (int ch = 0; ch < 3; ch++)
				end[ch] = a[i + 1][ch] * (8 - fy) + b[i + 1][ch] * fy;
			int r = left[0] * 8, g = left[1] * 8, bl = left[2] * 8;
			int dr = end[0] - left[0], dg = end[1] - left[1],
				db = end[2] - left[2];
			for (int n = 0; n < 8;
				 n += 2, r += 2 * dr, g += 2 * dg, bl += 2 * db) {
				unsigned d = dither[(y >> 1) & 1][(n >> 1) & 3];
				unsigned c = color565((r >> 6) + (d >> 1), (g >> 6) + (d >> 2),
									  (bl >> 6) + (d >> 1));
				*dst++ = c | (c << 16);
			}
			for (int ch = 0; ch < 3; ch++)
				left[ch] = end[ch];
		}
		if (y + 1 < view.height)
			memcpy(frame + (y + 1) * VIEW_W, frame + y * VIEW_W, VIEW_W * 2);
	}
}
static void floor_marks(void) {
	uint16_t tint = color565(73, 130, 159);
	for (int x = -450; x <= 550; x += 48)
		for (int y = -170; y <= 170; y += 34) {
			projected_t p = project3(&view, x, y, 0);
			add((int)p.x, (int)p.y, tint, 81);
			if (x % 96 == -66 || y == -170)
				add((int)p.x + 1, (int)p.y, tint, 35);
		}
	/* Broken datum marks remain visible through the volume close to the floor.
	 */
	for (int x = -420; x < 503; x += 39)
		wire(x, 140, 0, x + 11, 140, 0, tint, 53);
	for (int s = -1; s <= 1; s += 2) {
		for (int j = 0; j < 29; j++) {
			float q = (s > 0 ? .08f : .58f) + j * .0045f;
			float u = wave(q + .25f), v = wave(q), uu = wave(q + .2545f),
				  vv = wave(q + .0045f);
			wire(171 * u, 107 * v, 0, 171 * uu, 107 * vv, 0, tint,
				 j % 4 ? 72 : 117);
		}
	}
}
static void fan(float x, float y, float phase, float power) {
	const uint16_t rim = color565(78, 141, 172), ice = color565(112, 230, 241),
				   blade = color565(94, 164, 190);
	for (int rim_id = 0; rim_id < 3; rim_id++) {
		float r = rim_id == 0 ? 36 : (rim_id == 1 ? 30 : 36),
			  xx = rim_id == 2 ? x + 8 : x;
		for (int i = 0; i < 48; i++) {
			float a = i / 48.f, b = (i + 1) / 48.f;
			wire(xx, y + r * wave(a + .25f), 48 + r * wave(a), xx,
				 y + r * wave(b + .25f), 48 + r * wave(b),
				 rim_id == 1 ? ice : rim,
				 rim_id == 1 ? (int)(60 + power * 80)
							 : (rim_id == 0 ? 137 : 57));
		}
	}
	for (int i = 0; i < 6; i++) {
		float a = phase + i / 6.f;
		for (int h = 0; h < 3; h++) {
			float off = h * .011f;
			wire(x, y + 6 * wave(a + .25f), 48 + 6 * wave(a), x,
				 y + 25 * wave(a + .31f + off), 48 + 25 * wave(a + .06f + off),
				 blade, 104 + h * 13);
		}
	}
	projected_t p = project3(&view, x, y, 48);
	add((int)p.x, (int)p.y, ice, 211);
}
static inline void accumulate(uint16_t *dst, uint16_t increment) {
	uint16_t old = *dst;
	unsigned r = (old >> 11) + (increment >> 11),
			 g = ((old >> 5) & 63) + ((increment >> 5) & 63),
			 b = (old & 31) + (increment & 31);
	*dst = (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 |
					  (b > 31 ? 31 : b));
}
/* The positions arrive in quarter pixels. Bresenham's major axis and a
   fixed-point minor axis give each filament a soft edge without per-pixel
   floating-point work. */
static void filament(vertex2_t a, vertex2_t b, const uint16_t *palette,
					 int level) {
	if (level < 2)
		return;
	int dx = b.x - a.x, dy = b.y - a.y;
	bool flat = abs(dx) >= abs(dy);
	int major = flat ? dx : dy, minor = flat ? dy : dx, steps = abs(major) >> 2;
	if (steps < 1)
		return;
	int m = ((flat ? a.x : a.y) + 2) >> 2, sub = (flat ? a.y : a.x) * 64,
		step = minor * 64 / steps, inc = major >= 0 ? 1 : -1;
	for (int i = 0; i < steps; i++, m += inc, sub += step) {
		int v = sub >> 8, x = flat ? m : v, y = flat ? v : m;
		if ((unsigned)x >= VIEW_W - 1 ||
			(unsigned)y >= (unsigned)(view.height - 1))
			continue;
		uint16_t *p = frame + y * VIEW_W + x;
		int fraction = (level * (sub & 255)) >> 8;
		if (level > fraction)
			accumulate(p, palette[level - fraction]);
		if (fraction)
			accumulate(p + (flat ? VIEW_W : 1), palette[fraction]);
	}
}
static void specks(const wind_state_t *s, float power, float exhibit,
				   float reveal) {
	enum { PERIOD = (NODES - 1) * 256 };
	const int phase = (int)(s->phase * .19f * 1024);
	for (int j = 0; j < LANES; j++) {
		const lane_t l = field->lanes[j];
		bool smoke = j >= AIR_LANES;
		const vertex2_t *points = field->routes[j];
		uint8_t density[NODES];
		unsigned air = (unsigned)((.20f + .80f * power) * reveal * 255);
		for (int k = 0; k < NODES; k++) {
			if (smoke && k < 4) {
				density[k] = 0;
				continue;
			}
			density[k] =
				smoke ? (uint8_t)(fmaxf(s->smoke_cells[k], exhibit * .83f) *
								  reveal * 255)
					  : air;
			if (k && (j % 8 == 0 || (smoke && j % 7 == 2))) {
				int strength = density[k] * (smoke ? 7 : 5) >> 8;
				filament(points[k - 1], points[k], exposure[l.family][k >> 2],
						 strength);
			}
		}
		int count = smoke ? MAX_DOTS : 79;
		float adv = l.offset + s->travel * l.speed / 1010;
		int offset = (int)((adv - floorf(adv)) * PERIOD),
			visible = (int)(reveal * PERIOD);
		int lane_phase = (int)(l.offset * 1024) - phase;
		const spark_t *spark = seeds + j * MAX_DOTS;
		for (int i = 0; i < count; i++) {
			int t = spark[i].phase + offset;
			if (t >= PERIOD)
				t -= PERIOD;
			if (t > visible)
				continue;
			int k = t >> 8, u = t & 255;
			int strength =
				density[k] + ((density[k + 1] - density[k]) * u >> 8);
			if (strength < 4)
				continue;
			int dx = points[k + 1].x - points[k].x,
				dy = points[k + 1].y - points[k].y;
			int xx = points[k].x + (dx * u >> 8),
				yy = points[k].y + (dy * u >> 8);
			int x = (xx + 2) >> 2, y = (yy + 2) >> 2;
			if ((unsigned)(x - 2) > VIEW_W - 5 ||
				(unsigned)(y - 2) > (unsigned)(view.height - 5))
				continue;
			int pulse =
				213 +
				(int)(75 *
					  table[(unsigned)((t * 129 >> 10) + lane_phase) & 1023]);
			int alpha = (spark[i].brightness * strength * pulse) >> 16;
			int level = alpha >> 3;
			if (level > 31)
				level = 31;
			if (!level)
				continue;
			uint16_t *p = frame + y * VIEW_W + x;
			const uint16_t *palette = exposure[l.family][k >> 2];
			int ex = xx - x * 4, ey = yy - y * 4, ax = abs(ex), ay = abs(ey);
			int hx = ex < 0 ? -1 : 1, hy = ey < 0 ? -VIEW_W : VIEW_W;
			int lx = level * ax >> 2, ly = level * ay >> 2;
			int core = level - ((lx + ly) >> 1);
			accumulate(p, palette[core]);
			unsigned style = spark[i].style;
			if (lx && (ax >= ay || (style & 1)))
				accumulate(p + hx, palette[lx]);
			if (ly && (ay > ax || (style & 1)))
				accumulate(p + hy, palette[ly]);
			if ((style & 1) && level > 13) {
				accumulate(p, palette[level * 2 / 3]);
				uint16_t skirt = palette[level >> 2];
				accumulate(p - 1, skirt);
				accumulate(p + 1, skirt);
				accumulate(p - VIEW_W, skirt);
				accumulate(p + VIEW_W, skirt);
			}
			if ((style & 2) && power > .1f && level > 4) {
				int stride = abs(dx) > abs(dy) ? (dx >= 0 ? -1 : 1)
											   : (dy >= 0 ? -VIEW_W : VIEW_W);
				accumulate(p + stride, palette[level >> 1]);
				accumulate(p + stride * 2, palette[level >> 2]);
			}
			if ((style & 4) && level > 7) {
				accumulate(p, palette[31]);
				accumulate(p - 1, palette[9]);
				accumulate(p + 1, palette[9]);
				accumulate(p - VIEW_W, palette[9]);
				accumulate(p + VIEW_W, palette[9]);
			}
		}
	}
}
void wind_touch(wind_state_t *s, int x, int y) {
	s->touch_x = x;
	s->touch_y = y;
	s->touch_age = .001f;
}
void wind_advance(wind_state_t *s, float dt) {
	dt = bound(dt, 0, .18f);
	s->phase = fmodf(s->phase + dt, 3600);
	float delta = s->target - s->yaw;
	s->yaw += bound(delta, -dt * 19, dt * 19);
	s->spin +=
		bound((s->fan ? s->fan_level : 0) - s->spin, -.54f * dt, .67f * dt);
	s->fog += bound((s->smoke ? 1 : 0) - s->fog, -.64f * dt, 1.24f * dt);
	float visible = s->gallery ? fmaxf(s->spin, .82f) : s->spin;
	s->travel = fmodf(s->travel + dt * (3 + 142 * visible), 101000.f);
	s->rotor = fmodf(s->rotor + dt * visible * 1.61f, 1);
	s->camera += (s->camera_goal - s->camera) * fminf(1, dt * 7);
	s->tilt += (s->tilt_goal - s->tilt) * fminf(1, dt * 7);
	if (s->touch_age > 0) {
		s->touch_age += dt;
		if (s->touch_age >= .86f)
			s->touch_age = 0;
	}
	float advect = dt * (19 + 258 * s->spin) * (NODES - 1) / 1010;
	int steps = (int)ceilf(advect);
	if (steps < 1)
		steps = 1;
	for (int n = 0; n < steps; n++) {
		for (int k = NODES - 1; k > 0; k--)
			s->smoke_cells[k] =
				(s->smoke_cells[k] +
				 (s->smoke_cells[k - 1] - s->smoke_cells[k]) * advect / steps) *
				(1 - dt * .075f / steps);
		for (int k = 0; k < 5; k++)
			s->smoke_cells[k] = s->smoke ? s->fog : 0;
	}
}
static void draw(uint16_t *pixels, const wind_state_t *s, bool obs,
				 float reveal, bool startup) {
	if (!pixels || !prepare())
		return;
	frame = pixels;
	float gallery = s->gallery ? 1.f : 0.f;
	float az = .43f + s->camera * .015f, el = .43f + s->tilt * .018f;
	if (gallery && !startup) {
		az += .085f * wave(s->phase * .023f);
		el += .045f * wave(s->phase * .017f + .21f);
	}
	view = (camera_t){cosf(az),
					  sinf(az),
					  cosf(el),
					  sinf(el),
					  435,
					  obs ? 310 : 238,
					  obs ? 1.19f : 1.08f,
					  obs ? OBS_VIEW_H : HOME_VIEW_H};
	float power = fmaxf(s->spin, gallery * .82f);
	TIME_BEGIN();
	routes(s, power, gallery, reveal);
	TIME_END(0);
	atmosphere();
	TIME_END(1);
	floor_marks();
	fan(513, -65, s->rotor, power);
	fan(513, 65, -s->rotor + .12f, power);
	TIME_END(2);
	specks(s, power, gallery, reveal);
	TIME_END(3);
	wind_model_draw(frame, &view, s->yaw, s->phase,
					startup ? ease((reveal - .1f) / .77f) : 1);
	TIME_END(4);
	uint16_t nozzle = color565(255, 162, 92), metal = color565(104, 138, 156);
	for (int i = -1; i <= 1; i++) {
		float y = i * 3.7f;
		wire(-440, y, 33 + i * 3, -413, y, 33 + i * 3, metal, 123);
		wire(-413, y, 33 + i * 3, -402, y, 39 + i * 2, metal, 157);
		projected_t p = project3(&view, -402, y, 39 + i * 2);
		add((int)p.x, (int)p.y, nozzle,
			(int)(73 + 150 * fmaxf(s->fog, gallery * .66f)));
	}
}
void wind_render(uint16_t *pixels, const wind_state_t *s, bool obs) {
	draw(pixels, s, obs, 1, false);
}
void wind_boot_frame(uint16_t *pixels, float progress, float seconds) {
	wind_state_t boot = {.spin = .8f,
						 .phase = seconds,
						 .travel = seconds * 130,
						 .rotor = seconds * .9f,
						 .gallery = true,
						 .yaw = -5 + progress * 5};
	draw(pixels, &boot, false, bound(progress, 0, 1), true);
}
