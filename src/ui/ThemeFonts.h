/*
 * ThemeFonts.h — the font half of the theme contract, as callable accessors.
 *
 * No app may name a font FACE; every explicit text font reads one of these, so
 * switching theme switches typography with zero app edits. The ladder keeps the
 * current sizes: 14 / 12 / 10 / 20 + mono 14.
 */
#pragma once

#include <lvgl.h>

#include "ThemeManager.h"

namespace ui {

inline const lv_font_t* fontUi() {
    const lv_font_t* f = ThemeManager::instance().current().fontUi;
    return f ? f : &lv_font_montserrat_14;
}
inline const lv_font_t* fontUiSmall() {
    const lv_font_t* f = ThemeManager::instance().current().fontUiSmall;
    return f ? f : fontUi();
}
inline const lv_font_t* fontUiXSmall() {
    const lv_font_t* f = ThemeManager::instance().current().fontUiXSmall;
    return f ? f : fontUiSmall();
}
inline const lv_font_t* fontDisplay() {
    const lv_font_t* f = ThemeManager::instance().current().fontDisplay;
    return f ? f : fontUi();
}
inline const lv_font_t* fontLogotype() { return &lv_font_montserrat_20; }
inline const lv_font_t* fontSymbol()   { return &lv_font_montserrat_14; }
inline const lv_font_t* fontMono() {
    const lv_font_t* f = ThemeManager::instance().current().fontMono;
    return f ? f : fontUi();
}

} // namespace ui
