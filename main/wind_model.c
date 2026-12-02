#include "wind_graphics.h"
#include <limits.h>
#include <string.h>

typedef struct {
	int16_t x, y, z;
	int8_t nx, ny, nz;
	uint8_t mat;
} model_vertex_t;
typedef struct {
	int16_t x, y, z;
	uint8_t mat, shine;
} surface_sample_t;
typedef struct {
	float x, y, z, r, side;
} wheel_anchor_t;
#include "assets/concept_mesh.inc"
typedef struct {
	int16_t x, y, z, light;
} screen_vertex_t;
enum {
	TILE_W = 416,
	TILE_H = 304,
	ORIGIN_X = 208,
	ORIGIN_Y = 169,
	MATERIALS = 8
};
static screen_vertex_t *vertices;
static uint16_t *tile;
static int16_t *depth_buffer;
static uint16_t paint[MATERIALS][64];
enum { MAX_SPANS = 16 };
typedef struct {
	int16_t left, right;
} span_t;
static span_t spans[TILE_H][MAX_SPANS];
static uint8_t span_count[TILE_H];
static int last_yaw = INT_MIN, last_azimuth, last_elevation, last_zoom;

static bool prepare(void) {
	if (tile && depth_buffer && vertices)
		return true;
	if (!tile)
		tile = art_alloc(TILE_W * TILE_H * sizeof(*tile));
	if (!depth_buffer)
		depth_buffer = art_alloc(TILE_W * TILE_H * sizeof(*depth_buffer));
	if (!vertices)
		vertices = art_alloc(sizeof(model_vertices) /
							 sizeof(model_vertices[0]) * sizeof(*vertices));
	if (!tile || !depth_buffer || !vertices)
		return false;
	/* Each material has a cold shadow, a body colour and a studio-strip
	 * reflection. */
	static const uint8_t stops[MATERIALS][3][3] = {
		{{15, 26, 52}, {133, 163, 185}, {248, 246, 226}},
		{{4, 12, 30}, {29, 68, 100}, {153, 211, 225}},
		{{6, 13, 24}, {40, 58, 76}, {137, 165, 183}},
		{{12, 24, 41}, {105, 144, 166}, {240, 250, 245}},
		{{5, 9, 17}, {23, 34, 49}, {66, 84, 103}},
		{{91, 149, 169}, {201, 246, 247}, {255, 253, 230}},
		{{110, 40, 33}, {245, 105, 74}, {255, 202, 136}},
		{{12, 23, 43}, {76, 112, 142}, {204, 224, 219}}};
	for (int m = 0; m < MATERIALS; m++)
		for (int k = 0; k < 64; k++) {
			int part = k >= 33, t = part ? (k - 33) * 255 / 30 : k * 255 / 33;
			unsigned ch[3];
			for (int j = 0; j < 3; j++)
				ch[j] = (stops[m][part][j] * (255 - t) +
						 stops[m][part + 1][j] * t + 127) /
						255;
			paint[m][k] = color565(ch[0], ch[1], ch[2]);
		}
	return true;
}
static void triangle(screen_vertex_t a, screen_vertex_t b, screen_vertex_t c,
					 int material) {
	int area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
	if (area <= 0)
		return;
	int low = a.y, high = a.y;
	if (b.y < low)
		low = b.y;
	if (c.y < low)
		low = c.y;
	if (b.y > high)
		high = b.y;
	if (c.y > high)
		high = c.y;
	if (low < 0)
		low = 0;
	if (high > TILE_H)
		high = TILE_H;
	if (low >= high)
		return;
	float inv = 1.0f / area;
	float zx = ((b.z - a.z) * (c.y - a.y) - (c.z - a.z) * (b.y - a.y)) * inv;
	float zy = ((b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z)) * inv;
	float lx = ((b.light - a.light) * (c.y - a.y) -
				(c.light - a.light) * (b.y - a.y)) *
			   inv;
	float ly = ((b.x - a.x) * (c.light - a.light) -
				(c.x - a.x) * (b.light - a.light)) *
			   inv;
	int dz = (int)(zx * 64), dl = (int)(lx * 256);
	screen_vertex_t pts[3] = {a, b, c};
	float slopes[3];
	for (int i = 0, j = 2; i < 3; j = i++)
		slopes[i] = pts[i].y == pts[j].y
						? 0
						: (pts[i].x - pts[j].x) / (float)(pts[i].y - pts[j].y);
	for (int y = low; y < high; y++) {
		float from = TILE_W, to = -1;
		for (int i = 0, j = 2; i < 3; j = i++) {
			screen_vertex_t p = pts[j], q = pts[i];
			if ((p.y > y) == (q.y > y))
				continue;
			float x = p.x + (y + .5f - p.y) * slopes[i];
			if (x < from)
				from = x;
			if (x > to)
				to = x;
		}
		int left = (int)ceilf(from - .5f), right = (int)ceilf(to - .5f);
		if (left < 0)
			left = 0;
		if (right > TILE_W)
			right = TILE_W;
		int z =
			(int)((a.z + (left + .5f - a.x) * zx + (y + .5f - a.y) * zy) * 64);
		int l =
			(int)((a.light + (left + .5f - a.x) * lx + (y + .5f - a.y) * ly) *
				  256);
		int idx = y * TILE_W + left;
		for (int x = left; x < right; x++, idx++, z += dz, l += dl) {
			int depth = z >> 6;
			if (depth > depth_buffer[idx]) {
				depth_buffer[idx] = depth;
				int light = l >> 8;
				if (light < 0)
					light = 0;
				if (light > 63)
					light = 63;
				tile[idx] = paint[material][light];
			}
		}
	}
}
static projected_t model_point(const camera_t *cam, float cs, float sn, float x,
							   float y, float z) {
	return project3(cam, cs * x - sn * y, sn * x + cs * y, z);
}
static void etch(projected_t a, projected_t b, uint16_t col) {
	float dx = b.x - a.x, dy = b.y - a.y;
	int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));
	if (n < 1)
		n = 1;
	for (int i = 0; i <= n; i++) {
		float t = i / (float)n;
		int x = (int)lroundf(a.x + t * dx), y = (int)lroundf(a.y + t * dy);
		if ((unsigned)x >= TILE_W || (unsigned)y >= TILE_H)
			continue;
		int at = y * TILE_W + x,
			z = (int)((320 + a.depth + t * (b.depth - a.depth)) * 46);
		if (z + 130 >= depth_buffer[at])
			tile[at] = col;
	}
}
static void finish_surface(const camera_t *cam, float cs, float sn) {
	for (int y = 1; y < TILE_H - 1; y++)
		for (int x = 1; x < TILE_W - 1; x++) {
			int at = y * TILE_W + x, z = depth_buffer[at];
			if (!z)
				continue;
			uint16_t c = tile[at];
			unsigned r = (c >> 11) * 8, g = ((c >> 5) & 63) * 4,
					 b = (c & 31) * 8;
			float d = z / 46.f - 320,
				  vertical = (y - ORIGIN_Y) / (cam->zoom * (1 + .00024f * d));
			float height = d * cam->se - vertical * cam->ce;
			float bands = height * (1 / 6.35f);
			float iso = bands - floorf(bands);
			bool rim =
				depth_buffer[at - 1] == 0 || depth_buffer[at - TILE_W] == 0;
			bool seam = depth_buffer[at - 1] + 300 < z ||
						depth_buffer[at - TILE_W] + 360 < z;
			unsigned shine =
				rim ? 119 : (seam ? 58 : (iso < .085f && height > 12 ? 24 : 0));
			tile[at] =
				color565((unsigned)bound(r * .39f + shine * .62f, 0, 255),
						 (unsigned)bound(g * .49f + shine * .90f, 0, 255),
						 (unsigned)bound(b * .61f + shine, 0, 255));
		}
	for (unsigned i = 0;
		 i < sizeof(surface_samples) / sizeof(surface_samples[0]); i++) {
		const surface_sample_t *s = &surface_samples[i];
		projected_t p =
			model_point(cam, cs, sn, s->x / 16.f, s->y / 16.f, s->z / 16.f);
		int x = (int)lroundf(p.x), y = (int)lroundf(p.y);
		if ((unsigned)x >= TILE_W || (unsigned)y >= TILE_H)
			continue;
		int k = y * TILE_W + x, d = (int)((p.depth + 320) * 46);
		if (!depth_buffer[k] || abs(depth_buffer[k] - d) > 99)
			continue;
		uint16_t c = tile[k];
		unsigned l = 15 + (s->shine * s->shine >> 10);
		if (s->mat == 5 || s->mat == 3)
			l += 24;
		tile[k] =
			color565((unsigned)bound((c >> 11) * 8 + l * .56f, 0, 255),
					 (unsigned)bound(((c >> 5) & 63) * 4 + l * .88f, 0, 255),
					 (unsigned)bound((c & 31) * 8 + l, 0, 255));
	}
	for (unsigned j = 0; j < sizeof(wheels) / sizeof(wheels[0]); j++) {
		wheel_anchor_t w = wheels[j];
		if (w.side < 0)
			continue;
		float y = w.y + w.side * .5f;
		for (int ring = 0; ring < 3; ring++) {
			float radius = w.r * (ring == 0 ? .97f : (ring == 1 ? .72f : .19f));
			for (int i = 0; i < 44; i++) {
				float a = i * .14279967f, b = a + .14279967f;
				projected_t p = model_point(cam, cs, sn, w.x + radius * cosf(a),
											y, w.z + radius * sinf(a));
				projected_t q = model_point(cam, cs, sn, w.x + radius * cosf(b),
											y, w.z + radius * sinf(b));
				etch(p, q,
					 ring == 1 ? color565(106, 170, 196)
							   : color565(60, 99, 124));
			}
		}
		for (int i = 0; i < 9; i++) {
			float a = i * .6981317f;
			projected_t hub =
				model_point(cam, cs, sn, w.x + .19f * w.r * cosf(a), y,
							w.z + .19f * w.r * sinf(a));
			for (int side = 0; side < 2; side++) {
				float b = a + .13f + side * .13f;
				projected_t rim =
					model_point(cam, cs, sn, w.x + .69f * w.r * cosf(b), y,
								w.z + .69f * w.r * sinf(b));
				etch(hub, rim,
					 side ? color565(51, 96, 122) : color565(149, 194, 206));
			}
		}
	}
}
static void rasterize(const camera_t *cam, float yaw) {
	memset(tile, 0, TILE_H * TILE_W * sizeof(*tile));
	memset(depth_buffer, 0, TILE_H * TILE_W * sizeof(*depth_buffer));
	float a = yaw * .0174532925f, cy = cosf(a), sy = sinf(a);
	camera_t local = *cam;
	local.ox = ORIGIN_X;
	local.oy = ORIGIN_Y;
	for (unsigned i = 0; i < sizeof(model_vertices) / sizeof(model_vertices[0]);
		 i++) {
		const model_vertex_t *v = &model_vertices[i];
		float x = v->x * (1 / 16.f), y = v->y * (1 / 16.f),
			  z = v->z * (1 / 16.f);
		projected_t p = project3(&local, cy * x - sy * y, sy * x + cy * y, z);
		float nx = (v->nx * cy - v->ny * sy) * (1 / 127.f),
			  ny = (v->nx * sy + v->ny * cy) * (1 / 127.f),
			  nz = v->nz * (1 / 127.f);
		float facing = bound(
			(-cam->sa * nx + cam->ca * ny) * cam->ce + nz * cam->se, 0, 1);
		float diffuse = bound(-.38f * nx + .29f * ny + .84f * nz, 0, 1);
		float reflected = 2 * facing * nz - cam->se;
		float stripe = 1 - bound(fabsf(reflected - .39f) * 4, 0, 1);
		float edge = 1 - facing;
		float energy =
			.13f + .59f * diffuse + .24f * stripe * stripe + .18f * edge * edge;
		if (v->mat == 1)
			energy = .04f + .29f * diffuse + .51f * stripe * stripe +
					 .34f * edge * edge;
		if (v->mat == 5 || v->mat == 6)
			energy = .58f + .39f * diffuse;
		vertices[i] =
			(screen_vertex_t){(int16_t)lroundf(p.x), (int16_t)lroundf(p.y),
							  (int16_t)((p.depth + 320) * 46),
							  (int16_t)(bound(energy, 0, 1) * 63)};
	}
	for (unsigned i = 0; i < sizeof(model_faces) / sizeof(model_faces[0]);
		 i++) {
		const uint16_t *f = model_faces[i];
		triangle(vertices[f[0]], vertices[f[1]], vertices[f[2]],
				 model_vertices[f[0]].mat);
	}
	finish_surface(&local, cy, sy);
	for (int y = 0; y < TILE_H; y++) {
		int n = 0, x = 0;
		while (x < TILE_W) {
			while (x < TILE_W && !tile[y * TILE_W + x])
				x++;
			if (x == TILE_W)
				break;
			int left = x;
			while (x < TILE_W && tile[y * TILE_W + x])
				x++;
			if (n >= MAX_SPANS) {
				n = 255;
				break;
			}
			spans[y][n++] = (span_t){left, x};
		}
		span_count[y] = n;
	}
}
/* Lift the underlying material through the scan so the window, paint and wheels
   remain distinguishable as the light travels across them. */
