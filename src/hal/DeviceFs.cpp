/*
 * DeviceFs.cpp — FATFS + wear-levelling implementation of DeviceFs.h.
 *
 * `FatFSImpl` / `FatFSFileImpl` implement the Arduino `FSImpl` / `FileImpl`
 * interfaces on top of the VFS FAT mount at /fs. Because they plug into the
 * core's `fs::File`, every Stream method (printf, readStringUntil, …) keeps
 * working unchanged.
 *
 * USB MSC reads and writes the *same* wear-levelling layer; exposing the raw
 * partition would show the host wear-levelling metadata instead of FAT.
 */

#ifdef ARDUINO

#include "DeviceFs.h"

#include <Arduino.h>
#include <FSImpl.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <freertos/task.h>

#include "esp_err.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"

namespace {

constexpr const char* kMount = "/fs";
constexpr const char* kPartition = "spiffs";
constexpr uint16_t kBlockSize = 512;

wl_handle_t s_wl = WL_INVALID_HANDLE;
bool s_mounted = false;

// One recursive lock serialises device access and the MSC block path so a
// host write cannot interleave with a FatFS operation.
SemaphoreHandle_t s_lock = nullptr;
struct Lock {
    Lock() {
        if (!s_lock) s_lock = xSemaphoreCreateRecursiveMutex();
        // USB MSC registration happens in a global constructor, possibly
        // before the scheduler starts; skip locking in that window.
        if (s_lock && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
            xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
            _taken = true;
        }
    }
    ~Lock() {
        if (_taken) xSemaphoreGiveRecursive(s_lock);
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    bool _taken = false;
};

std::string normalize(const char* path) {
    if (!path || !path[0]) return "/";
    return path[0] == '/' ? std::string(path) : std::string("/") + path;
}

std::string baseName(const std::string& p) {
    const size_t slash = p.find_last_of('/');
    if (slash == std::string::npos) return p;
    const std::string tail = p.substr(slash + 1);
    return tail.empty() ? "/" : tail;
}

std::string hostPathOf(const char* path) {
    const std::string logical = normalize(path);
    if (logical == "/") return kMount;
    return std::string(kMount) + logical;
}

esp_err_t mountFat(bool formatOnFail) {
    esp_vfs_fat_mount_config_t cfg = {};
    cfg.format_if_mount_failed = formatOnFail;
    cfg.max_files = 8;
    cfg.allocation_unit_size = 0;
    cfg.disk_status_check_enable = false;
    cfg.use_one_fat = false;
    return esp_vfs_fat_spiflash_mount_rw_wl(kMount, kPartition, &cfg, &s_wl);
}

// ── FileImpl ───────────────────────────────────────────────────────────────

class FatFSFileImpl : public fs::FileImpl {
public:
    FatFSFileImpl(FILE* fp, DIR* dir, std::string host, std::string logical, bool isDir)
        : _fp(fp), _dir(dir), _isDir(isDir), _host(std::move(host)),
          _logical(std::move(logical)), _name(baseName(_logical)) {}

    ~FatFSFileImpl() override { close(); }

    size_t write(const uint8_t* buf, size_t size) override {
        Lock lock;
        if (!_fp) return 0;
        return std::fwrite(buf, 1, size, _fp);
    }

    size_t read(uint8_t* buf, size_t size) override {
        Lock lock;
        if (!_fp) return 0;
        return std::fread(buf, 1, size, _fp);
    }

    void flush() override {
        Lock lock;
        if (_fp) std::fflush(_fp);
    }

    bool seek(uint32_t pos, fs::SeekMode mode) override {
        Lock lock;
        if (!_fp) return false;
        int whence = SEEK_SET;
        if (mode == fs::SeekCur) whence = SEEK_CUR;
        else if (mode == fs::SeekEnd) whence = SEEK_END;
        return std::fseek(_fp, static_cast<long>(pos), whence) == 0;
    }

    size_t position() const override {
        Lock lock;
        if (!_fp) return 0;
        const long p = std::ftell(_fp);
        return p > 0 ? static_cast<size_t>(p) : 0;
    }

    size_t size() const override {
        Lock lock;
        if (!_fp) return 0;
        const long cur = std::ftell(_fp);
        std::fseek(_fp, 0, SEEK_END);
        const long sz = std::ftell(_fp);
        std::fseek(_fp, cur, SEEK_SET);
        return sz > 0 ? static_cast<size_t>(sz) : 0;
    }

    bool setBufferSize(size_t) override { return false; }

    void close() override {
        Lock lock;
        if (_dir) {
            closedir(_dir);
            _dir = nullptr;
        }
        if (_fp) {
            std::fclose(_fp);
            _fp = nullptr;
        }
        _isDir = false;
    }

