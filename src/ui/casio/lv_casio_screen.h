/**
 * lv_casio_screen.h - native 96x32 dot-matrix LCD for LVGL.
 *
 * The Casio fx-ES PLUS display is a 1bpp dot matrix: 96 columns x 32 rows,
 * composed on a fixed grid, integer-scaled for display. It is NOT a text
 * label. Do not render it with lv_label + a TTF - that destroys the dot grid.
 *
 * Use this with lv_canvas: the canvas holds one byte per dot (LV_IMG_CF_ALPHA_1BIT
 * or A8), and this module blits glyphs and indicators onto it at exact dot offsets.
 *
 * Geometry and indicator bits: see docs/PIXEL-MAP.md
 */
#ifndef LV_CASIO_SCREEN_H
#define LV_CASIO_SCREEN_H

#include <stdint.h>
#include <stdbool.h>

#if defined(LVGL_VERSION_MAJOR) || defined(LV_CONF_INCLUDE_SIMPLE)
#include "lvgl.h"
#else
/* Host builds / unit tests: declare just enough to compile. */
typedef struct _lv_obj_t lv_obj_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CASIO_COLS        96
#define CASIO_ROWS        32
#define CASIO_STATUS_ROW  0
#define CASIO_DISPLAY_ROW 1

/* Default render scale: the emulator draws 3x3 screen px per dot. */
#define CASIO_DEFAULT_SCALE 3

/* Ink / glass, matching the official emulator. */
#define CASIO_INK_R   49
#define CASIO_INK_G   49
#define CASIO_INK_B   49
#define CASIO_GLASS_R 214
#define CASIO_GLASS_G 227
#define CASIO_GLASS_B 214

/* Annunciators, with the exact byte offset (from 0xF800) and bit. */
typedef enum {
    CASIO_IND_S = 0, CASIO_IND_A, CASIO_IND_M, CASIO_IND_STO,
    CASIO_IND_RCL, CASIO_IND_STAT, CASIO_IND_CMPLX, CASIO_IND_MAT,
    CASIO_IND_VCT, CASIO_IND_D, CASIO_IND_R, CASIO_IND_G,
    CASIO_IND_FIX, CASIO_IND_SCI, CASIO_IND_MATH, CASIO_IND_DOWN,
    CASIO_IND_UP, CASIO_IND_DISP,
    CASIO_IND_COUNT
} casio_indicator_t;

typedef struct {
    uint8_t bit;   /* bit within the byte, 0x80 = leftmost */
    uint8_t byte;  /* byte index from the start of the framebuffer */
} casio_ind_pos_t;

extern const casio_ind_pos_t casio_ind_pos[CASIO_IND_COUNT];

/** One framebuffer. 96*32 bits = 384 bytes, one bit per dot. */
typedef struct {
    uint8_t bits[CASIO_COLS / 8 * CASIO_ROWS];
} casio_fb_t;

/* ---- framebuffer ---- */
void casio_fb_clear(casio_fb_t *fb);
void casio_fb_set(casio_fb_t *fb, int x, int y);
void casio_fb_clear_dot(casio_fb_t *fb, int x, int y);
bool casio_fb_get(const casio_fb_t *fb, int x, int y);

/* ---- glyphs ---- */
/** Blit one glyph from a casio_font_t (see glyphs.h) at (x,y). Returns advance. */
int casio_fb_glyph(casio_fb_t *fb, int x, int y, const uint8_t *glyph,
                   uint8_t w, uint8_t h, uint8_t stride);

/** Draw a NUL-terminated ASCII string. Returns the x after the last glyph. */
int casio_fb_text(casio_fb_t *fb, int x, int y, const char *s,
                  const uint8_t *font_bits, uint8_t w, uint8_t h,
                  uint8_t stride, uint8_t first);

/* ---- annunciators ---- */
void casio_fb_indicator(casio_fb_t *fb, casio_indicator_t ind, bool on);

/* ---- LVGL ---- */
/**
 * Paint a framebuffer into an LVGL canvas at an integer scale.
 * The canvas must be CASIO_COLS*scale x CASIO_ROWS*scale with format
 * LV_IMG_CF_TRUE_COLOR, or LV_IMG_CF_ALPHA_1BIT for a monochrome overlay.
 * Returns 0 on success.
 */
int casio_fb_to_canvas(const casio_fb_t *fb, lv_obj_t *canvas, int scale);

#ifdef __cplusplus
}
#endif

#endif /* LV_CASIO_SCREEN_H */
