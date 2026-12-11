/**
 * lv_casio_screen.c - native 96x32 dot-matrix LCD for LVGL.
 * See lv_casio_screen.h and docs/PIXEL-MAP.md.
 */
#include "lv_casio_screen.h"

#if defined(LVGL_VERSION_MAJOR) && LVGL_VERSION_MAJOR >= 8
#include "lvgl.h"
#define HAVE_LVGL 1
#else
#define HAVE_LVGL 0
#endif

/* bit + byte offset from 0xF800, straight from the hardware map.
 * byte = row * 16 (ROW_SIZE) + byte_in_row, and only 12 bytes per row are live. */
const casio_ind_pos_t casio_ind_pos[CASIO_IND_COUNT] = {
    [CASIO_IND_S]     = { 0x10, 0 * 16 + 0 },
    [CASIO_IND_A]     = { 0x04, 0 * 16 + 0 },
    [CASIO_IND_M]     = { 0x10, 1 * 16 + 0 },
    [CASIO_IND_STO]   = { 0x02, 1 * 16 + 0 },
    [CASIO_IND_RCL]   = { 0x40, 2 * 16 + 0 },
    [CASIO_IND_STAT]  = { 0x40, 3 * 16 + 0 },
    [CASIO_IND_CMPLX] = { 0x80, 4 * 16 + 0 },
    [CASIO_IND_MAT]   = { 0x40, 5 * 16 + 0 },
    [CASIO_IND_VCT]   = { 0x01, 5 * 16 + 0 },
    [CASIO_IND_D]     = { 0x20, 7 * 16 + 0 },
    [CASIO_IND_R]     = { 0x02, 7 * 16 + 0 },
    [CASIO_IND_G]     = { 0x10, 8 * 16 + 0 },
    [CASIO_IND_FIX]   = { 0x01, 8 * 16 + 0 },
    [CASIO_IND_SCI]   = { 0x20, 9 * 16 + 0 },
    [CASIO_IND_MATH]  = { 0x40, 10 * 16 + 0 },
    [CASIO_IND_DOWN]  = { 0x08, 10 * 16 + 0 },
    [CASIO_IND_UP]    = { 0x80, 11 * 16 + 0 },
    [CASIO_IND_DISP]  = { 0x10, 11 * 16 + 0 },
};

/* ---------------- framebuffer ---------------- */

void casio_fb_clear(casio_fb_t *fb)
{
    for (int i = 0; i < (int)sizeof(fb->bits); i++)
        fb->bits[i] = 0;
}

void casio_fb_set(casio_fb_t *fb, int x, int y)
{
    if (x < 0 || x >= CASIO_COLS || y < 0 || y >= CASIO_ROWS)
        return;
    fb->bits[(y * CASIO_COLS + x) >> 3] |= (uint8_t)(0x80u >> (x & 7));
}

void casio_fb_clear_dot(casio_fb_t *fb, int x, int y)
{
    if (x < 0 || x >= CASIO_COLS || y < 0 || y >= CASIO_ROWS)
        return;
    fb->bits[(y * CASIO_COLS + x) >> 3] &= (uint8_t)~(0x80u >> (x & 7));
}

bool casio_fb_get(const casio_fb_t *fb, int x, int y)
{
    if (x < 0 || x >= CASIO_COLS || y < 0 || y >= CASIO_ROWS)
        return false;
    return (fb->bits[(y * CASIO_COLS + x) >> 3] >> (7 - (x & 7))) & 1;
}

/* ---------------- glyphs ---------------- */

int casio_fb_glyph(casio_fb_t *fb, int x, int y, const uint8_t *glyph,
                   uint8_t w, uint8_t h, uint8_t stride)
{
    if (!glyph)
        return w;
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) {
            if ((glyph[r * stride + (c >> 3)] >> (7 - (c & 7))) & 1)
                casio_fb_set(fb, x + c, y + r);
        }
    }
    return w;
}

int casio_fb_text(casio_fb_t *fb, int x, int y, const char *s,
                  const uint8_t *font_bits, uint8_t w, uint8_t h,
                  uint8_t stride, uint8_t first)
{
    if (!s)
        return x;
    for (; *s; s++) {
        int idx = (unsigned char)*s - first;
        if (idx >= 0 && font_bits)
            casio_fb_glyph(fb, x, y, font_bits + (size_t)idx * h * stride,
                           w, h, stride);
        x += w;
    }
    return x;
}

/* ---------------- annunciators ---------------- */

void casio_fb_indicator(casio_fb_t *fb, casio_indicator_t ind, bool on)
{
    if (ind < 0 || ind >= CASIO_IND_COUNT)
        return;
    const casio_ind_pos_t *p = &casio_ind_pos[ind];
    int row = p->byte / 16;
    int col_byte = p->byte % 16;
    /* bit 0x80 is the leftmost of the 8 dots in that byte */
    int bit_index = 0;
    uint8_t m = p->bit;
    while (!(m & 0x80)) { m <<= 1; bit_index++; }
    int x = col_byte * 8 + bit_index;
    if (on) casio_fb_set(fb, x, row);
    else    casio_fb_clear_dot(fb, x, row);
}

/* ---------------- LVGL ---------------- */

#if HAVE_LVGL && LV_USE_CANVAS

int casio_fb_to_canvas(const casio_fb_t *fb, lv_obj_t *canvas, int scale)
{
    if (!fb || !canvas || scale < 1)
        return -1;

    lv_image_dsc_t *dsc = lv_canvas_get_image(canvas);
    if (!dsc || !dsc->data)
        return -2;

    const int cw = CASIO_COLS * scale;
    const int ch = CASIO_ROWS * scale;
    if ((int)dsc->header.w != cw || (int)dsc->header.h != ch)
        return -3;

    /* assume LV_IMG_CF_TRUE_COLOR (LV_COLOR_DEPTH/8 bytes per pixel) */
    const int bpp = LV_COLOR_DEPTH / 8;
    uint8_t *px = (uint8_t *)dsc->data;

    lv_color_t ink   = lv_color_make(CASIO_INK_R,   CASIO_INK_G,   CASIO_INK_B);
    lv_color_t glass = lv_color_make(CASIO_GLASS_R, CASIO_GLASS_G, CASIO_GLASS_B);

    for (int y = 0; y < CASIO_ROWS; y++) {
        for (int x = 0; x < CASIO_COLS; x++) {
            lv_color_t c = casio_fb_get(fb, x, y) ? ink : glass;
            for (int sy = 0; sy < scale; sy++) {
                uint8_t *row = px + ((size_t)(y * scale + sy) * cw + x * scale) * bpp;
                for (int sx = 0; sx < scale; sx++) {
                    /* lv_color_t stores channels in memory order already */
                    for (int b = 0; b < bpp; b++)
                        row[sx * bpp + b] = ((const uint8_t *)&c)[b];
                }
            }
        }
    }
    return 0;
}

#endif /* HAVE_LVGL */
