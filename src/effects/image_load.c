#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 16384
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"

#include "image_load.h"

#define MAX_FILE_BYTES (256L * 1024 * 1024)
#define MAX_PIXELS (100L * 1000 * 1000)

static void
fail(char *err, size_t errlen, const char *fmt, const char *a)
{
	if (err && errlen)
		snprintf(err, errlen, fmt, a ? a : "");
}

/* Box-filter downscale of premultiplied ARGB, source w*h -> nw*nh */
static uint32_t *
downscale(const uint32_t *src, int w, int h, int nw, int nh)
{
	uint32_t *dst = malloc((size_t)nw * nh * sizeof(uint32_t));
	int x, y;

	if (!dst)
		return NULL;
	for (y = 0; y < nh; y++) {
		int y0 = (int)((long long)y * h / nh), y1 = (int)((long long)(y + 1) * h / nh);

		if (y1 <= y0)
			y1 = y0 + 1;
		for (x = 0; x < nw; x++) {
			int x0 = (int)((long long)x * w / nw), x1 = (int)((long long)(x + 1) * w / nw);
			unsigned long long a = 0, r = 0, g = 0, b = 0, n = 0;
			int yy, xx;

			if (x1 <= x0)
				x1 = x0 + 1;
			for (yy = y0; yy < y1 && yy < h; yy++) {
				for (xx = x0; xx < x1 && xx < w; xx++) {
					uint32_t p = src[(size_t)yy * w + xx];

					a += p >> 24;
					r += (p >> 16) & 0xff;
					g += (p >> 8) & 0xff;
					b += p & 0xff;
					n++;
				}
			}
			if (!n)
				n = 1;
			dst[(size_t)y * nw + x] = (uint32_t)(((a / n) << 24) | ((r / n) << 16) |
				((g / n) << 8) | (b / n));
		}
	}
	return dst;
}

/* stb_image fills in what is missing of a cut-off JPEG with grey */
static bool
jpeg_complete(const char *path, off_t size)
{
	unsigned char head[2], tail[65536];
	size_t want, got, i;
	FILE *f = fopen(path, "rb");
	bool ok = true;

	if (!f)
		return true;
	if (fread(head, 1, 2, f) == 2 && head[0] == 0xff && head[1] == 0xd8) {
		want = size > (off_t)sizeof(tail) ? sizeof(tail) : (size_t)size;
		ok = false;
		if (fseek(f, -(long)want, SEEK_END) == 0 && (got = fread(tail, 1, want, f)) >= 2) {
			for (i = got - 1; i > 0; i--)
				if (tail[i - 1] == 0xff && tail[i] == 0xd9) {
					ok = true;
					break;
				}
		}
	}
	fclose(f);
	return ok;
}

bool
image_load(const char *path, int max_side, LoadedImage *out, char *err, size_t errlen)
{
	struct stat st;
	int w = 0, h = 0, comp = 0, i;
	unsigned char *data;
	uint32_t *px;
	size_t n;

	if (!path || !*path) {
		fail(err, errlen, "no image path given%s", NULL);
		return false;
	}
	if (stat(path, &st) != 0) {
		fail(err, errlen, "cannot open '%s'", path);
		return false;
	}
	if (!S_ISREG(st.st_mode)) {
		fail(err, errlen, "'%s' is not a regular file", path);
		return false;
	}
	if (st.st_size <= 0 || st.st_size > MAX_FILE_BYTES) {
		fail(err, errlen, "'%s' is empty or too large", path);
		return false;
	}
	/* the header is checked first */
	if (!stbi_info(path, &w, &h, &comp) || w <= 0 || h <= 0 || (long)w * h > MAX_PIXELS) {
		fail(err, errlen, "'%s' is not a valid image (JPEG, PNG, BMP, GIF)", path);
		return false;
	}
	if (!jpeg_complete(path, st.st_size)) {
		fail(err, errlen, "'%s' is damaged (the JPEG data is cut off)", path);
		return false;
	}
	if (!(data = stbi_load(path, &w, &h, &comp, 4)) || w <= 0 || h <= 0) {
		if (data)
			stbi_image_free(data);
		fail(err, errlen, "'%s' is damaged and cannot be decoded", path);
		return false;
	}
	n = (size_t)w * (size_t)h;
	px = malloc(n * sizeof(uint32_t));
	if (!px) {
		stbi_image_free(data);
		fail(err, errlen, "out of memory loading '%s'", path);
		return false;
	}
	for (i = 0; (size_t)i < n; i++) {         /* RGBA straight -> ARGB premultiplied */
		unsigned a = data[4 * i + 3];
		unsigned r = (data[4 * i] * a + 127) / 255;
		unsigned g = (data[4 * i + 1] * a + 127) / 255;
		unsigned b = (data[4 * i + 2] * a + 127) / 255;

		px[i] = (a << 24) | (r << 16) | (g << 8) | b;
	}
	stbi_image_free(data);
	if (max_side >= 16 && (w > max_side || h > max_side)) {
		double f = (double)max_side / (w > h ? w : h);
		int nw = (int)lround(w * f), nh = (int)lround(h * f);
		uint32_t *small;

		if (nw < 1) nw = 1;
		if (nh < 1) nh = 1;
		small = downscale(px, w, h, nw, nh);
		free(px);
		if (!small) {
			fail(err, errlen, "out of memory loading '%s'", path);
			return false;
		}
		px = small;
		w = nw;
		h = nh;
	}
	out->px = px;
	out->w = w;
	out->h = h;
	return true;
}
