/*
 * NeoCalculator - NumOS
 * Copyright (C) 2026 Juan Ramon
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/**
 * GamesApp.cpp — Games front-end. See the header for the scope of this build.
 *
 * Every colour comes from ui::appSurface(ui::appid::kGames); every font from the
 * ui:: font ladder. No literals, no theme-id branch — the same rule the rest of
 * the tree follows, so a skin with no entry still renders.
 */

#include "apps/GamesApp.h"

#include "../ui/Theme.h"
#include "../ui/ThemeFonts.h"
#include "../ui/ThemeManager.h"
#include "../pico8/NumosHost.h"
#include "../games/BuiltinRoms.h"
#include "../net/Wifi.h"
#include "ui/games/GameArt.h"

using numos::emulation::GameBoyCore;
using numos::emulation::GbButton;

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef ARDUINO
  #include <cstdio>
  #include "hal/FileSystem.h"
#else
  #include "hal/DeviceFs.h"
  #include <esp_heap_caps.h>
#endif

namespace {

constexpr int kCanvasW = 320;
constexpr int kCanvasH = 156;

// Play area: 156×156 at (82,0). The cart frame is 128×128, scaled 39/32.
constexpr int kPlayX = 82;
constexpr int kPlayY = 0;
constexpr int kPlayW = 156;
constexpr int kPlayH = 156;

constexpr int kListRows   = 6;
constexpr int kListRowH   = 23;
constexpr int kListX      = 0;
constexpr int kListW      = 178;
constexpr int kListTop    = 16;
constexpr int kArtX       = 186;
constexpr int kArtSize    = 128;


ui::AppColours surf() { return ui::appSurface(ui::appid::kGames); }

void fmtBytes(uint32_t b, char* out, size_t n) {
    if (b < 1024u * 1024u) {
        std::snprintf(out, n, "%.1f KB", static_cast<double>(b) / 1024.0);
    } else {
        std::snprintf(out, n, "%.2f MB", static_cast<double>(b) / (1024.0 * 1024.0));
    }
}

bool hasExt(const std::string& name, const char* ext) {
    const size_t n = std::strlen(ext);
    if (name.size() < n) return false;
    std::string tail = name.substr(name.size() - n);
    for (size_t i = 0; i < tail.size(); ++i) {
        tail[i] = static_cast<char>(::tolower(static_cast<unsigned char>(tail[i])));
    }
    return tail == ext;
}

}  // namespace

GamesApp::GamesApp() {}
GamesApp::~GamesApp() { end(); }

// ═══════════════════════════════════════════════════════════════════════════
// Lifecycle
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::load() {
    _exit = false;
    _screenKind = Screen::Home;
    _tile = 0;                       // 0 local, 1 online, 2 settings
    _row = 0;
    _settingsIx = 0;
    _storageIx = 0;
    _storageArm = -1;
    _pauseIx = 0;
    _aboutOpen = false;
    _frames = 0;
    _fps = 0;
    _lastFpsMs = 0;
    _p8.end();
    _p8tried = false;
    _p8img = nullptr;

    // Celeste and Tetris travel inside the app image: write them to LittleFS
    // before the scan so a freshly flashed unit has something to play.
    numos::games::materializeBuiltinRoms();

    scan();
    buildFrame();
    rebuild();
    lv_screen_load(_scr);

    std::printf("[GAMES] load: %d item(s) in /roms\n", static_cast<int>(_items.size()));
}

void GamesApp::end() {
    stopCart();
    _p8buttons = 0;
    _p8img = nullptr;
    _artDsc.data = nullptr;
    freeArt();
    _fpsLabel = nullptr;
    _root = nullptr;
    if (_scr) {
        lv_obj_delete(_scr);
        _scr = nullptr;
    }
}

void GamesApp::update() {
    if (!_scr || _screenKind != Screen::Play) return;
    const uint32_t now = static_cast<uint32_t>(lv_tick_get());
    if (_lastStepMs == 0) {
        _lastStepMs = now ? now : 1u;
    } else {
        uint32_t dt = now - _lastStepMs;
        _lastStepMs = now;
        if (dt > 100u) dt = 100u;
        _stepAccum += dt * 60u;
        if (_stepAccum < 1000u) {
            return;
        }
        _stepAccum %= 1000u;
    }
    if (_gbReady) {
        _gb.stepFrame();
        if (_p8img) lv_obj_invalidate(_p8img);
    } else if (_p8.ready()) {
        _p8.step();
        if (_p8img) lv_obj_invalidate(_p8img);
    }
    ++_frames;
    if (now - _lastFpsMs >= 1000u) {
        _fps = _frames;          // 60 Hz paced GameLoop
        _frames = 0;
        _lastFpsMs = now;
        if (_fpsLabel) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%u FPS", static_cast<unsigned>(_fps));
            lv_label_set_text(_fpsLabel, buf);
        }
    }
}

bool GamesApp::consumeExitRequest() {
    const bool e = _exit;
    _exit = false;
    return e;
}

// ═══════════════════════════════════════════════════════════════════════════
// /roms scan
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::scan() {
    _items.clear();
    scanDir("/roms/pico8", false);
    scanDir("/roms/gb", true);
    scanDir("/roms", false);   // legacy flat layout, kept until the migration lands

    std::sort(_items.begin(), _items.end(), [](const Item& a, const Item& b) {
        if (a.cat != b.cat) return a.cat < b.cat;
        return a.name < b.name;
    });
}

