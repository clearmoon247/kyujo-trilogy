/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * canvas.c - drawing on the launcher's picture: rectangles, rounded panels, gradients and scaled images.
 * The style of the blending follows Kyujo's menus (host_gameui.c): straight alpha, rounded to the nearest value.
 */
#include <stdlib.h>
#include <string.h>

#include "trilogy.h"

static inline void put(uint8_t *p, uint32_t rgb, int a)
{
    int inv = 255 - a;
    p[0] = (uint8_t)((p[0] * inv + (int)(rgb >> 16 & 255) * a + 127) / 255);
    p[1] = (uint8_t)((p[1] * inv + (int)(rgb >> 8 & 255) * a + 127) / 255);
    p[2] = (uint8_t)((p[2] * inv + (int)(rgb & 255) * a + 127) / 255);
}

void cv_blend(Canvas *cv, int x, int y, uint32_t rgb, int alpha)
{
    if (x < 0 || y < 0 || x >= cv->w || y >= cv->h || alpha <= 0) return;
    if (alpha > 255) alpha = 255;
    put(cv->rgb + ((size_t)y * cv->w + x) * 3, rgb, alpha);
}

void cv_fill(Canvas *cv, int x, int y, int w, int h, uint32_t rgb, int alpha)
{
    int i, j, x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > cv->w ? cv->w : x + w, y1 = y + h > cv->h ? cv->h : y + h;
    if (alpha <= 0) return;
    if (alpha > 255) alpha = 255;
    for (j = y0; j < y1; j++) {
        uint8_t *p = cv->rgb + ((size_t)j * cv->w + x0) * 3;
        for (i = x0; i < x1; i++, p += 3) put(p, rgb, alpha);
    }
}

/* Coverage of a pixel at the rounded corner: 0..255, with one pixel of soft edge. */
static int corner_cover(int x, int y, int w, int h, int r)
{
    int cx, cy, dx, dy, d2, rr;
    if (r <= 0) return 255;
    if (x < r) cx = r; else if (x >= w - r) cx = w - r - 1; else return 255;
    if (y < r) cy = r; else if (y >= h - r) cy = h - r - 1; else return 255;
    dx = x - cx; dy = y - cy; d2 = dx * dx + dy * dy; rr = r * r;
    if (d2 <= (r - 1) * (r - 1)) return 255;
    if (d2 >= rr) return 0;
    return 255 * (rr - d2) / (rr - (r - 1) * (r - 1));
}

static uint32_t mix(uint32_t a, uint32_t b, int t /* 0..255 */)
{
    int r = (int)(a >> 16 & 255) + (((int)(b >> 16 & 255) - (int)(a >> 16 & 255)) * t) / 255;
    int g = (int)(a >> 8 & 255) + (((int)(b >> 8 & 255) - (int)(a >> 8 & 255)) * t) / 255;
    int bl = (int)(a & 255) + (((int)(b & 255) - (int)(a & 255)) * t) / 255;
    return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)bl;
}

void cv_vgrad(Canvas *cv, int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom, int alpha)
{
    int i, j;
    for (j = 0; j < h; j++) {
        uint32_t c = mix(top, bottom, h > 1 ? j * 255 / (h - 1) : 0);
        for (i = 0; i < w; i++) {
            int cov = corner_cover(i, j, w, h, r);
            if (cov) cv_blend(cv, x + i, y + j, c, alpha * cov / 255);
        }
    }
}

void cv_round(Canvas *cv, int x, int y, int w, int h, int r, uint32_t rgb, int alpha)
{
    cv_vgrad(cv, x, y, w, h, r, rgb, rgb, alpha);
}

void cv_frame(Canvas *cv, int x, int y, int w, int h, int t, uint32_t rgb, int alpha)
{
    cv_fill(cv, x, y, w, t, rgb, alpha);
    cv_fill(cv, x, y + h - t, w, t, rgb, alpha);
    cv_fill(cv, x, y + t, t, h - 2 * t, rgb, alpha);
    cv_fill(cv, x + w - t, y + t, t, h - 2 * t, rgb, alpha);
}

void cv_image(Canvas *cv, const Image *im, int x, int y, int w, int h, int alpha)
{
    int i, j;
    if (!im || !im->rgba || w <= 0 || h <= 0) return;
    for (j = 0; j < h; j++) {
        int py = y + j;
        /* source position of the pixel's centre, 16.16 fixed point */
        long sy = (long)(((2 * j + 1) * (long long)im->h * 65536) / (2 * h)) - 32768;
        int y0, y1, fy;
        if (py < 0 || py >= cv->h) continue;
        if (sy < 0) sy = 0;
        y0 = (int)(sy >> 16); fy = (int)(sy & 0xFFFF) >> 8; y1 = y0 + 1 < im->h ? y0 + 1 : y0;
        for (i = 0; i < w; i++) {
            int px = x + i, x0, x1, fx, c, a;
            long sx = (long)(((2 * i + 1) * (long long)im->w * 65536) / (2 * w)) - 32768;
            const uint8_t *p00, *p01, *p10, *p11;
            int out[4];
            if (px < 0 || px >= cv->w) continue;
            if (sx < 0) sx = 0;
            x0 = (int)(sx >> 16); fx = (int)(sx & 0xFFFF) >> 8; x1 = x0 + 1 < im->w ? x0 + 1 : x0;
            p00 = im->rgba + ((size_t)y0 * im->w + x0) * 4; p01 = im->rgba + ((size_t)y0 * im->w + x1) * 4;
            p10 = im->rgba + ((size_t)y1 * im->w + x0) * 4; p11 = im->rgba + ((size_t)y1 * im->w + x1) * 4;
            /* premultiplied interpolation, so transparent texels do not bleed their colour into the edge */
            for (c = 0; c < 4; c++) {
                int m00 = c < 3 ? p00[c] * p00[3] / 255 : p00[3], m01 = c < 3 ? p01[c] * p01[3] / 255 : p01[3];
                int m10 = c < 3 ? p10[c] * p10[3] / 255 : p10[3], m11 = c < 3 ? p11[c] * p11[3] / 255 : p11[3];
                int top = m00 + ((m01 - m00) * fx) / 256, bot = m10 + ((m11 - m10) * fx) / 256;
                out[c] = top + ((bot - top) * fy) / 256;
            }
            a = out[3] * alpha / 255;
            if (a <= 0) continue;
            {
                uint8_t *d = cv->rgb + ((size_t)py * cv->w + px) * 3;
                int inv = 255 - a, k;
                for (k = 0; k < 3; k++) {
                    int src = out[3] ? out[k] * 255 / out[3] : 0;
                    d[k] = (uint8_t)((d[k] * inv + src * a + 127) / 255);
                }
            }
        }
    }
}

void cv_triangle_right(Canvas *cv, int x, int y, int size, uint32_t rgb)
{
    /* `size` pixels high, size/2 wide, pointing right (the shape of the games' menu cursor) */
    int i, j;
    for (i = 0; i <= size / 2; i++)
        for (j = i; j < size - i; j++) cv_blend(cv, x + i, y + j, rgb, 255);
}
