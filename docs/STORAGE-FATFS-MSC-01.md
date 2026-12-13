# STORAGE-FATFS-MSC-01 — FATFS storage + USB Mass Storage

**Status:** implemented on the CAM target (`esp32s3_n16r8`); hardware verification
pending.
**Date:** 2026-12-13

## Why

The export partition had to be readable by a host without firmware help. USB
Mass Storage exposes raw sectors, so the partition must be a filesystem a host
already understands: **FAT**, not LittleFS.

## What changed

| Area | Change |
|---|---|
| Partition table | `boards/numos-16mb.csv`: `spiffs` subtype `spiffs → fat` (offset/size unchanged, `0xE90000` / `0x170000`) |
| Device filesystem | `src/hal/DeviceFs.{h,cpp}`: Arduino `FSImpl`/`FileImpl` over `esp_vfs_fat_spiflash_mount_rw_wl` at `/fs` |
| Call sites | every `<FS.h>` / `<LittleFS.h>` include now uses `hal/DeviceFs.h`; the native emulator still forwards to `hal/FileSystem.h` |
| USB MSC | `src/hal/UsbMsc.{h,cpp}`: LUN registered from a global constructor, block I/O through the wear-levelling layer |
| Build | `lib_ignore = LittleFS` for device envs; LVGL's disabled LittleFS driver was pulling the core library and clashing with our `LittleFS` symbol |

Application code keeps using `LittleFS.open/remove/rename/mkdir/exists`,
`File`, `printf`, `readStringUntil`, etc. — the shim plugs into the core
`fs::File`, so Stream methods come for free.

## Data path

```text
app code
  → LittleFS / fs::File         (unchanged API)
  → FatFSImpl / FatFSFileImpl   (src/hal/DeviceFs.cpp)
  → esp_vfs_fat_spiflash_*      (wear levelling)
  → spi_flash partition "spiffs"

host USB MSC
  → blockRead / blockWrite      (src/hal/DeviceFs.cpp, 4 KiB sector cache)
  → wl_read / wl_write          (same wear-levelling handle)
  → spi_flash partition "spiffs"
```

MSC must not read the raw partition: with wear levelling enabled the raw bytes
interleave WL metadata with FAT, and the host could never mount it.

The LUN advertises the whole partition size; the FAT boot sector inside reports
the (slightly smaller) wear-levelled volume. Accesses past `wl_size` are
zero-filled on read and ignored on write.

## Operational notes

- **First boot formats.** The old LittleFS contents (`/exprs`, settings, `/ai`
  configs) are replaced by a fresh FAT volume. `LittleFS.begin(true)` does this
  on the CAM target; that is the accepted data loss for the migration.
- **Do not write from both sides at once.** A recursive mutex serialises
  in-process access between FatFS and MSC, but FatFS keeps its own sector cache,
  so a host writing while the device is also writing can still corrupt the
  volume. Reading while the calculator is idle is safe.
- **Production WROOM** (`numos-esp32-s3-wroom-1u-n16r8`) still uses the
  framework's `default_16MB.csv` with a `spiffs`-subtype partition. It builds,
  but the FAT mount will not succeed there until that table is migrated and a
  field-data migration is decided.
- `spiffs` remains the partition *label*, so `UsbMsc` and `DeviceFs` keep
  finding it unchanged.

## Verification

- `pio run -e esp32s3_n16r8`: SUCCESS — RAM 67.5 % (221,292 B), flash 96.0 %
  (7,300,839 / 7,602,176).
- `pio run -e emulator_pc`: SUCCESS (native path unchanged).
- Pending on hardware: mount the drive, copy an export, confirm the device and
  host agree after eject.

## Related

- `docs/MATH-OUT-01-AST-EXPORT.md` — wire format and export storage.
- `pcsync/docs/MATH-OUT-02-SYNC-01.md` — host sync plan.
- `pcsync/docs/IMPLEMENTATION-AND-STRUCTURE.md` — host implementation map.