void GamesApp::scanDir(const char* dir, bool gb) {
    File d = LittleFS.open(dir, "r");
    if (!d || !d.isDirectory()) return;

    while (File e = d.openNextFile()) {
        if (e.isDirectory()) continue;
        const std::string name = e.name();
        // Legacy root: only the two game extensions belong in this list.
        if (!hasExt(name, ".p8.png") && !hasExt(name, ".gb") && !hasExt(name, ".gbc")) continue;

        Item it;
        it.name  = name;
        it.path  = std::string(dir) + "/" + name;
        it.bytes = static_cast<uint32_t>(e.size());
        it.gb    = hasExt(name, ".gb") || hasExt(name, ".gbc");
        it.cat   = it.gb ? "Game Boy" : "PICO-8";
        _items.push_back(it);
    }
}

uint32_t GamesApp::freeBytes() const {
#ifdef ARDUINO
    const size_t total = LittleFS.totalBytes();
    const size_t used  = LittleFS.usedBytes();
    return (total > used) ? static_cast<uint32_t>(total - used) : 0u;
#else
    // The emulated filesystem has no capacity model; report the device figure.
    return 0u;
#endif
}

// ═══════════════════════════════════════════════════════════════════════════
// Widgets
// ═══════════════════════════════════════════════════════════════════════════

lv_obj_t* GamesApp::panel(lv_obj_t* parent, int x, int y, int w, int h, uint32_t fill,
                          uint32_t border, int radius, bool filled) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_pad_all(o, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(o, radius, LV_PART_MAIN);
    lv_obj_set_style_bg_color(o, lv_color_hex(fill), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, filled ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(o, border ? 1 : 0, LV_PART_MAIN);
    if (border) lv_obj_set_style_border_color(o, lv_color_hex(border), LV_PART_MAIN);
    return o;
}

lv_obj_t* GamesApp::text(lv_obj_t* parent, int x, int y, int w, const char* s,
                         uint32_t colour, const lv_font_t* font) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
    lv_obj_set_style_text_color(l, lv_color_hex(colour), LV_PART_MAIN);
    lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
    lv_label_set_text(l, s);
    return l;
}

void GamesApp::header(const char* left, const char* right, uint32_t leftColour) {
    const ui::AppColours c = surf();
    panel(_root, 0, 0, kCanvasW, 14, c.pane, 0, 0, true);
    text(_root, 5, 1, 190, left, leftColour, ui::fontUiXSmall());
    text(_root, 190, 1, 125, right, c.textDim, ui::fontUiXSmall());
}


