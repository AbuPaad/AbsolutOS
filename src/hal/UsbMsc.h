/*
 * UsbMsc.h — expose the export partition as a USB Mass-Storage drive.
 *
 * Only built for device targets that opt in with -DNUMOS_USB_MSC=1. Requires
 * TinyUSB (ARDUINO_USB_MODE=0): the Hardware CDC/JTAG mode has no TinyUSB, so
 * no MSC.
 *
 * The LUN is registered from a global constructor (see UsbMsc.cpp), because
 * with ARDUINO_USB_CDC_ON_BOOT the core calls USB.begin() in app_main() BEFORE
 * setup(); the MSC interface must exist by then to appear in the descriptor.
 */
#pragma once

#if defined(ARDUINO) && defined(NUMOS_USB_MSC) && NUMOS_USB_MSC

namespace numos {
namespace usbmsc {

/// Register the MSC LUN over the export partition. Idempotent. Returns false
/// when the partition is missing. Normally called by the global registrar; a
/// manual call from setup() is harmless but too late for the descriptor.
bool begin();

}  // namespace usbmsc
}  // namespace numos

#endif  // ARDUINO && NUMOS_USB_MSC
