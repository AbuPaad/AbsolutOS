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
 * ExpressionsStore.cpp — /exprs and /export file handling.
 *
 * Plain LittleFS text files on both builds (hal/FileSystem.h provides the
 * LittleFSClass shim outside Arduino). Counters live in hidden files so the
 * emulator needs no Preferences and a device FS wipe resets them cleanly.
 */

#include "ExpressionsStore.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef ARDUINO
#include "hal/DeviceFs.h"
#include "hal/DeviceFs.h"
#include <Preferences.h>
#else
#include "../hal/FileSystem.h"
#endif
#include "../math/expr_export.h"

namespace numos::exprs {
namespace {

constexpr const char* kExprDir = "/exprs";
constexpr const char* kExportDir = "/export";
constexpr const char* kIdCounter = "/exprs/.next";
constexpr const char* kSeqCounter = "/export/.seq";
constexpr const char* kAngleFile = "/exprs/.angle";
constexpr const char* kTmp = "/.tmp";
constexpr size_t kMaxNameBytes = 48;

bool readFile(const std::string& path, std::string& out) {
    File f = LittleFS.open(path.c_str(), "r");
    if (!f || f.isDirectory()) return false;
    out.clear();
    out.reserve(static_cast<size_t>(f.size()));
    uint8_t buf[128];
    int n;
    while ((n = static_cast<int>(f.read(buf, sizeof(buf)))) > 0)
        out.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
    f.close();
    return true;
}

bool writeDirect(const std::string& path, const std::string& data) {
    File f = LittleFS.open(path.c_str(), "w");
    if (!f) return false;
    size_t wrote = data.empty()
                       ? 0
                       : f.write(reinterpret_cast<const uint8_t*>(data.data()), data.size());
    f.close();
    return wrote == data.size();
}

/// tmp + rename, falling back to a direct write (LittleFS rename does not
/// reliably replace an existing destination).
bool writeFile(const std::string& path, const std::string& data) {
    std::string tmp = path + ".tmp";
    if (!writeDirect(tmp, data)) return writeDirect(path, data);
    if (LittleFS.rename(tmp.c_str(), path.c_str())) return true;
    const bool ok = writeDirect(path, data);
    LittleFS.remove(tmp.c_str());
    return ok;
}

uint32_t readCounter(const char* path, const char* key, uint32_t fallback) {
    std::string text;
    if (!readFile(path, text)) return fallback;
    // Optional "<key>=<n>" or a bare integer.
    const std::string k = std::string(key) + "=";
    size_t pos = text.find(k);
    if (pos != std::string::npos) {
        pos += k.size();
    } else {
        pos = 0;
    }
    const unsigned long v = std::strtoul(text.c_str() + pos, nullptr, 10);
    return v == 0 ? fallback : static_cast<uint32_t>(v);
}

bool writeCounter(const char* path, const char* key, uint32_t value) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%s=%u\n", key, static_cast<unsigned>(value));
    return writeFile(path, buf);
}

/// Export sequence (uint32, monotonic, never reused). On device the source
/// of truth is NVS namespace "exp", key "seq", so a LittleFS format cannot
/// reset it; the counter file is only a one-time seed/mirror. The native
/// build has no Preferences and uses the counter file alone.
uint32_t readSeq() {
#ifdef ARDUINO
    Preferences prefs;
    if (prefs.begin("exp", true)) {
        const uint32_t v = prefs.getUInt("seq", 0);
        prefs.end();
        if (v != 0) return v;
    }
#endif
    return readCounter(kSeqCounter, "seq", 1);
}

bool writeSeq(uint32_t value) {
#ifdef ARDUINO
    Preferences prefs;
    if (!prefs.begin("exp", false)) return false;
    const bool ok = prefs.putUInt("seq", value) != 0;
    prefs.end();
    if (ok) writeCounter(kSeqCounter, "seq", value);
    return ok;
#else
    return writeCounter(kSeqCounter, "seq", value);
#endif
}

std::string namePath(uint16_t id) {
    return std::string(kExprDir) + "/" + std::to_string(id) + ".name";
}

std::string docPath(uint16_t id) {
    return std::string(kExprDir) + "/" + std::to_string(id) + ".numast";
}

/// Parse "<digits>.numast" / "e<digits>.numir". Returns false otherwise.
bool parseStem(const std::string& filename, const char* suffix, uint32_t& out) {
    const std::string suf(suffix);
    if (filename.size() <= suf.size()) return false;
    if (filename.compare(filename.size() - suf.size(), suf.size(), suf) != 0) return false;
    std::string stem = filename.substr(0, filename.size() - suf.size());
    if (!stem.empty() && stem[0] == 'e') stem.erase(0, 1);
    if (stem.empty()) return false;
    for (char c : stem) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    out = static_cast<uint32_t>(std::strtoul(stem.c_str(), nullptr, 10));
    return out != 0;
}

std::vector<std::string> dirFiles(const char* dirPath) {
    std::vector<std::string> names;
    File d = LittleFS.open(dirPath, "r");
    if (!d || !d.isDirectory()) return names;
    File f = d.openNextFile();
    while (f) {
        if (!f.isDirectory()) names.emplace_back(f.name());
        f.close();
        f = d.openNextFile();
    }
    d.close();
    return names;
}

std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

/// Keep the newest kMaxExports /export documents so LittleFS cannot fill.
/// Sequence is monotonic across boots, so "newest" is "highest seq".
void pruneExports() {
    constexpr size_t kMaxExports = 32;
    std::vector<uint32_t> seqs;
    for (const std::string& path : dirFiles(kExportDir)) {
        uint32_t seq = 0;
        if (parseStem(baseName(path), ".numir", seq)) seqs.push_back(seq);
    }
    if (seqs.size() <= kMaxExports) return;
    std::sort(seqs.begin(), seqs.end());  // ascending
    const size_t drop = seqs.size() - kMaxExports;
    for (size_t i = 0; i < drop; ++i) {
        const std::string stem = std::string(kExportDir) + "/e" + std::to_string(seqs[i]);
        LittleFS.remove((stem + ".numir").c_str());
        LittleFS.remove((stem + ".name").c_str());
    }
}

}  // namespace