// ═══════════════════════════════════════════════════════════════════════════
// Frame + dispatch
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildFrame() {
    const ui::AppColours c = surf();
    _scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(_scr, lv_color_hex(c.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(_scr, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(_scr, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(_scr, 0, LV_PART_MAIN);
    lv_obj_remove_flag(_scr, LV_OBJ_FLAG_SCROLLABLE);

    _root = lv_obj_create(_scr);
    lv_obj_set_pos(_root, 0, 0);
    lv_obj_set_size(_root, kCanvasW, kCanvasH);
    lv_obj_set_style_bg_opa(_root, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(_root, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(_root, 0, LV_PART_MAIN);
    lv_obj_remove_flag(_root, LV_OBJ_FLAG_SCROLLABLE);
}

void GamesApp::rebuild() {
    if (!_root) return;
#ifndef ARDUINO
    static const char* kNames[8] = { "Home", "List", "Play", "Pause", "Settings", "Wifi", "Storage", "Keymap" };
    std::printf("[GAMES] screen=%s row=%d tile=%d\n", kNames[static_cast<int>(_screenKind)], _row, _tile);
#endif
    _fpsLabel = nullptr;
    lv_obj_clean(_root);

    if (_screenKind == Screen::Play) startCartIfNeeded();

    switch (_screenKind) {
        case Screen::Home:     buildHome();     break;
        case Screen::List:     buildList();     break;
        case Screen::Play:     buildPlay();     break;
        case Screen::Pause:    buildPause();    break;
        case Screen::Settings: buildSettings(); break;
        case Screen::Wifi:     buildWifi();     break;
        case Screen::Storage:  buildStorage();  break;
        case Screen::Keymap:   buildKeymap();   break;
    }
}

void GamesApp::saveGbRam() {
    if (!_gb.ready() || !_gb.saveDirty() || _gb.saveSize() == 0) return;
    const uint8_t* data = _gb.cartRam();
    if (!data) return;
    const std::string sav = _gbPath + ".sav";
    File f = LittleFS.open(sav.c_str(), "w");
    if (!f) return;
    const size_t written = f.write(data, _gb.saveSize());
    f.close();
    if (written == _gb.saveSize()) _gb.clearSaveDirty();
}

void GamesApp::stopCart() {
    if (_gbReady) { saveGbRam(); _gb.unload(); }
    _gbReady = false;
    _p8.end();
    _p8tried = false;
    _p8row = -1;
    _gbRow = -1;
    _gbReady = false;
    _lastStepMs = 0;
    _stepAccum = 0;
}

void GamesApp::startCartIfNeeded() {
    if (_items.empty()) return;
    if (_gbRow == _row && (_gbReady || _p8tried)) return;
    stopCart();
    _gbRow = _row;

    const Item& probe = _items[static_cast<size_t>(_row)];
    if (probe.gb) {
        // Same sequence GameBoyApp already runs on device: read the ROM, hand it
        // to the core, then restore the cart RAM from <rom>.sav if it exists.
        File f = LittleFS.open(probe.path.c_str(), "r");
        if (!f) { std::printf("[GB] open failed: %s\n", probe.path.c_str()); return; }
        const size_t size = f.size();
        std::vector<uint8_t> rom(size);
        const size_t got = f.read(rom.data(), size);
        f.close();
        if (got != size) { std::printf("[GB] short read\n"); return; }
        if (!_gb.loadRom(rom.data(), rom.size())) {
            std::printf("[GB] core refused %s (err=%d)\n", probe.path.c_str(),
                        static_cast<int>(_gb.lastInitError()));
            return;
        }
        _gbPath = probe.path;
        if (_gb.saveSize() > 0) {
            File s = LittleFS.open((_gbPath + ".sav").c_str(), "r");
            if (s) {
                std::vector<uint8_t> ram(static_cast<size_t>(s.size()));
                const size_t rgot = s.read(ram.data(), ram.size());
                s.close();
                if (rgot == ram.size()) _gb.loadCartRam(ram.data(), ram.size());
            }
        }
        _gbReady = true;
        std::printf("[GB] loaded %s (%u bytes)\n", probe.path.c_str(), static_cast<unsigned>(size));
        return;
    }
    _p8tried = true;
    const Item& it = _items[static_cast<size_t>(_row)];
    if (it.gb) return;                       // Game Boy is the Walnut-CGB path
    if (!_p8.load(it.path)) {
        std::printf("[P8] load failed: %s\n", it.path.c_str());
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// Home
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildHome() {
    const ui::AppColours c = surf();

    // A plain text menu in the AI app's list shape: one 24 px row per action,
    // label centred vertically, the accent bar and a filled band on focus.
    // No tiles, no icons.
    static const char* kItems[3] = { "Local library", "Online", "Settings" };
    for (int i = 0; i < 3; ++i) {
        const bool on = (_tile == i);
        const int y = 4 + i * 26;
        lv_obj_t* row = panel(_root, 4, y, 312, 24, c.rowFocus, 0, 3, on);
        if (on) panel(_root, 4, y, 3, 24, c.accent, 0, 0, true);

        lv_obj_t* lab = lv_label_create(row);
        lv_label_set_long_mode(lab, LV_LABEL_LONG_DOT);
        lv_obj_set_width(lab, 288);
        lv_obj_set_style_text_font(lab, ui::fontUiSmall(), LV_PART_MAIN);
        lv_obj_set_style_text_color(lab, lv_color_hex(on ? c.title : c.text), LV_PART_MAIN);
        lv_label_set_text(lab, kItems[i]);
        lv_obj_align(lab, LV_ALIGN_LEFT_MID, 12, 0);
    }
}

void GamesApp::buildList() {
    const ui::AppColours c = surf();

    if (_items.empty()) {
        text(_root, 8, 66, 300, "No carts. Put .p8.png in /roms/pico8, .gb in /roms/gb.",
             c.textDim, ui::fontUiSmall());
        return;
    }

    const int count = static_cast<int>(_items.size());
    if (_row >= count) _row = count - 1;
    if (_row < 0) _row = 0;

    // Left column: the list and nothing else.
    const int listTop = 2, rowH = 22, rowsW = 186, visible = 7;
    int start = _row - 3;
    if (start > count - visible) start = count - visible;
    if (start < 0) start = 0;

    for (int i = 0; i < visible; ++i) {
        const int idx = start + i;
        if (idx >= count) break;
        const bool on = (idx == _row);
        const Item& it = _items[static_cast<size_t>(idx)];
        const int y = listTop + i * rowH;

        if (on) {
            panel(_root, 0, y, rowsW, rowH - 1, c.rowFocus, 0, 0, true);
            panel(_root, 0, y, 2, rowH - 1, c.accent, 0, 0, true);
        }
        text(_root, 7, y + 4, rowsW - 14, it.name.c_str(), on ? c.title : c.text, ui::fontUiSmall());
    }

    if (count > visible) {
        const int trackH = visible * rowH;
        int thumbH = trackH * visible / count;
        if (thumbH < 14) thumbH = 14;
        int thumbY = listTop;
        if (count > 1) thumbY += (trackH - thumbH) * _row / (count - 1);
        panel(_root, rowsW, listTop, 2, trackH, c.row, 0, 0, true);
        panel(_root, rowsW, thumbY, 2, thumbH, c.accent, 0, 0, true);
    }

    // Right column: the art at its native size, platform under it. Size and
    // path were noise on a 156 px canvas.
    Item& cur = _items[static_cast<size_t>(_row)];
    const int artW = 128, artX = 190, artY = 2;
    panel(_root, artX, artY, artW, artW, c.bg, 0, 2, true);
    ensureArt(cur);
    if (_artValid && _artBuf) {
        _artDsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
        _artDsc.header.cf     = LV_COLOR_FORMAT_RGB565;
        _artDsc.header.flags  = 0;
        _artDsc.header.w      = numos::games::kArtW;
        _artDsc.header.h      = numos::games::kArtH;
        _artDsc.header.stride = numos::games::kArtW * 2;
        _artDsc.data_size     = numos::games::kArtBytes;
        _artDsc.data          = reinterpret_cast<const uint8_t*>(_artBuf);
        lv_obj_t* art = lv_image_create(_root);
        lv_image_set_src(art, &_artDsc);
        // 1:1. A .p8.png label is already 128x128, so any LVGL rescale is a
        // nearest-neighbour drop that reads as corrupted pixel art.
        lv_image_set_scale(art, 256);
        lv_obj_set_pos(art, artX, artY);
    } else {
        char glyph[3] = { cur.gb ? 'G' : 'P', cur.gb ? 'B' : '8', 0 };
        text(_root, artX + artW / 2 - 10, artY + artW / 2 - 8, 30, glyph, c.accent, ui::fontDisplay());
    }

    text(_root, artX, artY + artW + 4, artW, cur.gb ? "Game Boy" : "PICO-8",
         c.accent, ui::fontUiSmall());

}

// ═══════════════════════════════════════════════════════════════════════════
// List art
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::freeArt() {
    if (_artBuf) {
#if defined(ARDUINO)
        heap_caps_free(_artBuf);
#else
        std::free(_artBuf);
#endif
        _artBuf = nullptr;
    }
    _artValid = false;
    _artPath.clear();
}

void GamesApp::ensureArt(Item& it) {
    if (_artPath == it.path && _artBuf) return;
    if (!_artBuf) {
#if defined(ARDUINO)
        _artBuf = static_cast<uint16_t*>(
            heap_caps_malloc(numos::games::kArtBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
        _artBuf = static_cast<uint16_t*>(std::malloc(numos::games::kArtBytes));
#endif
        if (!_artBuf) return;
    }
    _artPath  = it.path;
    _artValid = numos::games::decodeCartArt(it.path, it.gb, _artBuf);

    // A Game Boy ROM carries no art and had no sidecar: try the fetched cover
    // once per item per session (pullRemoteArt is a no-op while unlinked).
    if (!_artValid && it.gb && !it.artPulled) {
        it.artPulled = true;
        if (numos::games::pullRemoteArt(it.path)) {
            _artValid = numos::games::decodeCartArt(it.path, it.gb, _artBuf);
        }
    }
    std::printf("[GAMES] art: %s %s\n", _artValid ? "ok" : "none", it.path.c_str());
}

// ═══════════════════════════════════════════════════════════════════════════
// Play + pause
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildPlay() {
    const ui::AppColours c = surf();
    const Item* sel = _items.empty() ? nullptr : &_items[static_cast<size_t>(_row)];
    const bool isGb = _gbReady || (sel && sel->gb);

    // Bezel palette: classic DMG/Pocket slate for Game Boy, deep PICO-8 navy for PICO-8.
    const uint32_t bezelBg     = isGb ? 0x262A30u : 0x1D2B53u;
    const uint32_t bezelBorder = isGb ? 0x454C56u : 0x29366Fu;
    const uint32_t bezelAccent = isGb ? 0x9BBC0Fu : 0xFFEC27u;
    const uint32_t bezelText   = isGb ? 0xE6EAF0u : 0xFFF1E8u;
    const uint32_t bezelDim    = isGb ? 0x8C95A2u : 0x83769Cu;

    // Outer bezel backdrop across the full 320x156 canvas.
    panel(_root, 0, 0, kCanvasW, kCanvasH, bezelBg, bezelBorder, 0, true);

    const int frameX = isGb ? 78 : (kPlayX - 2);
    const int frameY = isGb ? 4  : 0;
    const int frameW = isGb ? 164 : (kPlayW + 4);
    const int frameH = isGb ? 148 : kPlayH;
    panel(_root, frameX, frameY, frameW, frameH, 0x0A0C10u, bezelBorder, 4, true);

    const int playX = isGb ? 80 : kPlayX;
    const int playY = isGb ? 6  : kPlayY;
    const int playW = isGb ? GameBoyCore::kWidth : kPlayW;
    const int playH = isGb ? GameBoyCore::kHeight : kPlayH;
    lv_obj_t* play = panel(_root, playX, playY, playW, playH, 0x000000, 0, 0, true);

    if (_gbReady) {
        // 160x144 at 1:1 inside the centered Game Boy bezel.
        _gbDsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
        _gbDsc.header.cf     = LV_COLOR_FORMAT_RGB565;
        _gbDsc.header.flags  = 0;
        _gbDsc.header.w      = GameBoyCore::kWidth;
        _gbDsc.header.h      = GameBoyCore::kHeight;
        _gbDsc.header.stride = GameBoyCore::kWidth * 2;
        _gbDsc.data_size     = static_cast<uint32_t>(GameBoyCore::kWidth) *
                               static_cast<uint32_t>(GameBoyCore::kHeight) * 2u;
        _gbDsc.data          = reinterpret_cast<const uint8_t*>(_gb.framebuffer());
        _p8img = lv_image_create(play);
        lv_image_set_src(_p8img, &_gbDsc);
        lv_image_set_scale(_p8img, 256);
        lv_obj_set_pos(_p8img, 0, 0);
    } else if (_p8.ready()) {
        // 128x128 RGB565 scaled 312/256 = 1.21875 from top-left (0,0) into 156x156.
        _p8dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
        _p8dsc.header.cf     = LV_COLOR_FORMAT_RGB565;
        _p8dsc.header.flags  = 0;
        _p8dsc.header.w      = numos_pico8::kFrameW;
        _p8dsc.header.h      = numos_pico8::kFrameH;
        _p8dsc.header.stride = numos_pico8::kFrameW * 2;
        _p8dsc.data_size     = static_cast<uint32_t>(numos_pico8::kFrameW) *
                               static_cast<uint32_t>(numos_pico8::kFrameH) * 2u;
        _p8dsc.data          = reinterpret_cast<const uint8_t*>(numos_pico8::frame565());
        _p8img = lv_image_create(play);
        lv_image_set_src(_p8img, &_p8dsc);
        lv_image_set_inner_align(_p8img, LV_IMAGE_ALIGN_TOP_LEFT);
        lv_image_set_pivot(_p8img, 0, 0);
        lv_image_set_scale(_p8img, 312);
        lv_image_set_antialias(_p8img, false);
        lv_obj_set_pos(_p8img, 0, 0);
    } else {
        _p8img = nullptr;
        text(play, 8, 52, playW - 16, sel ? sel->name.c_str() : "(no cart)",
             c.textDim, ui::fontUiXSmall());
        const char* msg = _p8.error();
        if (!msg) msg = sel && sel->gb ? "GB core refused this ROM" : "PICO-8 runtime not loaded";
        text(play, 8, 68, playW - 16, msg, c.accent, ui::fontUiXSmall());
    }

    // Left bezel: console branding, LED / palette strip, and embedded box art.
    if (sel) ensureArt(*const_cast<Item*>(sel));
    if (isGb) {
        panel(_root, 8, 10, 6, 6, 0xE53935u, 0xFF8A80u, 3, true); // Battery LED
        text(_root, 18, 7, 54, "BATTERY", bezelDim, ui::fontUiXSmall());
        text(_root, 8, 22, 64, "GAME BOY", bezelAccent, ui::fontUiSmall());
        text(_root, 8, 37, 64, "DOT MATRIX", bezelDim, ui::fontUiXSmall());
    } else {
        text(_root, 8, 8, 66, "PICO-8", bezelAccent, ui::fontUiSmall());
        text(_root, 8, 22, 66, "FANTASY", bezelDim, ui::fontUiXSmall());
        static constexpr uint32_t kP8Pal[8] = {
            0xFF004Du, 0xFFA300u, 0xFFEC27u, 0x00E436u,
            0x29ADFFu, 0x83769Cu, 0xFF77A8u, 0xFFCCAAu
        };
        for (int i = 0; i < 8; ++i) {
            const int px = 8 + (i % 4) * 10;
            const int py = 36 + (i / 4) * 9;
            panel(_root, px, py, 8, 7, kP8Pal[i], 0, 1, true);
        }
    }
    if (_artValid) {
        lv_obj_t* artBox = panel(_root, 10, 58, 56, 56, 0x0B0E14u, bezelBorder, 3, true);
        lv_obj_t* artImg = lv_image_create(artBox);
        lv_image_set_src(artImg, &_artDsc);
        lv_image_set_inner_align(artImg, LV_IMAGE_ALIGN_TOP_LEFT);
        lv_image_set_pivot(artImg, 0, 0);
        lv_image_set_scale(artImg, 104);   // 128 * 104 / 256 = 52x52
        lv_obj_set_pos(artImg, 2, 2);
    } else if (sel) {
        text(_root, 8, 66, 64, sel->name.c_str(), bezelText, ui::fontUiXSmall());
    }
    panel(_root, 8, 128, 38, 14, bezelBorder, bezelDim, 3, false);
    text(_root, 12, 128, 32, "SAVE", bezelDim, ui::fontUiXSmall());

    // Right bezel: 60 FPS cap badge, controls, and speaker grille.
    const int rx = isGb ? 246 : (kPlayX + kPlayW + 6);
    const int rw = kCanvasW - rx - 6;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%u FPS", static_cast<unsigned>(_fps ? _fps : 60u));
    panel(_root, rx, 10, rw, 16, bezelBorder, 0, 3, true);
    _fpsLabel = text(_root, rx + 4, 11, rw - 8, buf, bezelAccent, ui::fontUiXSmall());

    text(_root, rx, 36, rw, isGb ? "D-PAD" : "ARROWS", bezelText, ui::fontUiXSmall());
    text(_root, rx, 48, rw, isGb ? "A / B" : "Z / X", bezelText, ui::fontUiXSmall());
    text(_root, rx, 60, rw, "EXE: PAUSE", bezelDim, ui::fontUiXSmall());
    text(_root, rx, 72, rw, "MODE: EXIT", bezelDim, ui::fontUiXSmall());

    // Subtle handheld speaker grille slots at bottom-right.
    for (int i = 0; i < 4; ++i) {
        panel(_root, rx + 8 + i * 12, 124, 6, 18, 0x11141Au, bezelBorder, 3, true);
    }
}

void GamesApp::buildPause() {
    const ui::AppColours c = surf();
    buildPlay();
    lv_obj_t* scrim = panel(_root, 0, 0, kCanvasW, kCanvasH, 0x000000, 0, 0, true);
    lv_obj_set_style_bg_opa(scrim, LV_OPA_60, LV_PART_MAIN);

    // Only what the build can do. Save/load state, screenshot and palette were
    // placeholders with no implementation behind them.
    static const char* kItems[3] = { "Resume", "Restart cart", "Exit to list" };
    lv_obj_t* box = panel(_root, 65, 34, 190, 84, c.pane, c.row, 3, true);
    text(box, 7, 4, 176, "PAUSED", c.accent, ui::fontUiXSmall());
    for (int i = 0; i < 3; ++i) {
        const bool on = (_pauseIx == i);
        if (on) panel(box, 4, 18 + i * 17, 182, 15, c.rowFocus, 0, 2, true);
        text(box, 10, 18 + i * 17, 170, kItems[i], on ? c.title : c.textDim, ui::fontUiSmall());
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// Settings hub
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildSettings() {
    const ui::AppColours c = surf();
    char freeBuf[32];
    fmtBytes(freeBytes(), freeBuf, sizeof(freeBuf));
    header("SETTINGS - GAMES", freeBuf, c.accent);

    static const char* kLabels[4] = { "Wi-Fi", "Storage", "Keymap", "About" };
    char values[4][48];
    const net::WifiState ws = net::Wifi::state();
    if (ws.connected) std::snprintf(values[0], sizeof(values[0]), "%s", ws.ssid.c_str());
    else              std::snprintf(values[0], sizeof(values[0]), "not connected");
#ifdef ARDUINO
    std::snprintf(values[1], sizeof(values[1]), "%s free", freeBuf);
#else
    std::snprintf(values[1], sizeof(values[1]), "host fs");
#endif
    std::snprintf(values[2], sizeof(values[2]), "50-key matrix");
    std::snprintf(values[3], sizeof(values[3]), "v0.1");

    for (int i = 0; i < 4; ++i) {
        const bool on = (_settingsIx == i);
        const int y = 16 + i * 24;
        if (on) panel(_root, 4, y, 312, 22, c.rowFocus, c.accent, 3, true);
        text(_root, 10, y + 3, 120, kLabels[i], on ? c.title : c.text, ui::fontUiSmall());
        text(_root, 150, y + 3, 160, values[i], c.textDim, ui::fontUiXSmall());
    }

    if (_aboutOpen) {
        panel(_root, 4, 112, 312, 30, c.pane, c.row, 3, true);
        text(_root, 9, 114, 302, "runtime: fake-08 + Walnut-CGB", c.textDim, ui::fontUiXSmall());
        char l2[64];
        std::snprintf(l2, sizeof(l2), "%d items - audio: none", static_cast<int>(_items.size()));
        text(_root, 9, 126, 302, l2, c.textDim, ui::fontUiXSmall());
    }

}

// ═══════════════════════════════════════════════════════════════════════════
// Wi-Fi (layout only in this build)
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildWifi() {
    const ui::AppColours c = surf();
    const net::WifiState ws = net::Wifi::state();
    const int n = static_cast<int>(net::Wifi::networkCount());
    if (_wifiIx >= n) _wifiIx = n - 1;
    if (_wifiIx < 0) _wifiIx = 0;

    char right[64];
    if (ws.connected) {
        std::snprintf(right, sizeof(right), "%s %d dBm", ws.ssid.c_str(), ws.rssi);
    } else {
        std::snprintf(right, sizeof(right), "offline");
    }
    header("WI-FI", right, ws.connected ? c.accent : c.textDim);

    if (n == 0) {
        panel(_root, 4, 20, 312, 28, c.pane, c.row, 3, true);
        text(_root, 12, 28, 200, "no networks saved", c.textDim, ui::fontUiSmall());
        text(_root, 240, 28, 70, "use portal", c.textDim, ui::fontUiXSmall());
        return;
    }

    const int visible = n > 5 ? 5 : n;
    for (int i = 0; i < visible; ++i) {
        net::WifiNetwork net;
        if (!net::Wifi::networkAt(static_cast<size_t>(i), net)) break;
        const bool on = (_wifiIx == i);
        const int y = 18 + i * 26;
        if (on) {
            panel(_root, 4, y, 312, 24, c.rowFocus, 0, 3, true);
            panel(_root, 4, y, 3, 24, c.accent, 0, 0, true);
        }
        char label[64];
        std::snprintf(label, sizeof(label), "%s%s", net.ssid.c_str(),
                      (ws.connected && ws.ssid == net.ssid) ? "  (connected)" : "");
        text(_root, 12, y + 4, 288, label, on ? c.title : c.text, ui::fontUiSmall());
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// Manage storage
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildStorage() {
    const ui::AppColours c = surf();
    char freeBuf[32];
    fmtBytes(freeBytes(), freeBuf, sizeof(freeBuf));

    char right[48];
#ifdef ARDUINO
    std::snprintf(right, sizeof(right), "%s free of 2.94 MB", freeBuf);
#else
    std::snprintf(right, sizeof(right), "host fs - %d items", static_cast<int>(_items.size()));
#endif
    header("STORAGE", right, c.accent);

    std::vector<const Item*> sorted;
    sorted.reserve(_items.size());
    for (size_t i = 0; i < _items.size(); ++i) sorted.push_back(&_items[i]);
    std::sort(sorted.begin(), sorted.end(), [](const Item* a, const Item* b) {
        return a->bytes > b->bytes;
    });

    if (sorted.empty()) {
        text(_root, 8, 60, 300, "Nothing stored.", c.textDim, ui::fontUiSmall());
        return;
    }

    const int count = static_cast<int>(sorted.size());
    if (_storageIx >= count) _storageIx = count - 1;
    if (_storageIx < 0) _storageIx = 0;

    const int visible = 4;
    int start = _storageIx - 1;
    if (start > count - visible) start = count - visible;
    if (start < 0) start = 0;

    for (int i = 0; i < visible; ++i) {
        const int idx = start + i;
        if (idx >= count) break;
        const bool on = (idx == _storageIx);
        const bool armed = (idx == _storageArm);
        const Item* it = sorted[static_cast<size_t>(idx)];
        const int y = 18 + i * 26;

        if (on) panel(_root, 3, y, 314, 24, c.rowFocus, armed ? c.accent : 0, 2, true);
        text(_root, 8, y + 1, 200, it->name.c_str(), on ? c.title : c.text, ui::fontUiSmall());

        if (armed) {
            text(_root, 8, y + 12, 220, "ENTER again to delete", c.accent, ui::fontUiXSmall());
        } else {
            char meta[64];
            char sizeBuf[24];
            fmtBytes(it->bytes, sizeBuf, sizeof(sizeBuf));
            std::snprintf(meta, sizeof(meta), "%s - %s", sizeBuf, it->cat.c_str());
            text(_root, 8, y + 12, 220, meta, c.textDim, ui::fontUiXSmall());
        }
    }

}

// ═══════════════════════════════════════════════════════════════════════════
// Keymap
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::buildKeymap() {
    const ui::AppColours c = surf();
    header("PICO-8 KEYMAP - 50-KEY MATRIX", "", c.accent);

    static const char* kRows[6][8] = {
        { "SHIFT", "ALPHA", "MODE", "SETUP", "F1", "F2", "F3", "F4" },
        { "ON", "AC", "DEL", "EQ", "LEFT", "UP", "DOWN", "RIGHT" },
        { "X", "Y", "TABLE", "GRAPH", "ZOOM", "TRACE", "STEPS", "SOLVE" },
        { "7", "8", "9", "(", ")", "/", "^", "SQRT" },
        { "4", "5", "6", "*", "-", "sin", "cos", "tan" },
        { "1", "2", "3", "+", "+/-", "0", ".", "ENTER" },
    };
    static const char* kMapped[6][8] = {
        { "start", "select", "", "", "", "", "", "" },
        { "", "B", "A", "", "left", "up", "down", "right" },
        { "", "", "", "", "", "", "", "" },
        { "", "", "", "", "", "", "", "" },
        { "", "", "", "", "", "", "", "" },
        { "", "", "", "", "", "", "", "", },
    };

    for (int r = 0; r < 6; ++r) {
        for (int col = 0; col < 8; ++col) {
            const bool mapped = kMapped[r][col][0] != 0;
            const int x = 5 + col * 38;
            const int y = 18 + r * 20;
            panel(_root, x, y, 36, 18, mapped ? c.rowFocus : c.pane,
                  mapped ? c.accent : c.row, 2, true);
            text(_root, x + 2, y + 2, 32, kRows[r][col],
                 mapped ? c.title : c.textDim, ui::fontUiXSmall());
        }
    }

}

// ═══════════════════════════════════════════════════════════════════════════
// Input
// ═══════════════════════════════════════════════════════════════════════════

void GamesApp::handleKey(const KeyEvent& ev) {
    // While a cart runs, the pad drives the VM: PRESS/REPEAT set a bit, RELEASE
    // clears it, so a held d-pad stays held in the core.
    if (_screenKind == Screen::Play && _gbReady) {
        if (ev.code == KeyCode::EXE) {                 // back out, keep the save
            if (ev.action == KeyAction::PRESS) {
                saveGbRam(); _gb.unload(); _gbReady = false; _gbRow = -1;
                _screenKind = Screen::List; rebuild();
            }
            return;
        }
        GbButton b;
        bool mapped = true;
        switch (ev.code) {
            case KeyCode::LEFT:  b = GbButton::Left;   break;
            case KeyCode::RIGHT: b = GbButton::Right;  break;
            case KeyCode::UP:    b = GbButton::Up;     break;
            case KeyCode::DOWN:  b = GbButton::Down;   break;
            case KeyCode::DEL:   b = GbButton::A;      break;
            case KeyCode::AC:    b = GbButton::B;      break;
            case KeyCode::SHIFT: b = GbButton::Start;  break;
            case KeyCode::ALPHA: b = GbButton::Select; break;
            default: mapped = false; break;
        }
        if (mapped) {
            if (ev.action == KeyAction::RELEASE) _gb.setButton(b, false);
            else                                 _gb.setButton(b, true);
            return;
        }
    }
    if (_screenKind == Screen::Play && _p8.ready()) {
        uint8_t bit = 0;
        switch (ev.code) {
            case KeyCode::LEFT:  bit = 0x01; break;
            case KeyCode::RIGHT: bit = 0x02; break;
            case KeyCode::UP:    bit = 0x04; break;
            case KeyCode::DOWN:  bit = 0x08; break;
            case KeyCode::DEL:   bit = 0x10; break;   // O
            case KeyCode::AC:    bit = 0x20; break;   // X
            default: break;
        }
        if (bit) {
            if (ev.action == KeyAction::RELEASE) _p8buttons &= static_cast<uint8_t>(~bit);
            else                                  _p8buttons |= bit;
            _p8.setButtons(_p8buttons);
            return;
        }
    }
    if (ev.code == KeyCode::MODE) { _exit = true; return; }
    if (ev.action != KeyAction::PRESS && ev.action != KeyAction::REPEAT) return;

    const int count = static_cast<int>(_items.size());

    switch (_screenKind) {
        case Screen::Home:
            if (ev.code == KeyCode::UP)   { _tile = (_tile + 2) % 3; rebuild(); return; }
            if (ev.code == KeyCode::DOWN) { _tile = (_tile + 1) % 3; rebuild(); return; }
            if (ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE) {
                if (_tile == 0)      _screenKind = Screen::List;
                else if (_tile == 2) _screenKind = Screen::Settings;
                else                 _screenKind = Screen::Wifi;   // online gate
                rebuild();
                return;
            }
            if (ev.code == KeyCode::AC) { _exit = true; return; }
            return;

        case Screen::List:
            if (ev.code == KeyCode::UP && _row > 0) { --_row; rebuild(); return; }
            if (ev.code == KeyCode::DOWN && _row + 1 < count) { ++_row; rebuild(); return; }
            if (ev.code == KeyCode::F1) { _screenKind = Screen::Storage; _storageIx = _row; _storageArm = -1; rebuild(); return; }
            if ((ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE) && count > 0) {
                _screenKind = Screen::Play; _frames = 0; rebuild(); return;
            }
            if (ev.code == KeyCode::AC || ev.code == KeyCode::BACK) { _screenKind = Screen::Home; rebuild(); return; }
            return;

        case Screen::Play:
            if (ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE || ev.code == KeyCode::MODE) {
                _pauseIx = 0;
                _screenKind = Screen::Pause;
                rebuild();
                return;
            }
            if (ev.code == KeyCode::AC || ev.code == KeyCode::BACK) {
                stopCart(); _p8buttons = 0;
                _screenKind = Screen::List; rebuild(); return;
            }
            return;

        case Screen::Pause:
            if (ev.code == KeyCode::UP)   { _pauseIx = (_pauseIx + 2) % 3; rebuild(); return; }
            if (ev.code == KeyCode::DOWN) { _pauseIx = (_pauseIx + 1) % 3; rebuild(); return; }
            if (ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE) {
                if (_pauseIx == 0)      { _screenKind = Screen::Play; rebuild(); }
                else if (_pauseIx == 1) { _p8.end(); _p8tried = false; _p8row = -1;
                                          _screenKind = Screen::Play; rebuild(); }
                else if (_pauseIx == 2) { _p8.end(); _p8tried = false; _p8row = -1;
                                          _screenKind = Screen::List; rebuild(); }
                return;
            }
            if (ev.code == KeyCode::AC || ev.code == KeyCode::BACK) { _screenKind = Screen::Play; rebuild(); return; }
            return;

        case Screen::Settings:
            if (ev.code == KeyCode::UP && _settingsIx > 0) { --_settingsIx; rebuild(); return; }
            if (ev.code == KeyCode::DOWN && _settingsIx < 3) { ++_settingsIx; rebuild(); return; }
            if (ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE) {
                if (_settingsIx == 0)      { _screenKind = Screen::Wifi; rebuild(); }
                else if (_settingsIx == 1) { _screenKind = Screen::Storage; _storageIx = 0; _storageArm = -1; rebuild(); }
                else if (_settingsIx == 2) { _screenKind = Screen::Keymap; rebuild(); }
                else                       { _aboutOpen = !_aboutOpen; rebuild(); }
                return;
            }
            if (ev.code == KeyCode::AC || ev.code == KeyCode::BACK) { _screenKind = Screen::Home; rebuild(); return; }
            return;

        case Screen::Wifi: {
            const int n = static_cast<int>(net::Wifi::networkCount());
            if (ev.code == KeyCode::UP && _wifiIx > 0) { --_wifiIx; rebuild(); return; }
            if (ev.code == KeyCode::DOWN && _wifiIx + 1 < n) { ++_wifiIx; rebuild(); return; }
            if ((ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE) && n > 0) {
                net::WifiNetwork net;
                if (net::Wifi::networkAt(static_cast<size_t>(_wifiIx), net)) {
                    // Saved networks carry their password; a join is the pair,
                    // never Wifi::disconnect(true) (that clears the whole list).
                    std::printf("[GAMES] wifi: joining %s\n", net.ssid.c_str());
                    net::Wifi::connectAsync(net.ssid, net.pass);
                }
                rebuild();
                return;
            }
            if (ev.code == KeyCode::AC || ev.code == KeyCode::BACK) { _screenKind = Screen::Home; rebuild(); return; }
            return;
        }

        case Screen::Storage: {
            const int n = count;
            if (ev.code == KeyCode::UP && _storageIx > 0) { --_storageIx; _storageArm = -1; rebuild(); return; }
            if (ev.code == KeyCode::DOWN && _storageIx + 1 < n) { ++_storageIx; _storageArm = -1; rebuild(); return; }
            if (ev.code == KeyCode::AC || ev.code == KeyCode::BACK) { _screenKind = Screen::Settings; _storageArm = -1; rebuild(); return; }
            if ((ev.code == KeyCode::ENTER || ev.code == KeyCode::EXE) && n > 0) {
                // The rows are sorted by size, the model is not: resolve the same way
                // buildStorage() does, or the delete hits the wrong file.
                std::vector<size_t> order(_items.size());
                for (size_t i = 0; i < order.size(); ++i) order[i] = i;
                std::sort(order.begin(), order.end(), [this](size_t a, size_t b) {
                    return _items[a].bytes > _items[b].bytes;
                });
                if (_storageIx < static_cast<int>(order.size())) {
                    const size_t target = order[static_cast<size_t>(_storageIx)];
                    if (_storageArm != _storageIx) {
                        _storageArm = _storageIx;
                        std::printf("[GAMES] arm delete: %s\n", _items[target].path.c_str());
                        rebuild();
                    } else {
                        const std::string path = _items[target].path;
                        LittleFS.remove(path.c_str());
                        std::printf("[GAMES] deleted %s\n", path.c_str());
                        _items.erase(_items.begin() + static_cast<long>(target));
                        _storageArm = -1;
                        if (_row >= static_cast<int>(_items.size()) && _row > 0) --_row;
                        rebuild();
                    }
                }
                return;
            }
            return;
        }

        case Screen::Keymap:
            _screenKind = Screen::Settings;
            rebuild();
            return;
    }
}
