// SPDX-License-Identifier: GPL-2.0
#ifndef CMF_NV21_ROTATE_H
#define CMF_NV21_ROTATE_H

#include <stddef.h>
#include <stdint.h>

/* Rotate a strided NV21 image 90 degrees clockwise into tightly packed NV21.
 * Source width and height must be even. Tiles keep both planes cache-local. */
static inline void rotate_nv21_cw(const uint8_t *src, uint8_t *dst,
				  size_t width, size_t height,
				  size_t src_stride, size_t dst_stride)
{
	const size_t tile = 32;
	const uint8_t *src_uv = src + src_stride * height;
	uint8_t *dst_uv = dst + dst_stride * width;

	for (size_t y0 = 0; y0 < height; y0 += tile)
		for (size_t x0 = 0; x0 < width; x0 += tile)
			for (size_t x = x0; x < width && x < x0 + tile; x++)
				for (size_t y = y0; y < height && y < y0 + tile; y++)
					dst[x * dst_stride + height - 1 - y] =
						src[y * src_stride + x];

	for (size_t y0 = 0; y0 < height / 2; y0 += tile)
		for (size_t x0 = 0; x0 < width / 2; x0 += tile)
			for (size_t x = x0; x < width / 2 && x < x0 + tile; x++)
				for (size_t y = y0; y < height / 2 && y < y0 + tile; y++) {
					const uint8_t *pair = src_uv + y * src_stride + x * 2;
					uint8_t *out = dst_uv + x * dst_stride +
						(height / 2 - 1 - y) * 2;
					out[0] = pair[0];
					out[1] = pair[1];
				}
}

/* Rotate 90 degrees counterclockwise, preserving NV21 VU chroma pairs. */
static inline void rotate_nv21_ccw(const uint8_t *src, uint8_t *dst,
				   size_t width, size_t height,
				   size_t src_stride, size_t dst_stride)
{
	const size_t tile = 32;
	const uint8_t *src_uv = src + src_stride * height;
	uint8_t *dst_uv = dst + dst_stride * width;

	for (size_t y0 = 0; y0 < height; y0 += tile)
		for (size_t x0 = 0; x0 < width; x0 += tile)
			for (size_t x = x0; x < width && x < x0 + tile; x++)
				for (size_t y = y0; y < height && y < y0 + tile; y++)
					dst[(width - 1 - x) * dst_stride + y] =
						src[y * src_stride + x];

	for (size_t y0 = 0; y0 < height / 2; y0 += tile)
		for (size_t x0 = 0; x0 < width / 2; x0 += tile)
			for (size_t x = x0; x < width / 2 && x < x0 + tile; x++)
				for (size_t y = y0; y < height / 2 && y < y0 + tile; y++) {
					const uint8_t *pair = src_uv + y * src_stride + x * 2;
					uint8_t *out = dst_uv +
						(width / 2 - 1 - x) * dst_stride + y * 2;
					out[0] = pair[0];
					out[1] = pair[1];
				}
}

#endif
