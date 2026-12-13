/*
 * UsbFsBridge.h — USB CDC File, Config & API Key Bridge for AbsolutOS.
 *
 * When USB Mode is active in Settings, SerialBridge routes incoming lines here
 * instead of interpreting them as calculator keystrokes. Works over the native
 * USB CDC port on ESP32-S3 (and in-memory/LittleFS on PC emulator).
 */
#pragma once

#include <cstdint>
#include <string>

namespace usb {

class UsbFsBridge {
public:
    /// USB Mode gate. PING is always answered; every other command returns
    /// `ERR usb_mode_off` while inactive. Sync (find port → CAPS → EXPORTS)
    /// only runs with USB Mode on.
    static void setActive(bool active);
    static bool isActive();

    /// Process a single line received over USB CDC Serial.
    /// Writes response lines to Serial (on Arduino) or stdout (on PC).
    static void handleLine(const std::string& line);

    static uint32_t commandCount();
    static const char* lastCommand();
};

} // namespace usb
