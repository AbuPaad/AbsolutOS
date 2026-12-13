/*
 * NeoCalculator - NumOS
 * Copyright (C) 2026 Juan Ramon
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 */

#include "ThemeManager.h"

#include "MathTypography.h"
#include "Theme.h"

#ifndef LV_THEME_DEFAULT_DARK
#define LV_THEME_DEFAULT_DARK 0
#endif

namespace ui {

ThemeManager::ThemeManager()
    : _id(ThemeId::NumOS)
    , _interaction(&kNumOSInteraction)
    , _lvTheme(nullptr) {
}

ThemeManager& ThemeManager::instance() {
    static ThemeManager g_instance;
    return g_instance;
}

const Theme& ThemeManager::current() const {
    return *themeFor(_id);
}

const InteractionModel& ThemeManager::interaction() const {
    return *_interaction;
}

lv_theme_t* ThemeManager::buildLvglTheme(const Theme& theme) {
    lv_display_t* disp = lv_display_get_default();
    if (!disp) return nullptr;

    lv_color_t primary;
    lv_color_t secondary;
    if (theme.layout == Layout::NumOS) {
        primary   = lv_palette_main(LV_PALETTE_BLUE);
        secondary = lv_palette_main(LV_PALETTE_RED);
    } else {
        primary   = lv_color_hex(theme.accent);
        secondary = lv_color_hex(theme.accentSecondary);
    }

    const lv_font_t* defaultFont = theme.fontUi ? theme.fontUi : LV_FONT_DEFAULT;
    _lvTheme = lv_theme_default_init(disp, primary, secondary,
                                     static_cast<bool>(LV_THEME_DEFAULT_DARK),
                                     defaultFont);
    if (_lvTheme) {
        lv_display_set_theme(disp, _lvTheme);
    }
    return _lvTheme;
}

void ThemeManager::activate(ThemeId id) {
    const Theme* theme = themeFor(id);
    _id = id;
    _interaction = theme->interaction ? theme->interaction : &kNumOSInteraction;

    buildLvglTheme(*theme);
    ui::initMathTypography();
}

} // namespace ui
