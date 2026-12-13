/**
 * GameArt.cpp — PNG label / sidecar decode into a 128x128 RGB565 tile.
 */

#include "ui/games/GameArt.h"

#include "lodepng.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(ARDUINO)
  #include "hal/DeviceFs.h"
  #include <esp_heap_caps.h>
  #include "net/HttpStream.h"
  #include "net/Wifi.h"
#else
  #include "hal/FileSystem.h"
#endif

// ── lodepng allocators ──────────────────────────────────────────────────────
// lib/pico8vm is built with -DLODEPNG_NO_COMPILE_ALLOCATORS, so these three are
// the decoder's only memory path. A 160x205 sheet needs 131 200 B for the RGBA
// scratch — more than the internal pool can spare while an app is resident —
// so on the board it comes from PSRAM (CPU reads only, no DMA involved).
void* lodepng_malloc(size_t size) {
#if defined(ARDUINO)
    void* p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : std::malloc(size);
#else
    return std::malloc(size);
#endif
}

void* lodepng_realloc(void* ptr, size_t size) {
#if defined(ARDUINO)
    void* p = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : std::realloc(ptr, size);
#else
    return std::realloc(ptr, size);
#endif
}

void lodepng_free(void* ptr) {
    std::free(ptr);
}

namespace numos::games {
namespace {

uint16_t to565(unsigned r, unsigned g, unsigned b) {
    return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

bool readAll(const std::string& path, std::vector<unsigned char>& out) {
    File f = LittleFS.open(path.c_str(), "r");
    if (!f) return false;
    const size_t n = f.size();
    if (n == 0) { f.close(); return false; }
    out.resize(n);
    const size_t got = f.read(out.data(), n);
    f.close();
    return got == n;
}

std::string romStem(const std::string& romPath) {
    const size_t slash = romPath.find_last_of('/');
    std::string base = (slash == std::string::npos) ? romPath : romPath.substr(slash + 1);
    static const char* kExt[3] = { ".p8.png", ".gbc", ".gb" };
    for (const char* ext : kExt) {
        const size_t n = std::strlen(ext);
        if (base.size() > n && base.compare(base.size() - n, n, ext) == 0) {
            base.resize(base.size() - n);
            break;
        }
    }
    return base;
}

/// libretro thumbnail names are "Tetris (World)": word-initial capitals.
std::string titleCase(const std::string& in) {
    std::string s = in;
    bool start = true;
    for (char& c : s) {
        if (c == '_') { c = ' '; start = true; continue; }
        if (c == ' ') { start = true; continue; }
        if (start && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        start = false;
    }
    return s;
}

std::string urlEncode(const std::string& in) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
                          c == '(' || c == ')' || c == ',' || c == '\'';
        if (safe) { out.push_back(static_cast<char>(c)); continue; }
        out.push_back('%');
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0x0F]);
    }
    return out;
}

}  // namespace

std::string remoteArtPath(const std::string& romPath) {
    return "/roms/art/" + romStem(romPath) + ".png";
}

bool pullRemoteArt(const std::string& romPath, std::string* cachePath) {
#if !defined(ARDUINO)
    (void)romPath;
    (void)cachePath;
    return false;   // the emulator's Wifi is a stub and never connects
#else
    if (!net::Wifi::state().connected) return false;

    const std::string stem  = romStem(romPath);
    const std::string title = titleCase(stem);
    if (title.empty()) return false;

    LittleFS.mkdir("/roms/art");
    const std::string dst = remoteArtPath(romPath);
    const std::string tmp = dst + ".tmp";

    // libretro-thumbnails names carry a region tag we cannot know from the file
    // name, so walk the usual set and take the first 200.
    static const char* kSuffix[6] = { "", " (World)", " (USA)", " (USA, Europe)",
                                      " (Europe)", " (Japan)" };
    int openFails = 0;
    for (int i = 0; i < 6; ++i) {
        std::string url =
            "https://raw.githubusercontent.com/libretro-thumbnails/Nintendo_-_Game_Boy/"
            "master/Named_Boxarts/";
        url += urlEncode(title + kSuffix[i]) + ".png";

        net::HttpReq req;
        req.url             = url;
        req.method          = "GET";
        req.accept          = "image/png";
        req.userAgent       = "NumOS/1.0";
        req.timeoutMs       = 15000;
        req.followRedirects = true;

        net::HttpStream s;
        if (!s.open(req)) {
            std::printf("[GAMES] art: %s open failed (%s)\n", url.c_str(), s.error().c_str());
            // Two consecutive dead sockets mean the link is not really usable:
            // stop instead of burning a timeout per candidate name.
            if (++openFails >= 2) break;
            continue;
        }
        openFails = 0;
        if (s.status() != 200) { s.close(); continue; }

        File f = LittleFS.open(tmp.c_str(), "w");
        if (!f) { s.close(); return false; }

        char buf[512];
        size_t total = 0;
        bool   ok    = true;
        int    n;
        while ((n = s.read(buf, sizeof(buf))) > 0) {
            f.write(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(n));
            total += static_cast<size_t>(n);
            if (total > 200u * 1024u) { ok = false; break; }
        }
        f.close();
        s.close();

        // A 200 with no bytes must never become a cache entry: check the PNG
        // signature before the rename, the way the cart download path does.
        bool signature = false;
        if (ok && total > 64) {
            File g = LittleFS.open(tmp.c_str(), "r");
            if (g) {
                uint8_t sig[8] = {0};
                signature = (g.read(sig, 8) == 8) && sig[0] == 0x89 && sig[1] == 'P' &&
                            sig[2] == 'N' && sig[3] == 'G';
                g.close();
            }
        }
        if (!signature) {
            LittleFS.remove(tmp.c_str());
            continue;
        }

        LittleFS.remove(dst.c_str());
        LittleFS.rename(tmp.c_str(), dst.c_str());
        if (cachePath) *cachePath = dst;
        std::printf("[GAMES] art: fetched %s (%u bytes)\n", url.c_str(),
                    static_cast<unsigned>(total));
        return true;
    }
    return false;
#endif
}

