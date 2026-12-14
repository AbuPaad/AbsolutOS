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
 * ExpressionsApp.h — saved-expression library + automatic local export.
 *
 * Interaction follows the Grapher app:
 *   · one screen of pill "boxes", one per saved expression, each showing a
 *     live maths preview, plus an "Add expression" pill at the end;
 *   · highlight a box and press EXE to open it fullscreen in the embedded
 *     CalculationApp editor (identical caret behaviour, no second copy);
 *   · leaving the editor (EXE or BACK) saves and immediately queues a numir
 *     export in the local /export folder; there is no separate export key.
 *
 * There is deliberately:
 *   · no rename on the device — names are a PC-side concern (the device only
 *     knows "Expr <id>"); renaming happens in the PC app's history;
 *   · no user-facing USB-Mode toggle — the USB bridge is enabled only while
 *     this app is frontmost and answers a PC PING as "mode=normal" elsewhere,
 *     so no other app can be reached by host file commands;
 *   · no export sheet — saving with EXE always auto-exports locally; the PC
 *     pulls the queued file when the user presses its Scan button.
 *
 * Opening the app shows help screens (Calculus-style, see HelpOverlay in
 * SystemApp) explaining this flow. The exact wording will be replaced by the
 * product owner's text; the pages below are generated from the behaviour of
 * the code itself.
 *
 * Angle mode: in DEG, the exported numir wraps forward trig arguments with
 * (arg*pi/180) and scales inverse-trig results by (180/pi), so a radians-only
 * target reproduces the device value. numast always stores the authored tree.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "../Config.h"
#include <lvgl.h>
#include "../ui/StatusBar.h"
#include "../input/KeyCodes.h"
#include "CalculationApp.h"
#include "ExpressionsStore.h"

class ExpressionsApp {
public:
    ExpressionsApp();
    ~ExpressionsApp();

    void begin();
    void end();
    void load();
    void handleKey(const KeyEvent& ev);

    bool isActive() const { return _screen != nullptr; }

    /// SystemApp may exit the app; true when this app consumed the BACK key.
    bool navigateBack();

    /// True only while the embedded editor is frontmost. SystemApp then leaves
    /// SHIFT/ALPHA to CalculationApp, exactly as for APP_CALCULATION.
    bool editorActive() const {
        return _page == Page::Editor && _overlay == Overlay::None;
    }

private:
    enum class Page : uint8_t { List, Editor };
    enum class Overlay : uint8_t { None, Help };

    static constexpr int SCREEN_W = 320;
    static constexpr int SCREEN_H = SCREEN_HEIGHT;
    static constexpr int BAR_H = ui::StatusBar::HEIGHT;
    static constexpr int HINT_H = 18;
    static constexpr int PILL_H = 30;
    static constexpr int PILL_GAP = 5;
    static constexpr int MAX_ROWS = 3;
    static constexpr int HELP_PAGES = 3;

    // ── LVGL ─────────────────────────────────────────────────────────────
    lv_obj_t* _screen = nullptr;
    ui::StatusBar _statusBar;

    lv_obj_t* _rowObj[MAX_ROWS]{};
    vpam::MathCanvas _rowCanvas[MAX_ROWS];
    lv_obj_t* _rowMeta[MAX_ROWS]{};
    lv_obj_t* _hint = nullptr;

    lv_obj_t* _helpPanel = nullptr;
    lv_obj_t* _helpTitle = nullptr;
    lv_obj_t* _helpBody = nullptr;
    lv_obj_t* _helpHint = nullptr;

    // ── State ────────────────────────────────────────────────────────────
    Page _page = Page::List;
    Overlay _overlay = Overlay::None;
    int _helpPage = 0;

    std::vector<numos::exprs::Entry> _entries;
    int _sel = 0;   // 0..size(), where size() is the "Add expression" pill
    int _top = 0;
    bool _deleteArmed = false;

    CalculationApp _editor;
    uint16_t _entryId = 0;      // 0 = unsaved new expression
    std::string _entryName;     // device-side label ("Expr <id>"); "" = new

    vpam::NodePtr _rowTrees[MAX_ROWS];

    // ── List ─────────────────────────────────────────────────────────────
    void createUI();
    void reloadEntries();
    void clampSelection();
    void rebuildRows();
    void updateSelection();
    void updateHint();
    int totalRows() const { return static_cast<int>(_entries.size()) + 1; }

    void openSelected();
    void newExpression();
    void deleteSelected();

    // ── Editor ───────────────────────────────────────────────────────────
    void leaveToList();
    /// Save then auto-export (best effort) then return to the list. Save must
    /// succeed to leave; an export refusal is surfaced but does not trap the
    /// user (an expression may hold nodes that are storable, not exportable).
    void leaveEditor();
    bool saveEditor(std::string* errorOut = nullptr);
    bool exportEditorLocally(std::string* errorOut);
    std::string editorTitle() const;
    void showToast(const std::string& message, bool isError);

    // ── Help ─────────────────────────────────────────────────────────────
    void openHelp();
    void closeHelp();
    void refreshHelp();

    // ── Key handling ─────────────────────────────────────────────────────
    void handleListKey(const KeyEvent& ev);
    void handleEditorKey(const KeyEvent& ev);
    void handleHelpKey(const KeyEvent& ev);
};