void ensureDirs() {
    if (!LittleFS.exists(kExprDir)) LittleFS.mkdir(kExprDir);
    if (!LittleFS.exists(kExportDir)) LittleFS.mkdir(kExportDir);
}

std::string sanitizeName(const std::string& raw) {
    std::string out;
    out.reserve(std::min<size_t>(raw.size(), kMaxNameBytes));
    bool lastSpace = true;  // trims leading spaces
    for (char ch : raw) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F || ch == '/') continue;
        if (ch == ' ') {
            if (lastSpace) continue;
            lastSpace = true;
        } else {
            lastSpace = false;
        }
        if (out.size() + 1 > kMaxNameBytes) break;
        out.push_back(ch);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::vector<Entry> list() {
    ensureDirs();
    std::vector<Entry> entries;
    for (const std::string& path : dirFiles(kExprDir)) {
        const std::string file = baseName(path);
        uint32_t id = 0;
        if (!parseStem(file, ".numast", id) || id > 0xFFFF) continue;
        Entry e;
        e.id = static_cast<uint16_t>(id);

        std::string name;
        if (readFile(namePath(e.id), name)) {
            e.name = sanitizeName(name);
        }
        if (e.name.empty()) e.name = "Expr " + std::to_string(e.id);

        // Cheap validity probe: version prefix only; full parse happens on open.
        // NOTE: dirFiles() returns bare names, so re-open through the full path.
        std::string doc;
        if (!readFile(docPath(e.id), doc)) {
            e.corrupt = true;
            e.error = "E_CORRUPT";
        } else if (doc.rfind("(numast 1", 0) != 0) {
            e.corrupt = true;
            e.error = "E_VERSION";
        }
        entries.push_back(std::move(e));
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.id > b.id; });
    return entries;
}

