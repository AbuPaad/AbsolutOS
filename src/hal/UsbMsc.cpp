/*
 * UsbMsc.cpp — USB Mass Storage over the export partition (TinyUSB).
 *
 * See UsbMsc.h. The LUN is registered from a global constructor so it exists
 * before the core's USB.begin() builds the composite descriptor.
 *
 * Block access goes through the wear-levelling layer (DeviceFs.h), exactly as
 * FatFS does. Reading the raw partition would expose wear-levelling metadata
 * instead of a FAT image, so the host could never mount it.
 */

#if defined(ARDUINO) && defined(NUMOS_USB_MSC) && NUMOS_USB_MSC

#include "UsbMsc.h"

#include <Arduino.h>
#include <USB.h>
#include <USBMSC.h>

#include "DeviceFs.h"
#include "esp_partition.h"

namespace numos {
namespace usbmsc {
namespace {

constexpr uint16_t kBlockSize = 512;  // MSC logical block
constexpr const char* kPartitionLabel = "spiffs";

const esp_partition_t* s_part = nullptr;
USBMSC s_msc;

int32_t onRead(uint32_t lba, uint32_t offset, void* buffer, uint32_t bufsize) {
    return storage::blockRead(lba, offset, buffer, bufsize);
}

int32_t onWrite(uint32_t lba, uint32_t offset, uint8_t* buffer, uint32_t bufsize) {
    return storage::blockWrite(lba, offset, buffer, bufsize);
}

bool onStartStop(uint8_t /*power_condition*/, bool /*start*/, bool /*load_eject*/) {
    return true;
}

}  // namespace

bool begin() {
    if (s_part) return true;
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                      ESP_PARTITION_SUBTYPE_ANY,
                                      kPartitionLabel);
    if (!s_part) return false;

    s_msc.vendorID("NumOS");
    s_msc.productID("NumOS Storage");
    s_msc.productRevision("1.0");
    s_msc.onRead(onRead);
    s_msc.onWrite(onWrite);
    s_msc.onStartStop(onStartStop);
    s_msc.mediaPresent(true);
    // Advertise the whole partition; the FAT boot sector inside reports the
    // real (slightly smaller) wear-levelled volume, and accesses past it are
    // handled safely in DeviceFs.
    return s_msc.begin(s_part->size / kBlockSize, kBlockSize);
}

namespace {
// Runs during static init, before app_main()'s USB.begin().
struct SelfRegister {
    SelfRegister() { begin(); }
};
SelfRegister s_selfRegister;
}  // namespace

}  // namespace usbmsc
}  // namespace numos

#endif  // ARDUINO && NUMOS_USB_MSC
