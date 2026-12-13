// NumOS device-side expression export.
//
// Drop-in module for AbsolutOS: pure logic, no LVGL, no filesystem, no NVS.
// It turns an authored MathAST tree into the two text formats from
// MATH-OUT-02:
//
//   numast 1  authored tree, 1:1 dump, storage only (Expressions app)
//   numir 2   resolved binary tree, export wire format (host + USB)
//
// Build/test stand-alone with `device/tests/build.sh`; the firmware agent then
// adds these TUs to `src/math` and to each build env's source filter.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

#include "MathAST.h"

namespace numos::expo {

struct Error {
    // MATH-OUT-01 §5.3 / MATH-OUT-02 §3.2 codes.
    std::string code;     // E_EMPTY, E_INCOMPLETE, E_UNSUPPORTED_NODE, ...
    std::string path;     // e.g. "0.1" (child indices from the root)
    std::string message;  // human-readable detail, never parsed
};

struct Result {
    bool ok = false;
    std::string text;  // document including the prefix, no trailing newline
    Error error;
};

struct LoadResult {
    bool ok = false;
    vpam::NodePtr root;  // owned authored tree on success
    Error error;
};

// How a device DEG/RAD mode travels to a target that always evaluates trig in
// radians (Python, Excel, Desmos radians). `numir 2` has no metadata slot, so
// the conversion is expressed in the tree itself:
//
//   forward trig  sin(x)   →  sin((x)*(pi)/(180))
//   inverse trig  asin(x)  →  ((asin(x))*(180))/(pi)
//
// This preserves the numeric value (L1) at the cost of one extra mul/div level
// in the exported tree. Set `convertDegrees = false` to export the authored
// tree untouched and let the user handle units in the target.
enum class AngleUnit { Radians, Degrees };

struct Options {
    AngleUnit angleUnit = AngleUnit::Radians;
    bool convertDegrees = true;
};

// Resolve an authored tree (row semantics per MATH-OUT-01 §6) and serialize it
// as `(numir 2 ...)`. Refuses rather than writing a partial document.
Result exportNumir(const vpam::MathNode& root, Options options = {});


// 1:1 authored-tree dump for the device library. Allows `empty` and `fact`;
// rejects nodes that `numast 1` cannot store.
Result saveNumast(const vpam::MathNode& root);

// Parse `numast 1` back into an authored tree. Rejects unknown versions,
// nodes, wrong arity, depth, and size with a typed code; never returns a
// partially built tree.
LoadResult loadNumast(const std::string& document);

// Limits shared with the protocol. Exposed for tests and the storage layer.
inline constexpr int kMaxDepth = 40;
inline constexpr std::size_t kMaxNumirBytes = 2048;
inline constexpr std::size_t kMaxNumastBytes = 8192;

}  // namespace numos::expo
