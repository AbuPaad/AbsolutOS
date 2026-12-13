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
 * ExpressionsStore.h — persistence for the Expressions app.
 *
 * Two disjoint areas, no AST logic (that lives in math/expr_export):
 *
 *   /exprs/<id>.numast   authored tree, numast 1, trailing LF
 *   /exprs/<id>.name     display name, UTF-8, no newlines, <= 48 bytes
 *   /exprs/.next         next id (monotonic, never reused)
 *
 *   /export/e<seq>.numir resolved numir 2 document, trailing LF
 *   /export/e<seq>.name  optional name for the EXPORTS line
 *   /export/.seq         next seq (monotonic)
 *
 * Save is not atomic on this core: LittleFS::rename() refuses when the target
 * exists (see AiClient / Portal), so every write is tmp + rename + direct-write
 * fallback. Names are written last.
 *
 * No pruning in v1; the library is user-managed.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "../math/MathAST.h"

namespace numos::exprs {

struct Entry {
    uint16_t id = 0;
    std::string name;
    bool corrupt = false;
    std::string error;  ///< typed code when corrupt (E_CORRUPT, E_DEPTH, ...)
};

/// Create /exprs and /export if missing.
void ensureDirs();

/// All stored expressions, newest (highest id) first.
std::vector<Entry> list();

/// Read one entry's raw document. False if missing or unreadable.
bool readDoc(uint16_t id, std::string& out);

/// Load one entry into an authored tree. On failure `root` stays null and
/// `error` carries the typed code plus message.
bool load(uint16_t id, vpam::NodePtr& root, Entry& meta);

/// Persist an authored tree under an existing id (save/overwrite).
bool save(uint16_t id, const vpam::MathNode& root, const std::string& name,
          std::string& error);

/// Persist a new expression and return its id (0 on failure).
uint16_t create(const vpam::MathNode& root, const std::string& name,
                std::string& error);

bool rename(uint16_t id, const std::string& name);
bool remove(uint16_t id);

/// Queue an export document. Returns the seq used (0 on failure). `name` may be
/// empty; the host then sees `-`.
uint32_t writeExport(const std::string& document, const std::string& name,
                     std::string& error);

/// Angle-conversion preference (device DEG → radians in the exported tree).
bool angleConvert();
void setAngleConvert(bool on);

/// Sanitize a display name: no control chars, no '/', trimmed, <= 48 bytes.
std::string sanitizeName(const std::string& raw);

}  // namespace numos::exprs
