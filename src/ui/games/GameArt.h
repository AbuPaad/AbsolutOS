/**
 * GameArt.h — box art for the Games list, decoded to RGB565.
 *
 * Three sources, in order:
 *   1. PICO-8: a .p8.png IS its own label. The top-left 128x128 block of the
 *      160x205 cart sheet is the visible cartridge face.
 *   2. Game Boy: a sidecar PNG beside the ROM (<rom>.gb.png or <rom>.png).
 *   3. Game Boy, no sidecar: the fetched cover cached at /roms/art/<stem>.png.
 *      A .gb contains no art, so `pullRemoteArt()` asks libretro-thumbnails for
 *      a Named_Boxarts PNG while the link is up and caches what it gets.
 *
 * The decoder is the vendored lodepng from lib/pico8vm. That library is built
 * with LODEPNG_NO_COMPILE_ALLOCATORS, so the big RGBA scratch buffer comes from
 * this file: PSRAM on the board, plain heap on the PC emulator.
 */

#pragma once

#include <cstdint>
#include <string>

namespace numos::games {

constexpr int kArtW = 128;
constexpr int kArtH = 128;
constexpr uint32_t kArtBytes = static_cast<uint32_t>(kArtW * kArtH * 2);

enum class ArtMode {
    Crop128,  ///< take the top-left 128x128 block (PICO-8 cart sheet)
    Fit,      ///< scale the whole image into 128x128, letterboxed
};

/// Decode `path` into `dst` (128x128 RGB565, kArtBytes). false = no art.
bool decodeArt(const std::string& path, ArtMode mode, uint16_t* dst);

/// Candidate art paths for a ROM: the sidecar images, then the fetched cache.
bool decodeCartArt(const std::string& romPath, bool gb, uint16_t* dst);

/// Cache location for a fetched cover: /roms/art/<stem>.png.
std::string remoteArtPath(const std::string& romPath);

/**
 * Fetch a Game Boy cover into the cache. Device only (the emulator's Wifi stub
 * is never connected, so it returns false without touching the network).
 * Blocking: one HTTP GET per candidate name, first 200 wins.
 */
bool pullRemoteArt(const std::string& romPath, std::string* cachePath = nullptr);

}  // namespace numos::games
