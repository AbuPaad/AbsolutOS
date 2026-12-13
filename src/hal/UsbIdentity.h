/*
 * UsbIdentity.h — USB descriptor identity for the device builds.
 *
 * Force-included (see scripts/usb_identity.py) before any translation unit, so
 * these definitions win over the Arduino core's defaults in
 * cores/esp32/USB.cpp. A macro whose value is a string literal cannot be passed
 * through PlatformIO's `build_flags`/`CPPDEFINES` (the shell step strips the
 * quotes and splits on spaces), so it lives here instead.
 *
 * The host (`tools/usb_sync.py`) matches on the "NumOS" product substring to
 * find the sync port without probing every COM device.
 */
#pragma once

#ifndef USB_PRODUCT
#define USB_PRODUCT "NumOS Calculator"
#endif
#ifndef USB_MANUFACTURER
#define USB_MANUFACTURER "NumOS"
#endif