static uint16_t scan_light(uint16_t material, int position) {
	unsigned intensity = 10 - abs(2 * position - 10);
	unsigned r = (material >> 11) + (intensity >> 1);
	unsigned g = ((material >> 5) & 63) + intensity;
	unsigned b = (material & 31) + (intensity * 7 >> 3);
	return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 |
					  (b > 31 ? 31 : b));
}
void wind_model_draw(uint16_t *destination, const camera_t *cam, float yaw,
					 float phase, float reveal) {
	if (!prepare())
		return;
	int yq = (int)lroundf(yaw * 1.5f), aq = (int)lroundf(cam->sa * 96),
		eq = (int)lroundf(cam->se * 96);
	int zoom = (int)lroundf(cam->zoom * 100);
	if (yq != last_yaw || aq != last_azimuth || eq != last_elevation ||
		zoom != last_zoom) {
		rasterize(cam, yaw);
		last_yaw = yq;
		last_azimuth = aq;
		last_elevation = eq;
		last_zoom = zoom;
	}
	int px = (int)cam->ox - ORIGIN_X, py = (int)cam->oy - ORIGIN_Y;
	int scan = (int)(fmodf(phase * .14f, 1.f) * 610) - 115;
	for (int y = 0; y < TILE_H; y++) {
		int dy = py + y;
		if ((unsigned)dy >= (unsigned)cam->height)
			continue;
		uint16_t *dst = destination + dy * VIEW_W;
		if (reveal >= 1 && span_count[y] != 255 && px >= 0 &&
			px + TILE_W <= VIEW_W) {
			for (int n = 0; n < span_count[y]; n++) {
				span_t s = spans[y][n];
				memcpy(dst + px + s.left, tile + y * TILE_W + s.left,
					   (s.right - s.left) * sizeof(uint16_t));
				int left = scan - y / 5;
				int from = left > s.left ? left : s.left,
					to = left + 11 < s.right ? left + 11 : s.right;
				for (int x = from; x < to; x++)
					dst[px + x] = scan_light(dst[px + x], x - left);
			}
			continue;
		}
		for (int x = 0; x < TILE_W; x++) {
			uint16_t col = tile[y * TILE_W + x];
			int dx = x + px;
			if (!col || (unsigned)dx >= VIEW_W)
				continue;
			unsigned noise =
				(unsigned)(x * 7381 + y * 19391) ^ (unsigned)(x * y * 97);
			if (reveal < 1 && (x - 50) / 315.f > reveal + (noise & 31) * .0032f)
				continue;
			int travel = x + y / 5 - scan;
			if (travel >= 0 && travel < 11)
				col = scan_light(col, travel);
			dst[dx] = col;
		}
	}
}
