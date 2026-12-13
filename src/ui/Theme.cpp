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

/**
 * Theme.cpp
 * Built-in theme table. The `numos` initializer reproduces today's look and
 * keeps the current font sizes (14/12/10/20 + STIX 18/12/8).
 */

#include "Theme.h"

#include "ThemeManager.h"

#include "../fonts/StixMathFont.h"
#include "nav/InteractionModel.h"

namespace ui {

const AppSurface kNUMOSSurfaces[] = {
    {
        /* appId        */ appid::kGameBoy,
        /* bg           */ 0x000000,
        /* pane         */ 0x000000,
        /* row          */ 0x1C1C1C,
        /* rowFocus     */ 0x1565C0,
        /* text         */ 0xFFFFFF,
        /* textDim      */ 0x9E9E9E,
        /* title        */ 0xFFFFFF,
        /* textOnFocus  */ 0xFFFFFF,
        /* accent       */ 0x1565C0,
        /* iconInk      */ 0xFFFFFF,
        /* radiusRow    */ 4,
        /* radiusPane   */ 4,
        /* borderWidth  */ 0,
    },
    {
        /* appId        */ appid::kGames,
        /* bg           */ 0x000000,
        /* pane         */ 0x000000,
        /* row          */ 0x1C1C1C,
        /* rowFocus     */ 0x1565C0,
        /* text         */ 0xFFFFFF,
        /* textDim      */ 0x9E9E9E,
        /* title        */ 0xFFFFFF,
        /* textOnFocus  */ 0xFFFFFF,
        /* accent       */ 0x4FC3F7,
        /* iconInk      */ 0xFFFFFF,
        /* radiusRow    */ 4,
        /* radiusPane   */ 4,
        /* borderWidth  */ 0,
    },
    {
        /* appId        */ appid::kAi,
        /* bg           */ 0x000000,
        /* pane         */ 0x101418,
        /* row          */ 0x000000,
        /* rowFocus     */ 0x1565C0,
        /* text         */ 0xDDDDDD,
        /* textDim      */ 0x8A8A8A,
        /* title        */ 0xCCCCCC,
        /* textOnFocus  */ 0xFFFFFF,
        /* accent       */ 0x1565C0,
        /* iconInk      */ 0xFFFFFF,
        /* radiusRow    */ 4,
        /* radiusPane   */ 6,
        /* borderWidth  */ 1,
    },
    {
        /* appId        */ appid::kGrapher,
        /* bg           */ 0xF5F5F5,
        /* pane         */ 0xFFFFFF,
        /* row          */ 0xFFFFFF,
        /* rowFocus     */ 0x4A90E2,
        /* text         */ 0x000000,
        /* textDim      */ 0x999999,
        /* title        */ 0x000000,
        /* textOnFocus  */ 0xFFFFFF,
        /* accent       */ 0x4A90E2,
        /* iconInk      */ 0xFFFFFF,
        /* radiusRow    */ 6,
        /* radiusPane   */ 6,
        /* borderWidth  */ 1,
    },
    { -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};

const Theme kNUMOS = {
    /* id */         "numos",
    /* name */       "NumOS",
    /* layout */     Layout::NumOS,
    /* interaction */ &kNumOSInteraction,

    /* bg            */ 0xFFFFFF,
    /* bgCanvas      */ 0xFFFFFF,
    /* bgPane        */ 0xF5F5F5,
    /* bgHeader      */ 0xFF9900,
    /* bgToolbar     */ 0xFF9900,
    /* text          */ 0x000000,
    /* textDim       */ 0x808080,
    /* textOnAccent  */ 0x000000,
    /* accent        */ 0xFF9E00,
    /* accentSecondary */ 0xFFB531,
    /* border        */ 0xD0D0D0,
    /* focus         */ 0xE3F2FD,
    /* focusBorder   */ 0x4A90D9,
    /* stepHighlight */ 0x1565C0,
    /* result        */ 0xE05500,
    /* danger        */ 0xB71C1C,
    /* plot[4]       */ { 0x1565C0, 0xE05500, 0x2E7D32, 0x6A1B9A },
    /* iconInk       */ 0xFFFFFF,

    /* cornerRadius  */ 6,
    /* borderWidth   */ 0,
    /* shadows       */ true,
    /* graphLineWidth*/ 2,

    /* fontUi        */ &lv_font_montserrat_14,
    /* fontUiSmall   */ &lv_font_montserrat_12,
    /* fontUiXSmall  */ &lv_font_montserrat_10,
    /* fontDisplay   */ &lv_font_montserrat_20,
    /* fontMono      */ &lv_font_montserrat_14,

    /* mathFonts */ {
        &stix_math_18, &stix_math_12, &stix_math_8,
        18, 12, 8,
    },

    /* appSurfaces */ kNUMOSSurfaces,
};

const Theme kCASIO = {
    /* id */         "casio",
    /* name */       "Casio ClassWiz",
    /* layout */     Layout::Casio,
    /* interaction */ &kCasioInteraction,

    /* bg            */ 0xD6E3D6,
    /* bgCanvas      */ 0xD6E3D6,
    /* bgPane        */ 0xD6E3D6,
    /* bgHeader      */ 0xD6E3D6,
    /* bgToolbar     */ 0xD6E3D6,
    /* text          */ 0x313131,
    /* textDim       */ 0x6B786B,
    /* textOnAccent  */ 0xD6E3D6,
    /* accent        */ 0x313131,
    /* accentSecondary */ 0x1B5E20,
    /* border        */ 0x313131,
    /* focus         */ 0x1E88CA,
    /* focusBorder   */ 0x0B3D91,
    /* stepHighlight */ 0x0B3D91,
    /* result        */ 0x313131,
    /* danger        */ 0xB71C1C,
    /* plot[4]       */ { 0x0B3D91, 0xC62828, 0x2E7D32, 0x6A1B9A },
    /* iconInk       */ 0x313131,

    /* cornerRadius  */ 0,
    /* borderWidth   */ 1,
    /* shadows       */ false,
    /* graphLineWidth*/ 3,

    /* fontUi        */ &lv_font_montserrat_14,
    /* fontUiSmall   */ &lv_font_montserrat_12,
    /* fontUiXSmall  */ &lv_font_montserrat_10,
    /* fontDisplay   */ &lv_font_montserrat_20,
    /* fontMono      */ &lv_font_montserrat_14,

    /* mathFonts */ {
        &stix_math_18, &stix_math_12, &stix_math_8,
        18, 12, 8,
    },

    /* appSurfaces */ nullptr,
};

const Theme* const kBuiltinThemes[] = {
    &kNUMOS,
    &kCASIO,
};

const Theme* themeFor(ThemeId id) {
    const auto index = static_cast<uint8_t>(id);
    if (index >= sizeof(kBuiltinThemes) / sizeof(kBuiltinThemes[0])) {
        return &kNUMOS;
    }
    return kBuiltinThemes[index];
}

AppColours appSurface(int appId) {
    const Theme& th = ThemeManager::instance().current();

    if (th.appSurfaces) {
        for (const AppSurface* s = th.appSurfaces; s->appId >= 0; ++s) {
            if (s->appId != appId) continue;
            return AppColours{
                s->bg, s->pane, s->row, s->rowFocus,
                s->text, s->textDim, s->title, s->textOnFocus, s->accent,
                s->iconInk,
                s->radiusRow, s->radiusPane, s->borderWidth,
            };
        }
    }

    return AppColours{
        th.bg, th.bgPane, th.bgPane, th.bgPane,
        th.text, th.textDim, th.text, th.accent, th.accent, th.iconInk,
        th.cornerRadius, th.cornerRadius, th.borderWidth,
    };
}

} // namespace ui