    time_t getLastWrite() override { return 0; }
    const char* path() const override { return _logical.c_str(); }
    const char* name() const override { return _name.c_str(); }
    boolean isDirectory() override { return _isDir; }

    fs::FileImplPtr openNextFile(const char* mode) override {
        Lock lock;
        if (!_dir) return fs::FileImplPtr();
        struct dirent* entry = nullptr;
        while ((entry = readdir(_dir)) != nullptr) {
            if (std::strcmp(entry->d_name, ".") == 0 ||
                std::strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            std::string childHost = _host;
            if (childHost.empty() || childHost.back() != '/') childHost.push_back('/');
            childHost += entry->d_name;

            std::string childLogical = _logical;
            if (childLogical.empty() || childLogical == "/") childLogical.clear();
            childLogical += "/";
            childLogical += entry->d_name;

            struct stat st {};
            const bool isDir = ::stat(childHost.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            if (isDir) {
                DIR* d = opendir(childHost.c_str());
                if (!d) continue;
                return fs::FileImplPtr(new FatFSFileImpl(nullptr, d, childHost, childLogical, true));
            }
            std::string m = (mode && mode[0]) ? mode : "r";
            if (m.find('b') == std::string::npos) m.push_back('b');
            FILE* fp = std::fopen(childHost.c_str(), m.c_str());
            if (!fp) continue;
            return fs::FileImplPtr(new FatFSFileImpl(fp, nullptr, childHost, childLogical, false));
        }
        return fs::FileImplPtr();
    }

    boolean seekDir(long) override { return false; }

    String getNextFileName() override {
        bool isDir = false;
        return getNextFileName(&isDir);
    }

    String getNextFileName(bool* isDir) override {
        Lock lock;
        if (isDir) *isDir = false;
        if (!_dir) return String();
        struct dirent* entry = nullptr;
        while ((entry = readdir(_dir)) != nullptr) {
            if (std::strcmp(entry->d_name, ".") == 0 ||
                std::strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            if (isDir) {
                std::string childHost = _host;
                if (childHost.empty() || childHost.back() != '/') childHost.push_back('/');
                childHost += entry->d_name;
                struct stat st {};
                *isDir = ::stat(childHost.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            }
            return String(entry->d_name);
        }
        return String();
    }

    void rewindDirectory() override {
        Lock lock;
        if (_dir) rewinddir(_dir);
    }

    operator bool() override { return _fp != nullptr || _dir != nullptr; }

private:
    FILE* _fp;
    DIR* _dir;
    bool _isDir;
    std::string _host;
    std::string _logical;
    std::string _name;
};

// ── FSImpl ─────────────────────────────────────────────────────────────────

class FatFSImpl : public fs::FSImpl {
public:
    FatFSImpl() { mountpoint(kMount); }

    fs::FileImplPtr open(const char* path, const char* mode, const bool /*create*/) override {
        const std::string logical = normalize(path);
        const std::string host = hostPathOf(path);
        const char* m = (mode && mode[0]) ? mode : "r";

        struct stat st {};
        const bool readable = std::strchr(m, 'r') != nullptr;
        if (readable && ::stat(host.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            DIR* dir = opendir(host.c_str());
            if (!dir) return fs::FileImplPtr();
            return fs::FileImplPtr(new FatFSFileImpl(nullptr, dir, host, logical, true));
        }

        std::string bmode = m;
        if (bmode.find('b') == std::string::npos) bmode.push_back('b');
        FILE* fp = std::fopen(host.c_str(), bmode.c_str());
        if (!fp) return fs::FileImplPtr();
        return fs::FileImplPtr(new FatFSFileImpl(fp, nullptr, host, logical, false));
    }

    bool exists(const char* path) override {
        struct stat st {};
        return ::stat(hostPathOf(path).c_str(), &st) == 0;
    }

    bool rename(const char* from, const char* to) override {
        return ::rename(hostPathOf(from).c_str(), hostPathOf(to).c_str()) == 0;
    }

    bool remove(const char* path) override {
        return ::remove(hostPathOf(path).c_str()) == 0;
    }

    bool mkdir(const char* path) override {
        const std::string host = hostPathOf(path);
        if (::mkdir(host.c_str(), 0777) == 0) return true;
        struct stat st {};
        return errno == EEXIST && ::stat(host.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    }

    bool rmdir(const char* path) override {
        return ::rmdir(hostPathOf(path).c_str()) == 0;
    }
};

// ── MSC block cache ────────────────────────────────────────────────────────

uint8_t* s_cache = nullptr;
size_t s_secSize = 0;
size_t s_cacheAddr = static_cast<size_t>(-1);

bool ensureCache() {
    if (!s_cache) {
        s_secSize = wl_sector_size(s_wl);
        if (s_secSize == 0) return false;
        s_cache = static_cast<uint8_t*>(std::malloc(s_secSize));
    }
    return s_cache != nullptr;
}

bool loadSector(size_t addr) {
    if (s_cacheAddr == addr) return true;
    if (wl_read(s_wl, addr, s_cache, s_secSize) != ESP_OK) return false;
    s_cacheAddr = addr;
    return true;
}

}  // namespace

// ── FatFSClass ─────────────────────────────────────────────────────────────

FatFSClass::FatFSClass() : fs::FS(fs::FSImplPtr(new FatFSImpl())) {}

bool FatFSClass::begin(bool formatOnFail) {
    return numos::storage::ensureMounted(formatOnFail);
}

bool FatFSClass::format() {
    Lock lock;
    const bool wasMounted = s_mounted;
    if (esp_vfs_fat_spiflash_format_rw_wl(kMount, kPartition) != ESP_OK) {
        return false;
    }
    // The API formats and then restores the previous mounted state.
    s_cacheAddr = static_cast<size_t>(-1);
    if (wasMounted) {
        s_mounted = true;
        return true;
    }
    s_mounted = false;
    return numos::storage::ensureMounted(false);
}

size_t FatFSClass::totalBytes() {
    if (!s_mounted) return 0;
    uint64_t total = 0, free_bytes = 0;
    if (esp_vfs_fat_info(kMount, &total, &free_bytes) != ESP_OK) return 0;
    return static_cast<size_t>(total);
}

size_t FatFSClass::usedBytes() {
    if (!s_mounted) return 0;
    uint64_t total = 0, free_bytes = 0;
    if (esp_vfs_fat_info(kMount, &total, &free_bytes) != ESP_OK) return 0;
    return static_cast<size_t>(total > free_bytes ? total - free_bytes : 0);
}

FatFSClass LittleFS;

// ── storage (USB MSC) ──────────────────────────────────────────────────────

namespace numos {
namespace storage {

bool ensureMounted(bool formatOnFail) {
    Lock lock;
    if (s_mounted) return true;
    esp_err_t err = mountFat(formatOnFail);
    if (err == ESP_OK) {
        s_mounted = true;
        s_cacheAddr = static_cast<size_t>(-1);
        return true;
    }
    if (formatOnFail) {
        if (esp_vfs_fat_spiflash_format_rw_wl(kMount, kPartition) == ESP_OK) {
            if (mountFat(false) == ESP_OK) {
                s_mounted = true;
                s_cacheAddr = static_cast<size_t>(-1);
                return true;
            }
        }
    }
    return false;
}

uint32_t blockCount() {
    if (!s_mounted || s_wl == WL_INVALID_HANDLE) return 0;
    return static_cast<uint32_t>(wl_size(s_wl) / kBlockSize);
}

uint16_t blockSize() { return kBlockSize; }

int32_t blockRead(uint32_t lba, uint32_t offset, void* dst, uint32_t len) {
    Lock lock;
    if (!s_mounted && !ensureMounted(false)) return -1;
    if (!ensureCache()) return -1;
    const size_t limit = wl_size(s_wl);
    size_t addr = static_cast<size_t>(lba) * kBlockSize + offset;
    uint8_t* out = static_cast<uint8_t*>(dst);
    size_t remaining = len;
    while (remaining) {
        const size_t sector = addr - (addr % s_secSize);
        const size_t within = addr % s_secSize;
        const size_t chunk = std::min<size_t>(remaining, s_secSize - within);
        if (addr >= limit) {
            std::memset(out, 0, chunk);  // beyond the wear-levelled volume
        } else {
            if (!loadSector(sector)) return -1;
            std::memcpy(out, s_cache + within, chunk);
        }
        out += chunk;
        addr += chunk;
        remaining -= chunk;
    }
    return static_cast<int32_t>(len);
}

int32_t blockWrite(uint32_t lba, uint32_t offset, const void* src, uint32_t len) {
    Lock lock;
    if (!s_mounted && !ensureMounted(false)) return -1;
    if (!ensureCache()) return -1;
    const size_t limit = wl_size(s_wl);
    size_t addr = static_cast<size_t>(lba) * kBlockSize + offset;
    const uint8_t* in = static_cast<const uint8_t*>(src);
    size_t remaining = len;
    while (remaining) {
        const size_t sector = addr - (addr % s_secSize);
        const size_t within = addr % s_secSize;
        const size_t chunk = std::min<size_t>(remaining, s_secSize - within);
        if (addr < limit) {
            if (!loadSector(sector)) return -1;
            std::memcpy(s_cache + within, in, chunk);
            if (wl_erase_range(s_wl, sector, s_secSize) != ESP_OK) return -1;
            if (wl_write(s_wl, sector, s_cache, s_secSize) != ESP_OK) return -1;
        }
        in += chunk;
        addr += chunk;
        remaining -= chunk;
    }
    return static_cast<int32_t>(len);
}

}  // namespace storage
}  // namespace numos

#endif  // ARDUINO
