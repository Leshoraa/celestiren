#ifndef PROGRESSIVE_EFFECTS_IMAGE_LOAD_H
#define PROGRESSIVE_EFFECTS_IMAGE_LOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	uint32_t *px;     /* premultiplied ARGB8888, w * h pixels */
	int w, h;
} LoadedImage;

/* Decodes a JPEG, PNG, BMP or GIF file */
bool image_load(const char *path, int max_side, LoadedImage *out, char *err, size_t errlen);

#endif
