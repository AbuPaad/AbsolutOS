/*
 * DeviceFs.h — FATFS-backed `LittleFS` (device).
 *
 * The `spiffs` partition is both the device's filesystem and the USB MSC LUN,
 * so it must be FAT, not LittleFS. This provides Arduino's `fs::FS` over an
 * `esp_vfs_fat` + wear-levelling mount, plus the `begin/format/totalBytes/
 * usedBytes` helpers the firmware already used from `LittleFSFS`.
 *
 * Call sites keep using `LittleFS` and the core `File` type unchanged.
 *
 * On non-Arduino builds this header forwards to the native emulation shim
 * (`hal/FileSystem.h`).
 */
#pragma once

#ifdef ARDUINO

#include <FS.h>
#include <cstddef>
#include <cstdint>

/// `fs::FS` over the FAT volume mounted at /fs, with the LittleFS extras.
class FatFSClass : public fs::FS {
public:
    FatFSClass();
    bool begin(bool formatOnFail = false);
    bool format();
    size_t totalBytes();
    size_t usedBytes();
};

extern FatFSClass LittleFS;

namespace numos {
namespace storage {

/// Mount the FAT volume (formatting first when `formatOnFail`). Idempotent.
bool ensureMounted(bool formatOnFail = true);

/// Geometry and block access through the wear-levelling layer, for USB MSC.
/// The host must see the same sectors FatFS uses, so these never touch the
/// raw partition.
uint32_t blockCount();
uint16_t blockSize();
int32_t blockRead(uint32_t lba, uint32_t offset, void* dst, uint32_t len);
int32_t blockWrite(uint32_t lba, uint32_t offset, const void* src, uint32_t len);

}  // namespace storage
}  // namespace numos

#else  // native / emulator builds

#include "FileSystem.h"

#endif  // ARDUINO