bool decodeArt(const std::string& path, ArtMode mode, uint16_t* dst) {
    if (!dst) return false;

    std::vector<unsigned char> png;
    if (!readAll(path, png)) return false;

    unsigned char* rgba = nullptr;
    unsigned w = 0, h = 0;
    const unsigned err = lodepng_decode32(&rgba, &w, &h, png.data(), png.size());
    if (err || !rgba || w == 0 || h == 0) {
        std::printf("[GAMES] art: %s decode failed (%s)\n", path.c_str(),
                    lodepng_error_text(err));
        if (rgba) lodepng_free(rgba);
        return false;
    }

    // Letterbox arithmetic for Fit; unused in Crop128.
    unsigned sx = 1, sy = 1, ox = 0, oy = 0;
    if (mode == ArtMode::Fit) {
        const unsigned scale = (w >= h) ? (static_cast<unsigned>(kArtW) * 256u / w)
                                        : (static_cast<unsigned>(kArtH) * 256u / h);
        const unsigned dw = (w * scale) >> 8;
        const unsigned dh = (h * scale) >> 8;
        if (dw && dh) {
            sx = (w << 8) / dw;
            sy = (h << 8) / dh;
            ox = (static_cast<unsigned>(kArtW) - dw) / 2;
            oy = (static_cast<unsigned>(kArtH) - dh) / 2;
        }
    }

    for (int y = 0; y < kArtH; ++y) {
        for (int x = 0; x < kArtW; ++x) {
            unsigned srcX, srcY;
            if (mode == ArtMode::Crop128) {
                srcX = static_cast<unsigned>(x);
                srcY = static_cast<unsigned>(y);
                if (srcX >= w || srcY >= h) { dst[y * kArtW + x] = 0; continue; }
            } else {
                const int lx = x - static_cast<int>(ox);
                const int ly = y - static_cast<int>(oy);
                if (lx < 0 || ly < 0) { dst[y * kArtW + x] = 0; continue; }
                srcX = (static_cast<unsigned>(lx) * sx) >> 8;
                srcY = (static_cast<unsigned>(ly) * sy) >> 8;
                if (srcX >= w || srcY >= h) { dst[y * kArtW + x] = 0; continue; }
            }
            const unsigned char* p = rgba + (static_cast<size_t>(srcY) * w + srcX) * 4u;
            dst[y * kArtW + x] = to565(p[0], p[1], p[2]);
        }
    }

    lodepng_free(rgba);
    return true;
}

bool decodeCartArt(const std::string& romPath, bool gb, uint16_t* dst) {
    if (!gb) {
        // The cart sheet is its own label: top-left 128x128, 1:1.
        return decodeArt(romPath, ArtMode::Crop128, dst);
    }

    // Game Boy: sidecar art beside the ROM, either "tetris.gb.png" or "tetris.png",
    // then the fetched cover cached at /roms/art/<stem>.png.
    if (decodeArt(romPath + ".png", ArtMode::Fit, dst)) return true;
    const size_t dot = romPath.find_last_of('.');
    const size_t slash = romPath.find_last_of('/');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        if (decodeArt(romPath.substr(0, dot) + ".png", ArtMode::Fit, dst)) return true;
    }
    return decodeArt(remoteArtPath(romPath), ArtMode::Fit, dst);
}

}  // namespace numos::games
