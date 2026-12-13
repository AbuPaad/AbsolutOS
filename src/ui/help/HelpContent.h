/*
 * NumOS — HelpContent.h
 * Copyright (C) 2026 Juan Ramon
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The per-app key table behind the help overlay.
 *
 * The bottom hint bar and the Calculus tab strip used to document the controls;
 * both are gone. This table is now the only place a user can learn what a screen
 * accepts, so it is data, not a drawing: one row per key, key first.
 *
 * Keys are written as they are printed on the shell: SHIFT and ALPHA as words,
 * the rest as the glyph the main face can draw. No LV_SYMBOL_* anywhere in here.
 */

#pragma once

namespace ui {
namespace help {

struct Row {
    const char* keys;   // "SHIFT+EXE"
    const char* what;   // "switch d/dx <-> integral"
};

// ── Calculus ────────────────────────────────────────────────────────────────
static const Row kCalculus[] = {
    { "0-9 . x + -",       "type the function f(x)" },
    { "EXE",               "differentiate / integrate" },
    { "F1 / F2",           "switch derivative / integral" },
    { "UP",                "focus the mode tabs" },
    { "LEFT / RIGHT",      "choose a mode while focused" },
    { "AC",                "clear the entry / back" },
    { "SHIFT+7",           "open the toolbox" },
    { "SHIFT+8",           "this screen" },
};

// ── Grapher ─────────────────────────────────────────────────────────────────
static const Row kGrapher[] = {
    { "arrows",            "move focus between rows and tabs" },
    { "EXE",               "open the editor for the selected function" },
    { "GRAPH",             "draw the plot" },
    { "TABLE",             "value table for the selected function" },
    { "ENTER (graph)",     "calculate menu: root, min, max, integral, tangent" },
    { "AC",                "close the editor / reset the view" },
    { "SHIFT+7",           "open the toolbox" },
    { "SHIFT+8",           "this screen" },
};

// ── Equations ───────────────────────────────────────────────────────────────
static const Row kEquations[] = {
    { "UP / DOWN",         "move between entries" },
    { "EXE",               "edit an entry / choose a template" },
    { "DEL",               "remove the focused entry" },
    { "=",                 "insert the equality sign" },
    { "VAR",               "insert x / y / z" },
    { "BACK",              "cancel the editor / go back" },
    { "SHIFT+7",           "open the toolbox" },
    { "SHIFT+8",           "this screen" },
};

// ── Calculation ─────────────────────────────────────────────────────────────
static const Row kCalculation[] = {
    { "0-9 . + - * /",     "enter an expression" },
    { "EXE",               "evaluate" },
    { "DEL",               "delete one character" },
    { "AC",                "clear" },
    { "SHIFT+7",           "open the toolbox" },
    { "SHIFT+8",           "this screen" },
};

// ── Launcher ────────────────────────────────────────────────────────────────
static const Row kLauncher[] = {
    { "arrows",            "move between apps" },
    { "EXE",               "open the app" },
    { "SHIFT+8",           "this screen" },
};

// ── fallback for every other app ────────────────────────────────────────────
static const Row kGeneric[] = {
    { "arrows",            "move / change selection" },
    { "EXE",               "confirm" },
    { "AC",                "back one level" },
    { "SHIFT+8",           "this screen" },
};

struct Page {
    const char* title;
    const Row*  rows;
    int         count;
};

inline Page page(int appId) {
    switch (appId) {
        case 0:  return { "Calculation", kCalculation, (int)(sizeof(kCalculation) / sizeof(Row)) };
        case 1:  return { "Grapher",     kGrapher,     (int)(sizeof(kGrapher)     / sizeof(Row)) };
        case 2:  return { "Equations",   kEquations,   (int)(sizeof(kEquations)   / sizeof(Row)) };
        case 3:  return { "Calculus",    kCalculus,    (int)(sizeof(kCalculus)    / sizeof(Row)) };
        case -1: return { "Launcher",    kLauncher,    (int)(sizeof(kLauncher)    / sizeof(Row)) };
        default: return { "Help",        kGeneric,     (int)(sizeof(kGeneric)     / sizeof(Row)) };
    }
}

} // namespace help
} // namespace ui
