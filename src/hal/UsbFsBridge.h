/*
 * UsbFsBridge.h — USB CDC File, Config & API Key Bridge for AbsolutOS.
 *
 * When the Expressions app is frontmost, SerialBridge routes incoming lines
 * here instead of interpreting them as calculator keystrokes. Works over the
 * native USB CDC port on ESP32-S3 (and in-memory/LittleFS on PC emulator).
 */
#pragma once

#include <cstdint>
#include <string>

namespace usb {

class UsbFsBridge {
public:
    /// USB gate. PING is always answered; every other command returns
    /// `ERR usb_mode_off` while inactive. The Expressions app owns the gate
    /// (enabled on entry, disabled on exit), so sync only runs with it open.
    static void setActive(bool active);
    static bool isActive();

    /// Process a single line received over USB CDC Serial.
    /// Writes response lines to Serial (on Arduino) or stdout (on PC).
    static void handleLine(const std::string& line);

    static uint32_t commandCount();
    static const char* lastCommand();
};

} // namespace usb
