"""Force the USB descriptor product/manufacturer strings into device builds.

WHY: the host (`tools/usb_sync.py`) finds the sync port by matching the USB
product string, so the port must announce itself as NumOS rather than the
generic board name.

PlatformIO `build_flags`/`CPPDEFINES` cannot carry a define whose value is a
string literal: the compiler command line is shell-evaluated, so the quotes are
stripped (a space then splits the value, and a hyphen is parsed as subtraction).
Instead, `src/hal/UsbIdentity.h` is force-included ahead of every translation
unit, so its `#define USB_PRODUCT "..."` wins over the Arduino core default.

Applies to espressif32 (device) environments only; the native emulator has no
USB descriptor.
"""

import os

Import("env")

if env.get("PIOPLATFORM", "") == "espressif32":
    header = os.path.join(env.subst("$PROJECT_DIR"), "src", "hal", "UsbIdentity.h")
    env.Append(CCFLAGS=["-include", header])
