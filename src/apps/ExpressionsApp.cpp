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
 * ExpressionsApp.cpp — Grapher-style expression boxes, embedded editor,
 * save+auto-export on EXE, help screens on open.
 *
 * Keys:
 *   Help    EXE/DOWN next page (EXE closes on the last), BACK close
 *   List    UP/DOWN move box · EXE open · DEL twice delete · MODE exits
 *   Editor  EXE / BACK save + auto-export locally + back
 *           (EQUAL/COMMA blocked: they can never be stored)
 */

#include "ExpressionsApp.h"

#include <cstdio>
#include <cstring>

#include "../math/AngleModeRuntime.h"
#include "../math/expr_export.h"
#include "../hal/UsbFsBridge.h"
#include "../ui/HelpOverlay.h"

namespace {

constexpr uint32_t COL_BG = 0xFFFFFF;
constexpr uint32_t COL_TEXT = 0x1A1A1A;
constexpr uint32_t COL_SEL = 0xE3F2FD;
constexpr uint32_t COL_ROW = 0xFFFFFF;
constexpr uint32_t COL_BORDER = 0xC8C8C8;
constexpr uint32_t COL_HINT = 0x707070;
constexpr uint32_t COL_ERR = 0xC62828;

void stylePill(lv_obj_t* obj) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(COL_ROW), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, lv_color_hex(COL_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

void styleCard(lv_obj_t* obj) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(COL_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, lv_color_hex(0x9E9E9E), LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 8, LV_PART_MAIN);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

// Help copy generated from the implemented behaviour. The product owner will
// supply the final wording; keep lines short (320 px wide, montserrat_12).
constexpr int kHelpPageCount = 4;
const char* kHelpTitles[kHelpPageCount] = {
    "Expressions",
    "Making one",
    "Sending to a PC",
    "USE",
};
const char* kHelpBodies[kHelpPageCount] = {
    "Save maths expressions\n"
    "on this calculator.\n"
    "\n"
    "The boxes are your saved\n"
    "expressions.\n"
    "\n"
    "The last box adds one.",
    "Highlight a box, press EXE.\n"
    "It opens full screen.\n"
    "Type with the normal keys.\n"
    "\n"
    "EXE   save + go back\n"
    "BACK  save + go back\n"
    "Leaving exports it.\n"
    "DEL twice  delete",
    "USB is always listening.\n"
    "No mode to turn on.\n"
    "\n"
    "1. Plug in the cable.\n"
    "2. Open NumOS Sync.\n"
    "3. Press Scan there.\n"
    "4. Copy from the preview.",
    "UP/DOWN   pick a box\n"
    "EXE       open, or save\n"
    "BACK      save and go back\n"
    "DEL twice delete\n"
    "MODE      leave the app\n"
    "Names are edited on the PC.\n"
    "DEG is converted for the PC.",
};

}  // namespace

// ════════════════════════════════════════════════════════════════════════════
// Lifecycle
// ════════════════════════════════════════════════════════════════════════════

ExpressionsApp::ExpressionsApp() = default;

ExpressionsApp::~ExpressionsApp() { end(); }

void ExpressionsApp::begin() {
    if (_screen) return;
    createUI();
    reloadEntries();
    rebuildRows();
    updateHint();
    // The export/sync bridge is only exposed while this app owns the screen.
    usb::UsbFsBridge::setActive(true);
}

void ExpressionsApp::end() {
    // Leaving the app closes the host-facing sync surface with it.
    usb::UsbFsBridge::setActive(false);
    _editor.end();
    for (int i = 0; i < MAX_ROWS; ++i) {
        _rowTrees[i].reset();
        _rowObj[i] = nullptr;
        _rowMeta[i] = nullptr;
    }
    if (_screen) {
        lv_obj_delete(_screen);
        _screen = nullptr;
        _hint = nullptr;
        _helpPanel = nullptr;
        _helpTitle = nullptr;
        _helpBody = nullptr;
        _helpHint = nullptr;
    }
    _statusBar.resetPointers();
    _entries.clear();
    _page = Page::List;
    _overlay = Overlay::None;
}

void ExpressionsApp::load() {
    if (!_screen) begin();
    lv_screen_load_anim(_screen, LV_SCREEN_LOAD_ANIM_FADE_IN, 150, 0, false);
    _page = Page::List;
    reloadEntries();
    clampSelection();
    rebuildRows();
    updateHint();
    _statusBar.update();
    openHelp();
}

// ════════════════════════════════════════════════════════════════════════════
// UI construction (Grapher-style pills)
// ════════════════════════════════════════════════════════════════════════════

void ExpressionsApp::createUI() {
    _screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(_screen, lv_color_hex(COL_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(_screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(_screen, LV_OBJ_FLAG_SCROLLABLE);

    _statusBar.create(_screen);
    _statusBar.setTitle("Expressions");
    _statusBar.setBatteryLevel(100);

    const int x = 8;
    const int w = SCREEN_W - 16;
    const int y0 = BAR_H + 4;
    for (int i = 0; i < MAX_ROWS; ++i) {
        lv_obj_t* pill = lv_obj_create(_screen);
        stylePill(pill);
        lv_obj_set_pos(pill, x, y0 + i * (PILL_H + PILL_GAP));
        lv_obj_set_size(pill, w, PILL_H);

        _rowCanvas[i].create(pill);
        lv_obj_set_style_bg_opa(_rowCanvas[i].obj(), LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(_rowCanvas[i].obj(), 0, LV_PART_MAIN);
        lv_obj_set_size(_rowCanvas[i].obj(), w - 70, PILL_H - 6);
        lv_obj_align(_rowCanvas[i].obj(), LV_ALIGN_LEFT_MID, 6, 0);

        _rowMeta[i] = lv_label_create(pill);
        lv_obj_set_style_text_font(_rowMeta[i], &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(_rowMeta[i], lv_color_hex(COL_HINT), LV_PART_MAIN);
        lv_obj_align(_rowMeta[i], LV_ALIGN_RIGHT_MID, -6, 0);

        _rowObj[i] = pill;
    }

    // Consistent with the other apps: the "?" signpost sits on the screen and
    // teaches that SHIFT+8 opens the key map. Bottom-left, per the product
    // owner; the key hint text starts to its right.
    ui::HelpChip::create(_screen, 4, SCREEN_H - 18);

    _hint = lv_label_create(_screen);
    lv_obj_set_style_text_font(_hint, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(_hint, lv_color_hex(COL_HINT), LV_PART_MAIN);
    lv_obj_set_width(_hint, SCREEN_W - 28);
    lv_label_set_long_mode(_hint, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(_hint, 24, SCREEN_H - HINT_H);

    // ── Help panel (full-width card under the bar) ──
    _helpPanel = lv_obj_create(_screen);
    styleCard(_helpPanel);
    lv_obj_set_pos(_helpPanel, 6, BAR_H + 1);
    lv_obj_set_size(_helpPanel, SCREEN_W - 12, SCREEN_H - BAR_H - 1);
    lv_obj_add_flag(_helpPanel, LV_OBJ_FLAG_HIDDEN);

    _helpTitle = lv_label_create(_helpPanel);
    lv_obj_set_style_text_font(_helpTitle, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(_helpTitle, lv_color_hex(COL_TEXT), LV_PART_MAIN);
    lv_obj_align(_helpTitle, LV_ALIGN_TOP_LEFT, 0, 0);

    _helpBody = lv_label_create(_helpPanel);
    lv_obj_set_style_text_font(_helpBody, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(_helpBody, lv_color_hex(COL_TEXT), LV_PART_MAIN);
    lv_obj_align(_helpBody, LV_ALIGN_TOP_LEFT, 0, 18);

    _helpHint = lv_label_create(_helpPanel);
    lv_obj_set_style_text_font(_helpHint, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(_helpHint, lv_color_hex(COL_HINT), LV_PART_MAIN);
    lv_obj_align(_helpHint, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

// ════════════════════════════════════════════════════════════════════════════
// List
// ════════════════════════════════════════════════════════════════════════════

void ExpressionsApp::reloadEntries() {
    _entries = numos::exprs::list();
    clampSelection();
}

void ExpressionsApp::clampSelection() {
    const int total = totalRows();
    if (_sel < 0) _sel = 0;
    if (_sel >= total) _sel = total - 1;
    if (_sel < _top) _top = _sel;
    if (_sel >= _top + MAX_ROWS) _top = _sel - MAX_ROWS + 1;
    const int maxTop = total > MAX_ROWS ? total - MAX_ROWS : 0;
    if (_top < 0) _top = 0;
    if (_top > maxTop) _top = maxTop;
}

void ExpressionsApp::rebuildRows() {
    const int n = static_cast<int>(_entries.size());
    for (int i = 0; i < MAX_ROWS; ++i) {
        const int index = _top + i;
        lv_obj_t* pill = _rowObj[i];
        if (index >= totalRows()) {
            lv_obj_add_flag(pill, LV_OBJ_FLAG_HIDDEN);
            _rowTrees[i].reset();
            continue;
        }
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t* canvas = _rowCanvas[i].obj();

        if (index == n) {
            // "Add expression" pill.
            _rowTrees[i].reset();
            lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(_rowMeta[i], "");
            lv_obj_t* label = nullptr;
            // Reuse the meta label slot? No: place a centred label once.
            // (Created lazily and stored in the meta slot's sibling via user data
            // is overkill; simpler: meta label carries the text, right-aligned.)
            label = _rowMeta[i];
            lv_obj_set_style_text_font(label, &lv_font_montserrat_14, LV_PART_MAIN);
            lv_obj_set_style_text_color(label, lv_color_hex(COL_HINT), LV_PART_MAIN);
            lv_label_set_text(label, "Add expression");
            lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
        } else {
            const auto& e = _entries[static_cast<size_t>(index)];
            lv_obj_remove_flag(canvas, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_font(_rowMeta[i], &lv_font_montserrat_10, LV_PART_MAIN);
            lv_obj_set_style_text_color(_rowMeta[i], lv_color_hex(COL_HINT), LV_PART_MAIN);
            lv_label_set_text_fmt(_rowMeta[i], "%s%u", e.corrupt ? "! #" : "#",
                                  static_cast<unsigned>(e.id));
            lv_obj_align(_rowMeta[i], LV_ALIGN_RIGHT_MID, -6, 0);

            if (e.corrupt) {
                _rowTrees[i].reset();
                _rowCanvas[i].setExpression(nullptr, nullptr);
            } else {
                numos::exprs::Entry meta;
                vpam::NodePtr tree;
                if (numos::exprs::load(e.id, tree, meta) && tree) {
                    _rowTrees[i] = std::move(tree);
                    vpam::NodeRow* row =
                        static_cast<vpam::NodeRow*>(_rowTrees[i].get());
                    _rowCanvas[i].setExpression(row, nullptr);
                } else {
                    _rowTrees[i].reset();
                    _rowCanvas[i].setExpression(nullptr, nullptr);
                }
            }
        }
    }
    updateSelection();
}

void ExpressionsApp::updateSelection() {
    for (int i = 0; i < MAX_ROWS; ++i) {
        const bool selected = (_top + i) == _sel;
        lv_obj_set_style_bg_color(_rowObj[i],
                                  lv_color_hex(selected ? COL_SEL : COL_ROW), LV_PART_MAIN);
        lv_obj_set_style_border_color(
            _rowObj[i], lv_color_hex(selected ? 0x90CAF9 : COL_BORDER), LV_PART_MAIN);
    }
}

void ExpressionsApp::updateHint() {
    if (!_hint) return;
    if (_deleteArmed) {
        lv_label_set_text(_hint, "Press DEL again to delete");
        lv_obj_set_style_text_color(_hint, lv_color_hex(COL_ERR), LV_PART_MAIN);
    } else {
        lv_label_set_text(_hint, "UP/DOWN box  EXE open  DEL delete");
        lv_obj_set_style_text_color(_hint, lv_color_hex(COL_HINT), LV_PART_MAIN);
    }
}

// ════════════════════════════════════════════════════════════════════════════
// Open / delete
// ════════════════════════════════════════════════════════════════════════════

std::string ExpressionsApp::editorTitle() const {
    if (_entryId != 0) {
        return _entryName.empty() ? ("Expr " + std::to_string(_entryId)) : _entryName;
    }
    return "New expression";
}

void ExpressionsApp::openSelected() {
    const int n = static_cast<int>(_entries.size());
    if (_sel == n) {
        newExpression();
        return;
    }
    if (_sel < 0 || _sel >= n) return;
    const uint16_t id = _entries[static_cast<size_t>(_sel)].id;

    numos::exprs::Entry meta;
    vpam::NodePtr tree;
    if (!numos::exprs::load(id, tree, meta)) {
        lv_label_set_text_fmt(_hint, "Cannot open #%u: %s", static_cast<unsigned>(id),
                              meta.error.c_str());
        lv_obj_set_style_text_color(_hint, lv_color_hex(COL_ERR), LV_PART_MAIN);
        return;
    }
    _entryId = id;
    _entryName = meta.name;
    _editor.setScreenTitle(editorTitle());
    _editor.load();
    _editor.adoptExpression(std::move(tree));
    _page = Page::Editor;
    _deleteArmed = false;
}

void ExpressionsApp::newExpression() {
    _entryId = 0;
    _entryName.clear();
    _editor.setScreenTitle(editorTitle());
    _editor.load();
    _editor.adoptExpression(nullptr);  // resetExpression()
    _page = Page::Editor;
    _deleteArmed = false;
}

void ExpressionsApp::deleteSelected() {
    const int n = static_cast<int>(_entries.size());
    if (_sel < 0 || _sel >= n) return;
    const uint16_t id = _entries[static_cast<size_t>(_sel)].id;
    numos::exprs::remove(id);
    if (_entryId == id) {
        _entryId = 0;
        _entryName.clear();
    }
    reloadEntries();
    rebuildRows();
    updateHint();
}

// ════════════════════════════════════════════════════════════════════════════
// Editor: save (BACK) and save+export (EXE)
// ════════════════════════════════════════════════════════════════════════════

bool ExpressionsApp::saveEditor(std::string* errorOut) {
    const vpam::MathNode* root = _editor.rootNode();
    if (!root) return true;

    std::string error;
    if (_entryId == 0) {
        const uint16_t id = numos::exprs::create(*root, _entryName, error);
        if (id == 0) {
            if (errorOut) *errorOut = error;
            return false;
        }
        _entryId = id;
        if (_entryName.empty()) _entryName = "Expr " + std::to_string(id);
        _editor.setScreenTitle(_entryName);
        return true;
    }
    if (!numos::exprs::save(_entryId, *root, _entryName, error)) {
        if (errorOut) *errorOut = error;
        return false;
    }
    return true;
}

bool ExpressionsApp::exportEditorLocally(std::string* errorOut) {
    const vpam::MathNode* root = _editor.rootNode();
    if (!root) {
        *errorOut = "E_EMPTY";
        return false;
    }
    numos::expo::Options opts;
    opts.angleUnit = numos::angleModeIsDeg() ? numos::expo::AngleUnit::Degrees
                                             : numos::expo::AngleUnit::Radians;
    opts.convertDegrees = numos::exprs::angleConvert();
    const numos::expo::Result r = numos::expo::exportNumir(*root, opts);
    if (!r.ok) {
        *errorOut = r.error.code;
        if (!r.error.path.empty()) *errorOut += " @" + r.error.path;
        return false;
    }
    std::string error;
    const uint32_t seq = numos::exprs::writeExport(r.text, editorTitle(), error);
    if (seq == 0) {
        *errorOut = error.empty() ? std::string("E_IO") : error;
        return false;
    }
    return true;
}

void ExpressionsApp::leaveToList() {
    _page = Page::List;
    lv_screen_load_anim(_screen, LV_SCREEN_LOAD_ANIM_FADE_IN, 150, 0, false);
    reloadEntries();
    for (int i = 0; i < static_cast<int>(_entries.size()); ++i) {
        if (_entries[static_cast<size_t>(i)].id == _entryId) {
            _sel = i;
            break;
        }
    }
    clampSelection();
    rebuildRows();
    updateHint();
    _statusBar.update();
}

void ExpressionsApp::showToast(const std::string& message, bool isError) {
    lv_obj_t* toast = lv_label_create(lv_screen_active());
    lv_label_set_text(toast, message.c_str());
    lv_obj_set_style_text_font(toast, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(toast,
                                lv_color_hex(isError ? COL_ERR : 0x2E7D32), LV_PART_MAIN);
    lv_obj_set_style_bg_color(toast, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(toast, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(toast, 4, LV_PART_MAIN);
    lv_obj_align(toast, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_timer_create(
        [](lv_timer_t* t) {
            lv_obj_delete(static_cast<lv_obj_t*>(lv_timer_get_user_data(t)));
            lv_timer_delete(t);
        },
        2200, toast);
}

// ════════════════════════════════════════════════════════════════════════════
// Help
// ════════════════════════════════════════════════════════════════════════════

void ExpressionsApp::openHelp() {
    _overlay = Overlay::Help;
    _helpPage = 0;
    refreshHelp();
    lv_obj_remove_flag(_helpPanel, LV_OBJ_FLAG_HIDDEN);
}

void ExpressionsApp::closeHelp() {
    _overlay = Overlay::None;
    lv_obj_add_flag(_helpPanel, LV_OBJ_FLAG_HIDDEN);
}

void ExpressionsApp::refreshHelp() {
    if (_helpPage < 0) _helpPage = 0;
    if (_helpPage >= kHelpPageCount) _helpPage = kHelpPageCount - 1;
    lv_label_set_text_fmt(_helpTitle, "%s  (%d/%d)", kHelpTitles[_helpPage],
                          _helpPage + 1, kHelpPageCount);
    lv_label_set_text(_helpBody, kHelpBodies[_helpPage]);
    lv_label_set_text(_helpHint,
                      _helpPage + 1 < kHelpPageCount ? "EXE next  BACK close"
                                                     : "EXE close  BACK close");
}

// ════════════════════════════════════════════════════════════════════════════
// Keys
// ════════════════════════════════════════════════════════════════════════════

void ExpressionsApp::handleKey(const KeyEvent& ev) {
    if (_overlay == Overlay::Help) {
        handleHelpKey(ev);
        return;
    }
    if (ev.action != KeyAction::PRESS && ev.action != KeyAction::REPEAT) return;
    if (_page == Page::Editor) {
        handleEditorKey(ev);
        return;
    }
    handleListKey(ev);
}

void ExpressionsApp::handleHelpKey(const KeyEvent& ev) {
    if (ev.action != KeyAction::PRESS && ev.action != KeyAction::REPEAT) return;
    switch (ev.code) {
        case KeyCode::EXE:
        case KeyCode::ENTER:
        case KeyCode::DOWN:
            if (_helpPage + 1 < kHelpPageCount) {
                ++_helpPage;
                refreshHelp();
            } else {
                closeHelp();
            }
            break;
        case KeyCode::BACK:
            closeHelp();
            break;
        default:
            break;
    }
}

void ExpressionsApp::handleListKey(const KeyEvent& ev) {
    switch (ev.code) {
        case KeyCode::UP:
            _deleteArmed = false;
            --_sel;
            clampSelection();
            rebuildRows();
            updateHint();
            break;
        case KeyCode::DOWN:
            _deleteArmed = false;
            ++_sel;
            clampSelection();
            rebuildRows();
            updateHint();
            break;
        case KeyCode::EXE:
        case KeyCode::ENTER:
            _deleteArmed = false;
            openSelected();
            break;
        case KeyCode::DEL:
            if (_deleteArmed) {
                _deleteArmed = false;
                deleteSelected();
            } else {
                _deleteArmed = true;
                updateHint();
            }
            break;
        default:
            _deleteArmed = false;
            break;
    }
    _statusBar.update();
}

// ════════════════════════════════════════════════════════════════════════════
// leaveEditor() — the single editor-exit path: save, auto-export, go back.
//
// Export is automatic on every exit (EXE, BACK, SystemApp BACK). Save gates
// the exit; export is best effort so an expression holding a storable but
// non-exportable node (e.g. factorial) never traps the user. A refusal writes
// nothing to /export and shows the typed code.
// ════════════════════════════════════════════════════════════════════════════

void ExpressionsApp::leaveEditor() {
    std::string error;
    if (!saveEditor(&error)) {
        showToast("Save refused: " + error, true);
        return;
    }
    if (!exportEditorLocally(&error)) {
        showToast("Export refused: " + error, true);
    }
    leaveToList();
}

void ExpressionsApp::handleEditorKey(const KeyEvent& ev) {
    switch (ev.code) {
        case KeyCode::EXE:
        case KeyCode::ENTER:
        case KeyCode::BACK:
            leaveEditor();
            return;
        case KeyCode::EQUAL:
        case KeyCode::COMMA:
            // Relations and ',' variables can never be stored or exported.
            return;
        default:
            break;
    }
    _editor.handleKey(ev);
}

bool ExpressionsApp::navigateBack() {
    if (_overlay == Overlay::Help) {
        closeHelp();
        return true;
    }
    if (_page == Page::Editor) {
        leaveEditor();
        return true;
    }
    return false;
}