bool readDoc(uint16_t id, std::string& out) { return readFile(docPath(id), out); }

bool load(uint16_t id, vpam::NodePtr& root, Entry& meta) {
    root.reset();
    meta.id = id;
    std::string doc;
    if (!readDoc(id, doc)) {
        meta.error = "E_CORRUPT";
        return false;
    }
    expo::LoadResult r = expo::loadNumast(doc);
    if (!r.ok) {
        meta.corrupt = true;
        meta.error = r.error.code.empty() ? std::string("E_CORRUPT") : r.error.code;
        return false;
    }
    root = std::move(r.root);
    std::string name;
    if (readFile(namePath(id), name)) meta.name = sanitizeName(name);
    if (meta.name.empty()) meta.name = "Expr " + std::to_string(id);
    return true;
}

bool save(uint16_t id, const vpam::MathNode& root, const std::string& name,
          std::string& error) {
    ensureDirs();
    expo::Result r = expo::saveNumast(root);
    if (!r.ok) {
        error = r.error.code;
        if (!r.error.path.empty()) error += " @" + r.error.path;
        return false;
    }
    std::string doc = r.text;
    doc.push_back('\n');
    if (!writeFile(docPath(id), doc)) {
        error = "E_IO";
        return false;
    }
    const std::string clean = sanitizeName(name);
    if (!clean.empty() && !writeFile(namePath(id), clean)) {
        error = "E_IO";
        return false;
    }
    return true;
}

uint16_t create(const vpam::MathNode& root, const std::string& name,
                std::string& error) {
    ensureDirs();
    const uint32_t next = readCounter(kIdCounter, "next", 1);
    if (next == 0 || next > 0xFFFF) {
        error = "E_IO";
        return 0;
    }
    const uint16_t id = static_cast<uint16_t>(next);
    if (!save(id, root, name, error)) return 0;
    if (!writeCounter(kIdCounter, "next", next + 1)) {
        // The entry exists and is loadable; the counter retry is not fatal.
    }
    return id;
}

bool rename(uint16_t id, const std::string& name) {
    const std::string clean = sanitizeName(name);
    if (clean.empty()) return false;
    return writeFile(namePath(id), clean);
}

bool remove(uint16_t id) {
    bool ok = LittleFS.remove(docPath(id).c_str());
    LittleFS.remove(namePath(id).c_str());
    return ok;
}

uint32_t writeExport(const std::string& document, const std::string& name,
                     std::string& error) {
    ensureDirs();
    if (document.size() > expo::kMaxNumirBytes) {
        error = "E_SIZE";
        return 0;
    }
    const uint32_t seq = readSeq();
    if (seq == 0) {
        error = "E_IO";
        return 0;
    }
    std::string body = document;
    body.push_back('\n');
    std::string path = std::string(kExportDir) + "/e" + std::to_string(seq) + ".numir";
    // Bump the counter only after the document is durable: a failed write
    // leaves the seq unused, and seq is never reused.
    if (!writeFile(path, body)) {
        error = "E_IO";
        return 0;
    }
    const std::string clean = sanitizeName(name);
    if (!clean.empty()) {
        writeFile(std::string(kExportDir) + "/e" + std::to_string(seq) + ".name", clean);
    }
    if (!writeSeq(seq + 1)) {
        error = "E_IO";
        return 0;
    }
    pruneExports();
    return seq;
}

bool angleConvert() {
    std::string text;
    if (!readFile(kAngleFile, text)) return true;  // default ON
    return text.empty() || text[0] != '0';
}

void setAngleConvert(bool on) {
    ensureDirs();
    writeFile(kAngleFile, on ? "1\n" : "0\n");
}

}  // namespace numos::exprs
