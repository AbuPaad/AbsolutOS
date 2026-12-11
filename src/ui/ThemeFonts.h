/*
 * ThemeFonts.h — minimal LVGL font accessors for the shared mdrender engine.
 *
 * The local theme ladder (runtime ThemeManager fonts) is parked while the UI is
 * reworked. The Markdown renderer only needs a small set of concrete faces, so
 * this shim maps them to the Montserrat sizes that upstream's lv_conf.h
 * compiles in. Replace this with the real theme ladder when the UI returns.
 */
#pragma once

#include <lvgl.h>

namespace ui {

inline const lv_font_t* fontUi()       { return &lv_font_montserrat_14; }
inline const lv_font_t* fontUiSmall()  { return &lv_font_montserrat_12; }
inline const lv_font_t* fontUiXSmall() { return &lv_font_montserrat_10; }
inline const lv_font_t* fontDisplay()  { return &lv_font_montserrat_20; }
inline const lv_font_t* fontLogotype() { return &lv_font_montserrat_20; }
inline const lv_font_t* fontSymbol()   { return &lv_font_montserrat_14; }
inline const lv_font_t* fontMono()     { return &lv_font_montserrat_14; }

} // namespace ui
